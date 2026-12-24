#include <pthread.h>
/* Virtual NFC reader for the Zelda hosts. Included by their applet override translation unit. */
#include <errno.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NFP_RES(d) (115u | ((unsigned)(d) << 9))
#define NFP_AREA_SIZE 0xD8u
#define NFP_DEVICE_ID 0x4e465030u
#define NFP_TAP_NS 500000000ull
#define NFP_WRONG_STATE NFP_RES(73)
#define NFP_NO_TAG NFP_RES(97)
#define NFP_BAD_SIZE NFP_RES(68)
#define NFP_NO_AREA NFP_RES(128)
#define NFP_WRONG_AREA NFP_RES(152)
#define NFP_AREA_EXISTS NFP_RES(168)
#define NFP_WRITE_FAILED NFP_RES(88)
enum { NFP_INIT, NFP_SEARCH, NFP_FOUND, NFP_REMOVED, NFP_MOUNTED };
typedef struct { uint32_t id; uint8_t reserved[4]; } NfpDeviceHandle;
static pthread_mutex_t nfp_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic int nfp_lib;
static int nfp_device;
static uint64_t nfp_on, nfp_off;
static struct {
    int present, area_made, area_open, area_dirty, from_queue, advanced;
    uint8_t dump[0x60], area[NFP_AREA_SIZE];
    uint32_t area_id;
    uint64_t generation, lift_at, queue_version;
} nfp_tag;
static char **nfp_queue;
static size_t nfp_queue_count, nfp_next;
static uint64_t nfp_queue_version;

static void nfp_signal(uint64_t ev) { hle_signal_system_event_binding(ev); }
static uint64_t nfp_lift_locked(void) {
    uint64_t ev = 0;
    if (nfp_tag.present) {
        nfp_tag.present = 0;
        nfp_tag.area_dirty = nfp_tag.area_open = 0;
        nfp_tag.lift_at = 0;
        ++nfp_tag.generation;
        if (nfp_device == NFP_FOUND || nfp_device == NFP_MOUNTED) {
            nfp_device = NFP_REMOVED;
            ev = nfp_off;
        }
    }
    return ev;
}
static uint64_t nfp_expire_locked(void) {
    return nfp_tag.present && nfp_tag.lift_at && !nfp_tag.area_dirty &&
        runtime_now_ns() >= nfp_tag.lift_at ? nfp_lift_locked() : 0;
}
static void *nfp_timer(void *arg) {
    uint64_t generation = (uint64_t)(uintptr_t)arg;
    struct timespec hold = {0, NFP_TAP_NS};
    nanosleep(&hold, NULL);
    pthread_mutex_lock(&nfp_mu);
    uint64_t ev = nfp_tag.generation == generation ? nfp_expire_locked() : 0;
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(ev);
    return NULL;
}
static void nfp_arm_lift_locked(void) {
    nfp_tag.lift_at = runtime_now_ns() + NFP_TAP_NS;
    uint64_t generation = ++nfp_tag.generation;
    pthread_t th;
    if (!pthread_create(&th, NULL, nfp_timer, (void *)(uintptr_t)generation)) pthread_detach(th);
}
static void nfp_uid(uint8_t out[7]) {
    memcpy(out, nfp_tag.dump, 3);
    memcpy(out + 3, nfp_tag.dump + 4, 4);
}
static int nfp_area_path(char *out, size_t cap, int create) {
    const char *controls = getenv("TOTK_CONTROLS");
    const char *slash = controls ? strrchr(controls, '/') : NULL;
    if (!slash) return 0;
    uint8_t uid[7]; nfp_uid(uid);
    int n = snprintf(out, cap, "%.*s/amiibo-area/%02X%02X%02X%02X%02X%02X%02X.area",
        (int)(slash - controls), controls, uid[0], uid[1], uid[2], uid[3], uid[4], uid[5], uid[6]);
    if (n < 0 || (size_t)n >= cap) return 0;
    if (create) {
        char *end = strrchr(out, '/');
        *end = 0;
        if (mkdir(out, 0700) && errno != EEXIST) { *end = '/'; return 0; }
        *end = '/';
    }
    return 1;
}
static void nfp_area_load(void) {
    nfp_tag.area_made = nfp_tag.area_open = nfp_tag.area_dirty = 0;
    nfp_tag.area_id = 0;
    memset(nfp_tag.area, 0, NFP_AREA_SIZE);
    char path[4096];
    if (!nfp_area_path(path, sizeof path, 0)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint8_t data[4 + NFP_AREA_SIZE];
    if (fread(data, 1, sizeof data, f) == sizeof data && fgetc(f) == EOF) {
        memcpy(&nfp_tag.area_id, data, 4);
        memcpy(nfp_tag.area, data + 4, NFP_AREA_SIZE);
        nfp_tag.area_made = 1;
    }
    fclose(f);
}
static int nfp_area_save(void) {
    char path[4096], temp[4120];
    if (!nfp_area_path(path, sizeof path, 1) || snprintf(temp, sizeof temp, "%s.tmp", path) >= (int)sizeof temp) return 0;
    FILE *f = fopen(temp, "wb");
    int ok = f && fwrite(&nfp_tag.area_id, 1, 4, f) == 4 && fwrite(nfp_tag.area, 1, NFP_AREA_SIZE, f) == NFP_AREA_SIZE;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { unlink(temp); return 0; }
    nfp_tag.area_dirty = 0;
    return 1;
}
/* No data from the dump is changed. Return 1 on acceptance, 0 for bad file, -1 while another scan is active. */
static int nfp_scan(const char *path, int from_queue, uint64_t queue_version) {
    uint8_t dump[0x60];
    if (!path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int valid = fread(dump, 1, sizeof dump, f) == sizeof dump;
    if (fseek(f, 0, SEEK_END)) valid = 0;
    long size = ftell(f);
    fclose(f);
    if (!valid || size < 520 || size > 572 || memcmp(dump + 0x0c, "\xf1\x10\xff\xee", 4) || dump[0x5b] != 2) return 0;
    pthread_mutex_lock(&nfp_mu);
    uint64_t off = nfp_expire_locked();
    if (nfp_tag.present || (from_queue && nfp_queue_version != queue_version)) { pthread_mutex_unlock(&nfp_mu); nfp_signal(off); return -1; }
    memcpy(nfp_tag.dump, dump, sizeof dump);
    nfp_tag.present = 1; nfp_tag.from_queue = from_queue; nfp_tag.advanced = 0;
    nfp_tag.queue_version = nfp_queue_version;
    nfp_tag.lift_at = 0;
    ++nfp_tag.generation;
    nfp_area_load();
    uint64_t on = 0;
    if (nfp_device == NFP_SEARCH || nfp_device == NFP_REMOVED) { nfp_device = NFP_FOUND; on = nfp_on; }
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off); nfp_signal(on);
    return 1;
}
int runtime_amiibo_valid(const char *path) {
    if (!path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t raw[0x60];
    int valid = fread(raw, 1, sizeof raw, f) == sizeof raw && !fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    return valid && size >= 520 && size <= 572 &&
        !memcmp(raw + 0x0c, "\xf1\x10\xff\xee", 4) && raw[0x5b] == 2;
}
int runtime_amiibo_scan(const char *path) { return nfp_scan(path, 0, 0); }
void runtime_amiibo_queue_set(const char *const *paths, size_t count) {
    char **copy = count ? calloc(count, sizeof *copy) : NULL;
    if (count && !copy) return;
    for (size_t i = 0; i < count; i++) {
        copy[i] = strdup(paths[i]);
        if (!copy[i]) { for (size_t j = 0; j < i; j++) free(copy[j]); free(copy); return; }
    }
    pthread_mutex_lock(&nfp_mu);
    for (size_t i = 0; i < nfp_queue_count; i++) free(nfp_queue[i]);
    free(nfp_queue);
    nfp_queue = copy; nfp_queue_count = count; ++nfp_queue_version;
    if (nfp_next >= count) nfp_next = 0;
    pthread_mutex_unlock(&nfp_mu);
}
size_t runtime_amiibo_queue_next_index(void) {
    pthread_mutex_lock(&nfp_mu);
    size_t i = nfp_next;
    pthread_mutex_unlock(&nfp_mu);
    return i;
}
int runtime_amiibo_next(void) {
    pthread_mutex_lock(&nfp_mu);
    uint64_t off = nfp_expire_locked();
    uint64_t version = nfp_queue_version;
    char *path = nfp_queue_count && !nfp_tag.present ? strdup(nfp_queue[nfp_next]) : NULL;
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off);
    if (!path) return -1;
    int result = nfp_scan(path, 1, version);
    free(path);
    return result;
}
void runtime_amiibo_remove(void) {
    pthread_mutex_lock(&nfp_mu);
    uint64_t off = nfp_lift_locked();
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off);
}
int runtime_amiibo_present(void) {
    pthread_mutex_lock(&nfp_mu);
    uint64_t off = nfp_expire_locked();
    int present = nfp_tag.present;
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off);
    return present;
}
static void nfp_initialize(void) { atomic_store(&nfp_lib, 1); }
static void nfp_finalize(void) {
    atomic_store(&nfp_lib, 0);
    pthread_mutex_lock(&nfp_mu);
    nfp_device = NFP_INIT; nfp_tag.present = nfp_tag.area_dirty = nfp_tag.area_open = 0;
    nfp_tag.lift_at = 0; ++nfp_tag.generation; nfp_on = nfp_off = 0;
    pthread_mutex_unlock(&nfp_mu);
}
static int nfp_get_state(void) { return atomic_load(&nfp_lib); }
static unsigned nfp_list(NfpDeviceHandle *handles, int *count, int max) {
    if (count) *count = max > 0 && handles ? 1 : 0;
    if (handles && max > 0) { memset(handles, 0, sizeof *handles); handles[0].id = NFP_DEVICE_ID; }
    return 0;
}
static void nfp_attach_availability(void *event) { if (event) hle_bind_system_event(event, 0); }
static int nfp_device_state(const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    uint64_t off = nfp_expire_locked();
    int state = nfp_device;
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off);
    return state;
}
static unsigned nfp_start(const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    nfp_device = nfp_tag.present ? NFP_FOUND : NFP_SEARCH;
    uint64_t on = nfp_tag.present ? nfp_on : 0;
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(on);
    return 0;
}
static unsigned nfp_stop(const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    if (nfp_device >= NFP_FOUND) nfp_tag.present = 0;
    nfp_device = NFP_INIT; nfp_tag.area_dirty = nfp_tag.area_open = 0;
    nfp_tag.lift_at = 0; ++nfp_tag.generation;
    pthread_mutex_unlock(&nfp_mu);
    return 0;
}
static unsigned nfp_attach_on(void *ev, const void *h) {
    (void)h;
    if (!ev) return NFP_WRONG_STATE;
    hle_bind_system_event(ev, 0);
    pthread_mutex_lock(&nfp_mu); nfp_on = hle_system_event_binding(ev); pthread_mutex_unlock(&nfp_mu);
    return 0;
}
static unsigned nfp_attach_off(void *ev, const void *h) {
    (void)h;
    if (!ev) return NFP_WRONG_STATE;
    hle_bind_system_event(ev, 0);
    pthread_mutex_lock(&nfp_mu); nfp_off = hle_system_event_binding(ev); pthread_mutex_unlock(&nfp_mu);
    return 0;
}
static unsigned nfp_need_locked(int mounted) {
    if (!nfp_tag.present || (nfp_device != NFP_FOUND && nfp_device != NFP_MOUNTED)) return NFP_NO_TAG;
    return mounted && nfp_device != NFP_MOUNTED ? NFP_WRONG_STATE : 0;
}
static unsigned nfp_mount(void *h, int model, int target) {
    (void)h; (void)model; (void)target;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(0);
    if (!result && nfp_device != NFP_FOUND) result = NFP_WRONG_STATE;
    if (!result) {
        nfp_device = NFP_MOUNTED;
        nfp_tag.area_open = 0;
        if (!nfp_tag.lift_at) nfp_arm_lift_locked();
        if (nfp_tag.from_queue && !nfp_tag.advanced && nfp_tag.queue_version == nfp_queue_version && nfp_queue_count) { nfp_next = (nfp_next + 1) % nfp_queue_count; nfp_tag.advanced = 1; }
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_mount2(void *h, int model) { return nfp_mount(h, model, 0); }
static unsigned nfp_unmount(const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    uint64_t off = 0;
    if (!result) {
        if (nfp_tag.area_dirty) nfp_area_load();
        nfp_device = NFP_FOUND; nfp_tag.area_open = 0;
        off = nfp_expire_locked();
    }
    pthread_mutex_unlock(&nfp_mu);
    nfp_signal(off);
    return result;
}
static unsigned nfp_npad(uint32_t *out, const void *h) {
    (void)h;
    if (out) *out = 0; /* Player 1 */
    return 0;
}
static unsigned nfp_tag_info(uint8_t *out, const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(0);
    if (!result && out) {
        memset(out, 0, 0x58); nfp_uid(out); out[0x0a] = 7;
        uint32_t protocol = 1, type = 2;
        memcpy(out + 0x20, &protocol, 4); memcpy(out + 0x24, &type, 4);
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_model_info(uint8_t *out, const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && out) {
        const uint8_t *m = nfp_tag.dump + 0x54;
        memset(out, 0, 0x40); memcpy(out, m, 3);
        out[3] = m[6]; out[4] = m[5]; out[5] = m[4]; out[6] = m[3];
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static void nfp_today(uint8_t *out) {
    time_t now = time(NULL); struct tm tm;
    localtime_r(&now, &tm);
    uint16_t year = (uint16_t)(tm.tm_year + 1900);
    memcpy(out, &year, 2); out[2] = (uint8_t)(tm.tm_mon + 1); out[3] = (uint8_t)tm.tm_mday;
}
static unsigned nfp_common_info(uint8_t *out, const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && out) {
        memset(out, 0, 0x40); nfp_today(out);
        out[4] = nfp_tag.dump[0x12]; out[5] = nfp_tag.dump[0x11];
        uint32_t size = NFP_AREA_SIZE; memcpy(out + 8, &size, 4);
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
typedef struct __attribute__((packed)) {
    uint8_t id[16]; uint16_t nickname[11];
    uint8_t font_region, favorite_color, gender, height, build, type, region_move;
    uint8_t face_type, face_color, wrinkle, makeup;
    uint8_t hair_type, hair_color, hair_flip;
    uint8_t eye_type, eye_color, eye_scale, eye_aspect, eye_rotate, eye_x, eye_y;
    uint8_t brow_type, brow_color, brow_scale, brow_aspect, brow_rotate, brow_x, brow_y;
    uint8_t nose_type, nose_scale, nose_y;
    uint8_t mouth_type, mouth_color, mouth_scale, mouth_aspect, mouth_y;
    uint8_t beard_color, beard_type, mustache_type, mustache_scale, mustache_y;
    uint8_t glasses_type, glasses_color, glasses_scale, glasses_y;
    uint8_t mole_type, mole_scale, mole_x, mole_y, reserved;
} NfpMii;
_Static_assert(sizeof(NfpMii) == 0x58, "Mii CharInfo size");
static void nfp_default_mii(uint8_t *out) {
    NfpMii m = {0};
    static const uint8_t id[16] = {0x41,0x4d,0x49,0x49,0x42,0x4f,0x4f,0x30,0x4d,0x4e,0x47,0x44,0x45,0x46,0x30,0x31};
    memcpy(m.id, id, sizeof id); m.id[6] = (m.id[6] & 15) | 0x40; m.id[8] = (m.id[8] & 0x3f) | 0x80;
    const char *name = "Player";
    for (size_t i = 0; name[i]; i++) m.nickname[i] = (uint16_t)name[i];
    m.height = m.build = 64; m.hair_type = 33; m.hair_color = 1;
    m.eye_type = 2; m.eye_color = 8; m.eye_scale = 4; m.eye_aspect = 3; m.eye_rotate = 4; m.eye_x = 2; m.eye_y = 12;
    m.brow_type = 6; m.brow_color = 1; m.brow_scale = 4; m.brow_aspect = 3; m.brow_rotate = 6; m.brow_x = 2; m.brow_y = 10;
    m.nose_type = 1; m.nose_scale = 4; m.nose_y = 9;
    m.mouth_type = 23; m.mouth_color = 19; m.mouth_scale = 4; m.mouth_aspect = 3; m.mouth_y = 13;
    m.beard_color = 8; m.mustache_scale = 4; m.mustache_y = 10;
    m.glasses_color = 8; m.glasses_scale = 4; m.glasses_y = 10;
    m.mole_scale = 4; m.mole_x = 2; m.mole_y = 20;
    memcpy(out, &m, sizeof m);
}
static unsigned nfp_register_info(uint8_t *out, const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && out) { memset(out, 0, 0x100); nfp_default_mii(out); nfp_today(out + 0x58); memcpy(out + 0x5c, "MacNativeGames", 14); }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_flush(const void *h) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    int was_dirty = nfp_tag.area_dirty;
    if (!result && nfp_tag.area_dirty && !nfp_area_save()) result = NFP_WRITE_FAILED;
    if (!result && was_dirty && !nfp_tag.area_dirty && nfp_tag.lift_at && runtime_now_ns() >= nfp_tag.lift_at) nfp_arm_lift_locked();
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_open_area(const void *h, uint32_t id) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result) result = !nfp_tag.area_made ? NFP_NO_AREA : nfp_tag.area_id != id ? NFP_WRONG_AREA : 0;
    nfp_tag.area_open = result == 0;
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_get_area(void *out, uint64_t *size_out, const void *h, uint64_t capacity) {
    (void)h;
    if (size_out) *size_out = 0;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && !nfp_tag.area_open) result = NFP_NO_AREA;
    if (!result) {
        if (capacity > NFP_AREA_SIZE) capacity = NFP_AREA_SIZE;
        if (out && capacity) memcpy(out, nfp_tag.area, (size_t)capacity);
        if (size_out) *size_out = out ? capacity : 0;
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_set_area(const void *h, const void *data, uint64_t size) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && !nfp_tag.area_open) result = NFP_NO_AREA;
    if (!result && (size > NFP_AREA_SIZE || (size && !data))) result = NFP_BAD_SIZE;
    if (!result) {
        memset(nfp_tag.area, 0, NFP_AREA_SIZE);
        if (size) memcpy(nfp_tag.area, data, (size_t)size);
        nfp_tag.area_dirty = 1;
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_create_area(const void *h, const uint8_t *info, int recreate) {
    (void)h;
    pthread_mutex_lock(&nfp_mu);
    unsigned result = nfp_need_locked(1);
    if (!result && !info) result = NFP_BAD_SIZE;
    if (!result) {
        uint32_t id; const void *data; uint64_t size;
        memcpy(&id, info, 4); memcpy(&data, info + 8, 8); memcpy(&size, info + 16, 8);
        if (nfp_tag.area_made && !recreate) result = NFP_AREA_EXISTS;
        else if (size > NFP_AREA_SIZE || (size && !data)) result = NFP_BAD_SIZE;
        else {
            uint8_t previous[NFP_AREA_SIZE]; memcpy(previous, nfp_tag.area, NFP_AREA_SIZE);
            uint32_t old_id = nfp_tag.area_id; int old_made = nfp_tag.area_made, old_dirty = nfp_tag.area_dirty, old_open = nfp_tag.area_open;
            memset(nfp_tag.area, 0, NFP_AREA_SIZE); if (size) memcpy(nfp_tag.area, data, (size_t)size);
            nfp_tag.area_id = id; nfp_tag.area_made = nfp_tag.area_dirty = 1; nfp_tag.area_open = 0;
            if (!nfp_area_save()) {
                memcpy(nfp_tag.area, previous, NFP_AREA_SIZE); nfp_tag.area_id = old_id;
                nfp_tag.area_made = old_made; nfp_tag.area_dirty = old_dirty; nfp_tag.area_open = old_open;
                result = NFP_WRITE_FAILED;
            }
        }
    }
    pthread_mutex_unlock(&nfp_mu);
    return result;
}
static unsigned nfp_create(const void *h, const uint8_t *info) { return nfp_create_area(h, info, 0); }
static unsigned nfp_recreate(const void *h, const uint8_t *info) { return nfp_create_area(h, info, 1); }
