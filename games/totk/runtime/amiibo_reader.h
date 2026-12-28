/* The Mac Zelda virtual reader: the built-in picker and the user's imported NTAG215 dumps share one NFC device.
   Built-in figures remain read-only; imported dumps expose their own UID, model and per-UID application area. */
#pragma once
#include <time.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
static uint64_t nfp_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#define NFP_WRONG_DEVICE_STATE 0x9273u   /* description 73 */
#define NFP_TAG_NOT_FOUND 0xc273u        /* description 97 */
#define NFP_NO_APPLICATION_AREA 0x10073u
#define NFP_WRONG_AREA 0x13073u
#define NFP_AREA_EXISTS 0x15073u
#define NFP_BAD_SIZE 0x8873u
#define NFP_WRITE_FAILED 0xb073u
#define NFP_AREA_SIZE 0xd8u /* description 128 */
static const struct { uint64_t id; const char *name; } figures[] = {
    {0x0100000003530902ull, "Link - Archer"}, {0x0100000003540902ull, "Link - Rider"}, {0x0101000003560902ull, "Zelda"},
    {0x0140000003550902ull, "Guardian"}, {0x01410000035c0902ull, "Bokoblin"},
    {0x0105000003580902ull, "Daruk"}, {0x0106000003590902ull, "Urbosa"}, {0x01070000035a0902ull, "Mipha"}, {0x01080000035b0902ull, "Revali"},
    {0x01030000024f0902ull, "Midna & Wolf Link"},
    {0x01000000034b0902ull, "Link - Ocarina of Time"}, {0x01000000034c0902ull, "Link - Majora's Mask"},
    {0x01000000034d0902ull, "Link - Twilight Princess"}, {0x01000000034e0902ull, "Link - Skyward Sword"},
    {0x01000000034f0902ull, "8-Bit Link"}, {0x0100010003500902ull, "Toon Link - The Wind Waker"}, {0x0101000003520902ull, "Toon Zelda - The Wind Waker"},
    {0x0100000003990902ull, "Link - Link's Awakening"}, {0x0101030004140902ull, "Zelda & Loftwing"},
    {0x0100000004180902ull, "Link - Tears of the Kingdom"}, {0x0101000004190902ull, "Zelda - Tears of the Kingdom"},
    {0x01020100041a0902ull, "Ganondorf - Tears of the Kingdom"},
    {0x0100000000040002ull, "Link (Smash Bros.)"}, {0x01000000037c0002ull, "Young Link (Smash Bros.)"},
    {0x0100010000160002ull, "Toon Link (Smash Bros.)"}, {0x01010000000e0002ull, "Zelda (Smash Bros.)"},
    {0x0101010000170002ull, "Sheik (Smash Bros.)"}, {0x01020100001b0002ull, "Ganondorf (Smash Bros.)"},
};
enum { DEVICE_INIT, DEVICE_SEARCH, DEVICE_ACTIVE, DEVICE_DEACTIVE, DEVICE_MOUNT };   /* nn::nfp::DeviceState */
typedef struct { uint8_t uuid[10], uuid_length, reserved1[21]; uint32_t protocol, tag_type; uint8_t reserved2[48]; } TagInfo;
typedef struct { uint8_t character_id[2], character_variant, type; uint16_t model_number; uint8_t series, reserved[57]; } ModelInfo;
typedef struct { uint16_t year; uint8_t month, day; uint16_t write_counter, version; uint32_t application_area_size; uint8_t reserved[52]; } CommonInfo;
typedef struct { uint8_t mii_char_info[0x58]; uint16_t year; uint8_t month, day; char nickname[41]; uint8_t font_region, reserved[122]; } RegisterInfo;
_Static_assert(sizeof(TagInfo) == 0x58 && sizeof(ModelInfo) == 0x40 && sizeof(CommonInfo) == 0x40 && sizeof(RegisterInfo) == 0x100, "nn::nfp info layouts");
static pthread_mutex_t nfp_lock = PTHREAD_MUTEX_INITIALIZER;
static int nfp_device = DEVICE_INIT, nfp_figure = -1;   /* the figure on the reader, or queued for the next detection */
static void *activate_event, *deactivate_event;
#define NFP_IMPORTED (-2)
static uint8_t nfp_import_dump[0x60];
static int nfp_last_figure = -1;
static uint8_t nfp_last_import_dump[0x60];
static int nfp_last_import_valid;
static char **nfp_queue;
static size_t nfp_queue_count, nfp_next;
static uint64_t nfp_queue_version, nfp_import_version, nfp_import_generation;
static uint64_t nfp_import_lift_at;
static int nfp_import_queued, nfp_import_advanced;
static uint64_t nfp_deactivate_binding;
static struct { int made, open, dirty; uint32_t id; uint8_t data[NFP_AREA_SIZE]; } nfp_area;
static int nfp_has_figure(int f) { return f >= 0 || f == NFP_IMPORTED; }
static uint64_t nfp_figure_id(int f) {
    if (f >= 0) return figures[f].id;
    const uint8_t *m = nfp_import_dump + 0x54;
    return (uint64_t)m[0] << 56 | (uint64_t)m[1] << 48 | (uint64_t)m[2] << 40 |
           (uint64_t)m[6] << 32 | (uint64_t)m[5] << 24 | (uint64_t)m[4] << 16 | (uint64_t)m[3] << 8 | m[7];
}
static const char *nfp_figure_name(int f) { return f == NFP_IMPORTED ? "Imported amiibo" : figures[f].name; }
int runtime_amiibo_count(void) { return (int)(sizeof figures / sizeof *figures); }
const char *runtime_amiibo_name(int i) { return i >= 0 && i < runtime_amiibo_count() ? figures[i].name : NULL; }
int runtime_amiibo_current(void) { pthread_mutex_lock(&nfp_lock); int f = nfp_figure; pthread_mutex_unlock(&nfp_lock); return f >= 0 ? f : -1; }
/* Main thread (the menu). A figure already seen by the game is lifted first; the new one is seen at once if the game is searching. */
void runtime_amiibo_place(int i) {
    if (i >= runtime_amiibo_count()) i = -1;
    void *lift = NULL, *seen = NULL;
    pthread_mutex_lock(&nfp_lock);
    if (nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT) { nfp_device = DEVICE_DEACTIVE; lift = deactivate_event; }
    if (i >= 0) { nfp_last_figure = i; nfp_last_import_valid = 0; }
    else { nfp_last_figure = -1; nfp_last_import_valid = 0; }
    nfp_figure = i; nfp_import_lift_at = 0; ++nfp_import_generation; nfp_area.dirty = nfp_area.open = 0;
    if (i >= 0 && nfp_device == DEVICE_SEARCH) { nfp_device = DEVICE_ACTIVE; seen = activate_event; }
    pthread_mutex_unlock(&nfp_lock);
    fprintf(stderr, i >= 0 ? "[amiibo] %s on the reader%s\n" : "[amiibo] reader empty\n", i >= 0 ? figures[i].name : "", seen ? "" : " (seen at the next scan)");
    if (lift) hle_signal_system_event(lift);
    if (seen) hle_signal_system_event(seen);
}
/* Imported raw dumps share the built-in reader; the selector remains available when the game scans with no tag waiting. */
static void nfp_uid(uint8_t out[7]) {
    memcpy(out, nfp_import_dump, 3);
    memcpy(out + 3, nfp_import_dump + 4, 4);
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
    nfp_area.made = nfp_area.open = nfp_area.dirty = 0;
    nfp_area.id = 0;
    memset(nfp_area.data, 0, NFP_AREA_SIZE);
    char path[4096];
    if (!nfp_area_path(path, sizeof path, 0)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint8_t data[4 + NFP_AREA_SIZE];
    if (fread(data, 1, sizeof data, f) == sizeof data && fgetc(f) == EOF) {
        memcpy(&nfp_area.id, data, 4);
        memcpy(nfp_area.data, data + 4, NFP_AREA_SIZE);
        nfp_area.made = 1;
    }
    fclose(f);
}
static int nfp_area_save(void) {
    char path[4096], temp[4120];
    if (!nfp_area_path(path, sizeof path, 1) || snprintf(temp, sizeof temp, "%s.tmp", path) >= (int)sizeof temp) return 0;
    FILE *f = fopen(temp, "wb");
    int ok = f && fwrite(&nfp_area.id, 1, 4, f) == 4 && fwrite(nfp_area.data, 1, NFP_AREA_SIZE, f) == NFP_AREA_SIZE;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { unlink(temp); return 0; }
    nfp_area.dirty = 0;
    return 1;
}
static int nfp_read_dump(const char *path, uint8_t dump[0x60]) {
    if (!path) return 0;
    FILE *file = fopen(path, "rb"); if (!file) return 0;
    int valid = fread(dump, 1, 0x60, file) == 0x60 && !fseek(file, 0, SEEK_END);
    long size = ftell(file); fclose(file);
    return valid && size >= 520 && size <= 572 &&
           !memcmp(dump + 0x0c, "\xf1\x10\xff\xee", 4) && dump[0x5b] == 2;
}
int runtime_amiibo_valid(const char *path) { uint8_t dump[0x60]; return nfp_read_dump(path, dump); }

/* A dump models a physical tap.  The game must mount it first, then the tag is
   lifted after the short hold window.  The generation makes an old timer
   harmless when the player removes/replaces a tag or the game finalizes. */
static uint64_t nfp_lift_imported_locked(void) {
    if (nfp_figure != NFP_IMPORTED) return 0;
    nfp_figure = -1;
    nfp_import_lift_at = 0;
    nfp_area.open = nfp_area.dirty = 0;
    ++nfp_import_generation;
    if (nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT) {
        nfp_device = DEVICE_DEACTIVE;
        return nfp_deactivate_binding;
    }
    return 0;
}
static uint64_t nfp_expire_imported_locked(void) {
    return nfp_figure == NFP_IMPORTED && nfp_import_lift_at && !nfp_area.dirty &&
        nfp_now_ns() >= nfp_import_lift_at ? nfp_lift_imported_locked() : 0;
}
static int nfp_place_dump(const char *path, int queued, uint64_t version) {
    uint8_t dump[0x60]; if (!nfp_read_dump(path, dump)) return 0;
    pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    if (nfp_figure != -1 || (queued && version != nfp_queue_version)) {
        pthread_mutex_unlock(&nfp_lock);
        if (off) hle_signal_system_event_binding(off);
        return -1;
    }
    memcpy(nfp_import_dump, dump, sizeof dump);
    memcpy(nfp_last_import_dump, dump, sizeof dump);
    nfp_last_import_valid = 1; nfp_last_figure = -1;
    nfp_figure = NFP_IMPORTED; nfp_import_queued = queued; nfp_import_advanced = 0;
    nfp_import_version = version; nfp_import_lift_at = 0; ++nfp_import_generation; nfp_area_load();
    void *seen = NULL;
    if (nfp_device == DEVICE_SEARCH || nfp_device == DEVICE_DEACTIVE) { nfp_device = DEVICE_ACTIVE; seen = activate_event; }
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    if (seen) { runtime_front_amiibo_picker(0); hle_signal_system_event(seen); }
    return 1;
}
int runtime_amiibo_scan(const char *path) { return nfp_place_dump(path, 0, 0); }
void runtime_amiibo_queue_set(const char *const *paths, size_t count) {
    char **copy = count ? calloc(count, sizeof *copy) : NULL;
    if (count && !copy) return;
    for (size_t i = 0; i < count; i++) {
        copy[i] = strdup(paths[i]);
        if (!copy[i]) { for (size_t j = 0; j < i; j++) free(copy[j]); free(copy); return; }
    }
    pthread_mutex_lock(&nfp_lock);
    for (size_t i = 0; i < nfp_queue_count; i++) free(nfp_queue[i]);
    free(nfp_queue); nfp_queue = copy; nfp_queue_count = count;
    if (nfp_next >= count) nfp_next = 0;
    ++nfp_queue_version;
    pthread_mutex_unlock(&nfp_lock);
}
size_t runtime_amiibo_queue_next_index(void) {
    pthread_mutex_lock(&nfp_lock); size_t next = nfp_next; pthread_mutex_unlock(&nfp_lock); return next;
}
int runtime_amiibo_next(void) {
    pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    uint64_t version = nfp_queue_version;
    char *path = nfp_queue_count && nfp_figure == -1 ? strdup(nfp_queue[nfp_next]) : NULL;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    if (!path) return -1;
    int result = nfp_place_dump(path, 1, version); free(path); return result;
}
/* Put the last selected tag back on the reader. This is useful when the game has
   finished a scan and the same amiibo should be read again without reopening the picker. */
int runtime_amiibo_rescan_current(void) {
    uint8_t dump[0x60]; int figure = -1, imported = 0; void *lift = NULL, *seen = NULL; uint64_t off = 0;
    pthread_mutex_lock(&nfp_lock);
    off = nfp_expire_imported_locked();
    if (nfp_figure == NFP_IMPORTED && nfp_area.dirty) {
        pthread_mutex_unlock(&nfp_lock);
        if (off) hle_signal_system_event_binding(off);
        return -1;
    }
    if (nfp_figure >= 0) figure = nfp_figure;
    else if (nfp_figure == NFP_IMPORTED) { imported = 1; memcpy(dump, nfp_import_dump, sizeof dump); }
    else if (nfp_last_import_valid) { imported = 1; memcpy(dump, nfp_last_import_dump, sizeof dump); }
    else if (nfp_last_figure >= 0) figure = nfp_last_figure;
    else {
        pthread_mutex_unlock(&nfp_lock);
        if (off) hle_signal_system_event_binding(off);
        return 0;
    }
    if (nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT) { nfp_device = DEVICE_DEACTIVE; lift = deactivate_event; }
    nfp_import_lift_at = 0; ++nfp_import_generation; nfp_area.dirty = nfp_area.open = 0;
    if (imported) {
        memcpy(nfp_import_dump, dump, sizeof dump); nfp_figure = NFP_IMPORTED;
        nfp_import_queued = nfp_import_advanced = 0; nfp_import_version = nfp_queue_version; nfp_area_load();
    } else nfp_figure = figure;
    if (nfp_device == DEVICE_SEARCH || nfp_device == DEVICE_DEACTIVE) { nfp_device = DEVICE_ACTIVE; seen = activate_event; }
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    if (lift) hle_signal_system_event(lift);
    if (seen) { runtime_front_amiibo_picker(0); hle_signal_system_event(seen); }
    fprintf(stderr, "[amiibo] rescan %s%s\n", imported ? "Imported amiibo" : figures[figure].name,
            seen ? " (seen by the game)" : " (waiting for the next scan)");
    return 1;
}
void runtime_amiibo_remove(void) { runtime_amiibo_place(-1); }
int runtime_amiibo_present(void) {
    pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    int present = nfp_figure != -1;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    return present;
}
static void *nfp_lift_imported(void *context) {
    uint64_t generation = (uint64_t)(uintptr_t)context;
    struct timespec delay = {0, 500000000}; nanosleep(&delay, NULL);
    pthread_mutex_lock(&nfp_lock);
    uint64_t binding = nfp_import_generation == generation ? nfp_expire_imported_locked() : 0;
    pthread_mutex_unlock(&nfp_lock);
    if (binding) hle_signal_system_event_binding(binding);
    return NULL;
}
static void nfp_arm_imported_lift_locked(void) {
    nfp_import_lift_at = nfp_now_ns() + 500000000ull;
    uint64_t generation = ++nfp_import_generation;
    pthread_t timer;
    if (!pthread_create(&timer, NULL, nfp_lift_imported, (void *)(uintptr_t)generation)) pthread_detach(timer);
}
static unsigned nfp_finalize(void) {
    pthread_mutex_lock(&nfp_lock);
    nfp_state = 0; nfp_device = DEVICE_INIT; nfp_figure = -1; nfp_last_figure = -1; nfp_last_import_valid = 0;
    nfp_import_lift_at = 0; nfp_area.open = nfp_area.dirty = 0;
    ++nfp_import_generation; activate_event = deactivate_event = NULL; nfp_deactivate_binding = 0;
    pthread_mutex_unlock(&nfp_lock);
    runtime_front_amiibo_picker(0);   /* a game that ends without stopping its scan */
    return 0;
}
static unsigned nfp_list(uint64_t *handles, int *count, int max) {
    if (!handles || !count) runtime_fail("nfp device list");
    if (max < 1) { *count = 0; return NFP_DEVICE_NOT_FOUND; }
    handles[0] = 1; *count = 1; return 0;
}
static unsigned nfp_npad_id(uint32_t *out, const void *h) { (void)h; if (!out) runtime_fail("nfp npad id"); *out = runtime_handheld_mode() ? 0x20u : 0u; return 0; }
static int nfp_device_state(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    int s = nfp_device;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    return s;
}
/* Auto-clear, as the console's nfp events are. */
static unsigned nfp_attach_activate(void *event, const void *h) {
    (void)h; if (!event) runtime_fail("nfp activate event");
    hle_bind_system_event(event, 1); pthread_mutex_lock(&nfp_lock); activate_event = event; pthread_mutex_unlock(&nfp_lock); return 0;
}
static unsigned nfp_attach_deactivate(void *event, const void *h) {
    (void)h; if (!event) runtime_fail("nfp deactivate event");
    hle_bind_system_event(event, 1); pthread_mutex_lock(&nfp_lock); deactivate_event = event; nfp_deactivate_binding = hle_system_event_binding(event); pthread_mutex_unlock(&nfp_lock); return 0;
}
static unsigned nfp_start_detection(const void *h) {
    (void)h; void *seen = NULL;
    pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    nfp_device = nfp_has_figure(nfp_figure) ? DEVICE_ACTIVE : DEVICE_SEARCH;
    if (nfp_has_figure(nfp_figure)) seen = activate_event;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    fprintf(stderr, "[amiibo] the game starts a scan%s\n", seen ? "; the waiting figure is seen" : "");
    if (seen) hle_signal_system_event(seen);
    else runtime_front_amiibo_picker(1);
    return 0;
}
static unsigned nfp_stop_detection(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    int scanned = nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT;
    uint64_t off = scanned ? (nfp_figure == NFP_IMPORTED ? nfp_lift_imported_locked() : 0) : 0;
    if (scanned && nfp_figure != NFP_IMPORTED) nfp_figure = -1;   /* this choice's one scan is done */
    nfp_device = DEVICE_INIT; nfp_import_lift_at = 0; ++nfp_import_generation;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    fprintf(stderr, "[amiibo] the game stops the scan%s\n", scanned ? " (a figure was seen)" : "");
    runtime_front_amiibo_picker(0);
    return 0;
}
/* The figure's state under nfp_lock: the table index, or -1 with *result set when the device is not in a state that allows the call. */
static int nfp_figure_in(int need_mount, unsigned *result) {
    pthread_mutex_lock(&nfp_lock);
    uint64_t off = nfp_expire_imported_locked();
    int ok = need_mount ? nfp_device == DEVICE_MOUNT : nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT;
    int f = ok ? nfp_figure : -1;
    *result = nfp_has_figure(f) ? 0 : nfp_device == DEVICE_DEACTIVE ? NFP_TAG_NOT_FOUND : NFP_WRONG_DEVICE_STATE;
    pthread_mutex_unlock(&nfp_lock);
    if (off) hle_signal_system_event_binding(off);
    return f;
}
static unsigned nfp_mount(const void *h, int model_type) {
    (void)h; (void)model_type; unsigned r = NFP_WRONG_DEVICE_STATE;
    pthread_mutex_lock(&nfp_lock);
    if (nfp_device == DEVICE_ACTIVE && nfp_has_figure(nfp_figure)) {
        nfp_device = DEVICE_MOUNT; r = 0;
        if (nfp_figure == NFP_IMPORTED) {
            if (nfp_import_queued && !nfp_import_advanced && nfp_import_version == nfp_queue_version && nfp_queue_count) {
                nfp_next = (nfp_next + 1) % nfp_queue_count; nfp_import_advanced = 1;
            }
            nfp_arm_imported_lift_locked();
        }
    }
    int f = nfp_figure; pthread_mutex_unlock(&nfp_lock);
    if (!r) fprintf(stderr, "[amiibo] the game reads %s\n", nfp_figure_name(f));
    return r;
}
static unsigned nfp_mount_target(const void *h, int model_type, int target) { (void)target; return nfp_mount(h, model_type); }
static unsigned nfp_unmount(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_device == DEVICE_MOUNT ? 0 : NFP_WRONG_DEVICE_STATE;
    if (!r) {
        nfp_device = DEVICE_ACTIVE; nfp_area.dirty = nfp_area.open = 0;
        uint64_t off = nfp_expire_imported_locked();
        pthread_mutex_unlock(&nfp_lock);
        if (off) hle_signal_system_event_binding(off);
        return r;
    }
    pthread_mutex_unlock(&nfp_lock); return r;
}
/* A stable 7-byte NTAG215 serial per figure (NXP's 0x04 first): the game tells figures apart by it, as by a real figure's. */
static unsigned nfp_tag_info(TagInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(0, &r); if (!nfp_has_figure(f)) return r;
    if (!out) runtime_fail("nfp tag info");
    memset(out, 0, sizeof *out);
    uint64_t x = nfp_figure_id(f) ^ 0xcbf29ce484222325ull;
    for (int i = 0; i < 4; i++) x = (x ^ (x >> 29)) * 0x100000001b3ull;
    out->uuid[0] = 0x04; for (int i = 1; i < 7; i++) out->uuid[i] = (uint8_t)(x >> (8 * i));
    if (f == NFP_IMPORTED) {
        memcpy(out->uuid, nfp_import_dump, 3);
        memcpy(out->uuid + 3, nfp_import_dump + 4, 4);
    }
    out->uuid_length = 7; out->protocol = 1; out->tag_type = 2;   /* NFC-A, type 2 tag */
    return 0;
}
/* The id's bytes as on the tag: character id (big-endian), variant, figure type, model number, series. */
static unsigned nfp_model_info(ModelInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (!nfp_has_figure(f)) return r;
    if (!out) runtime_fail("nfp model info");
    uint64_t id = nfp_figure_id(f); memset(out, 0, sizeof *out);
    out->character_id[0] = (uint8_t)(id >> 56); out->character_id[1] = (uint8_t)(id >> 48);
    out->character_variant = (uint8_t)(id >> 40); out->type = (uint8_t)(id >> 32);
    out->model_number = (uint16_t)(id >> 16); out->series = (uint8_t)(id >> 8);
    return 0;
}
static void today(uint16_t *year, uint8_t *month, uint8_t *day) {
    time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm);
    *year = (uint16_t)(tm.tm_year + 1900); *month = (uint8_t)(tm.tm_mon + 1); *day = (uint8_t)tm.tm_mday;
}
static unsigned nfp_common_info(CommonInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (!nfp_has_figure(f)) return r;
    if (!out) runtime_fail("nfp common info");
    memset(out, 0, sizeof *out); today(&out->year, &out->month, &out->day); out->application_area_size = 0xd8;
    if (f == NFP_IMPORTED) out->write_counter = (uint16_t)nfp_import_dump[0x12] | (uint16_t)nfp_import_dump[0x11] << 8;
    return 0;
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
/* Built-in figures keep their original nickname; imported dumps get a synthesized unencrypted owner. */
static unsigned nfp_register_info(RegisterInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (!nfp_has_figure(f)) return r;
    if (!out) runtime_fail("nfp register info");
    memset(out, 0, sizeof *out); today(&out->year, &out->month, &out->day);
    if (f == NFP_IMPORTED) nfp_default_mii(out->mii_char_info);
    snprintf(out->nickname, 11, "%s", nfp_figure_name(f));
    return 0;
}
/* Only imported dumps have a per-UID application area. Built-in figures keep their original read-only behavior. */
static unsigned nfp_area_ready(void) {
    if (nfp_device != DEVICE_MOUNT) return NFP_WRONG_DEVICE_STATE;
    return nfp_figure == NFP_IMPORTED ? 0 : NFP_NO_APPLICATION_AREA;
}
static unsigned nfp_open_application_area(const void *h, uint32_t access_id) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_area_ready();
    if (!r) r = !nfp_area.made ? NFP_NO_APPLICATION_AREA : nfp_area.id != access_id ? NFP_WRONG_AREA : 0;
    nfp_area.open = r == 0;
    pthread_mutex_unlock(&nfp_lock); return r;
}
static unsigned nfp_application_area(void *buffer, size_t *size, const void *h, size_t capacity) {
    (void)h; if (size) *size = 0;
    pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_area_ready();
    if (!r && !nfp_area.open) r = NFP_NO_APPLICATION_AREA;
    if (!r) { if (capacity > NFP_AREA_SIZE) capacity = NFP_AREA_SIZE;
        if (buffer && capacity) memcpy(buffer, nfp_area.data, capacity);
        if (size) *size = buffer ? capacity : 0;
    }
    pthread_mutex_unlock(&nfp_lock); return r;
}
static unsigned nfp_flush(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_area_ready();
    int was_dirty = nfp_area.dirty;
    if (!r && nfp_area.dirty && !nfp_area_save()) r = NFP_WRITE_FAILED;
    if (!r && was_dirty && nfp_figure == NFP_IMPORTED && nfp_device == DEVICE_MOUNT && !nfp_area.dirty)
        nfp_arm_imported_lift_locked();
    pthread_mutex_unlock(&nfp_lock); return r;
}
static unsigned nfp_set_area(const void *h, const void *data, size_t size) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_area_ready();
    if (!r && !nfp_area.open) r = NFP_NO_APPLICATION_AREA;
    if (!r && (size > NFP_AREA_SIZE || (size && !data))) r = NFP_BAD_SIZE;
    if (!r) { memset(nfp_area.data, 0, NFP_AREA_SIZE); if (size) memcpy(nfp_area.data, data, size); nfp_area.dirty = 1; }
    pthread_mutex_unlock(&nfp_lock); return r;
}
static unsigned nfp_create_area(const void *h, const uint8_t *info, int recreate) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_area_ready();
    if (!r && !info) r = NFP_BAD_SIZE;
    if (!r) {
        uint32_t id; const void *data; uint64_t size;
        memcpy(&id, info, 4); memcpy(&data, info + 8, 8); memcpy(&size, info + 16, 8);
        if (nfp_area.made && !recreate) r = NFP_AREA_EXISTS;
        else if (size > NFP_AREA_SIZE || (size && !data)) r = NFP_BAD_SIZE;
        else {
            uint8_t previous[NFP_AREA_SIZE]; memcpy(previous, nfp_area.data, NFP_AREA_SIZE);
            uint32_t old_id = nfp_area.id; int old_made = nfp_area.made, old_dirty = nfp_area.dirty, old_open = nfp_area.open;
            memset(nfp_area.data, 0, NFP_AREA_SIZE); if (size) memcpy(nfp_area.data, data, (size_t)size);
            nfp_area.id = id; nfp_area.made = nfp_area.dirty = 1; nfp_area.open = 0;
            if (!nfp_area_save()) {
                memcpy(nfp_area.data, previous, NFP_AREA_SIZE); nfp_area.id = old_id;
                nfp_area.made = old_made; nfp_area.dirty = old_dirty; nfp_area.open = old_open;
                r = NFP_WRITE_FAILED;
            }
        }
    }
    pthread_mutex_unlock(&nfp_lock); return r;
}
static unsigned nfp_create(const void *h, const uint8_t *info) { return nfp_create_area(h, info, 0); }
static unsigned nfp_recreate(const void *h, const uint8_t *info) { return nfp_create_area(h, info, 1); }
