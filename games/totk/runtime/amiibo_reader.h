/* The virtual amiibo reader of the Zelda games on the Mac (runtime.h RUNTIME_AMIIBO), included by applet_host.c.
   One reader. The amiibo menu and the picker (amiibo_picker.h) put a figure on it, known only by its 8-byte amiibo id (head and
   tail as AmiiboAPI lists them): no dump, no keys. The games only read figures: both editions of Tears of the Kingdom 1.4.3
   import 14 nn::nfp calls and none of the write calls, both editions of Breath of the Wild 1.9.0 import 20, one of them
   (StartRestorer, for a damaged figure) not made here since no figure here is ever damaged. No figure carries an application
   area, so Wolf Link reads as one never used with Twilight Princess HD (3 hearts). A figure stays on the reader until the game
   stops detection after it was seen, so each choice is one scan; the menu can also take it off. A scan that starts with no
   figure waiting shows the picker in the game window; the end of the scan closes it. */
#pragma once
#include <time.h>
#define NFP_WRONG_DEVICE_STATE 0x9273u   /* description 73 */
#define NFP_TAG_NOT_FOUND 0xc273u        /* description 97 */
#define NFP_NO_APPLICATION_AREA 0x10073u /* description 128 */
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
int runtime_amiibo_count(void) { return (int)(sizeof figures / sizeof *figures); }
const char *runtime_amiibo_name(int i) { return i >= 0 && i < runtime_amiibo_count() ? figures[i].name : NULL; }
int runtime_amiibo_current(void) { pthread_mutex_lock(&nfp_lock); int f = nfp_figure; pthread_mutex_unlock(&nfp_lock); return f; }
/* Main thread (the menu). A figure already seen by the game is lifted first; the new one is seen at once if the game is searching. */
void runtime_amiibo_place(int i) {
    if (i >= runtime_amiibo_count()) i = -1;
    void *lift = NULL, *seen = NULL;
    pthread_mutex_lock(&nfp_lock);
    if (nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT) { nfp_device = DEVICE_DEACTIVE; lift = deactivate_event; }
    nfp_figure = i;
    if (i >= 0 && nfp_device == DEVICE_SEARCH) { nfp_device = DEVICE_ACTIVE; seen = activate_event; }
    pthread_mutex_unlock(&nfp_lock);
    fprintf(stderr, i >= 0 ? "[amiibo] %s on the reader%s\n" : "[amiibo] reader empty\n", i >= 0 ? figures[i].name : "", seen ? "" : " (seen at the next scan)");
    if (lift) hle_signal_system_event(lift);
    if (seen) hle_signal_system_event(seen);
}
static unsigned nfp_finalize(void) {
    pthread_mutex_lock(&nfp_lock); nfp_state = 0; nfp_device = DEVICE_INIT; activate_event = deactivate_event = NULL; pthread_mutex_unlock(&nfp_lock);
    runtime_front_amiibo_picker(0);   /* a game that ends without stopping its scan */
    return 0;
}
static unsigned nfp_list(uint64_t *handles, int *count, int max) {
    if (!handles || !count) runtime_fail("nfp device list");
    if (max < 1) { *count = 0; return NFP_DEVICE_NOT_FOUND; }
    handles[0] = 1; *count = 1; return 0;
}
static unsigned nfp_npad_id(uint32_t *out, const void *h) { (void)h; if (!out) runtime_fail("nfp npad id"); *out = runtime_handheld_mode() ? 0x20u : 0u; return 0; }
static int nfp_device_state(const void *h) { (void)h; pthread_mutex_lock(&nfp_lock); int s = nfp_device; pthread_mutex_unlock(&nfp_lock); return s; }
/* Auto-clear, as the console's nfp events are. */
static unsigned nfp_attach_activate(void *event, const void *h) {
    (void)h; if (!event) runtime_fail("nfp activate event");
    hle_bind_system_event(event, 1); pthread_mutex_lock(&nfp_lock); activate_event = event; pthread_mutex_unlock(&nfp_lock); return 0;
}
static unsigned nfp_attach_deactivate(void *event, const void *h) {
    (void)h; if (!event) runtime_fail("nfp deactivate event");
    hle_bind_system_event(event, 1); pthread_mutex_lock(&nfp_lock); deactivate_event = event; pthread_mutex_unlock(&nfp_lock); return 0;
}
static unsigned nfp_start_detection(const void *h) {
    (void)h; void *seen = NULL;
    pthread_mutex_lock(&nfp_lock);
    nfp_device = nfp_figure >= 0 ? DEVICE_ACTIVE : DEVICE_SEARCH;
    if (nfp_figure >= 0) seen = activate_event;
    pthread_mutex_unlock(&nfp_lock);
    fprintf(stderr, "[amiibo] the game starts a scan%s\n", seen ? "; the waiting figure is seen" : "");
    if (seen) hle_signal_system_event(seen);
    else runtime_front_amiibo_picker(1);
    return 0;
}
static unsigned nfp_stop_detection(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    int scanned = nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT;
    if (scanned) nfp_figure = -1;   /* this choice's one scan is done */
    nfp_device = DEVICE_INIT; pthread_mutex_unlock(&nfp_lock);
    fprintf(stderr, "[amiibo] the game stops the scan%s\n", scanned ? " (a figure was seen)" : "");
    runtime_front_amiibo_picker(0);
    return 0;
}
/* The figure's state under nfp_lock: the table index, or -1 with *result set when the device is not in a state that allows the call. */
static int nfp_figure_in(int need_mount, unsigned *result) {
    pthread_mutex_lock(&nfp_lock);
    int ok = need_mount ? nfp_device == DEVICE_MOUNT : nfp_device == DEVICE_ACTIVE || nfp_device == DEVICE_MOUNT;
    int f = ok ? nfp_figure : -1;
    *result = f >= 0 ? 0 : nfp_device == DEVICE_DEACTIVE ? NFP_TAG_NOT_FOUND : NFP_WRONG_DEVICE_STATE;
    pthread_mutex_unlock(&nfp_lock);
    return f;
}
static unsigned nfp_mount(const void *h, int model_type) {
    (void)h; (void)model_type; unsigned r = NFP_WRONG_DEVICE_STATE;
    pthread_mutex_lock(&nfp_lock);
    if (nfp_device == DEVICE_ACTIVE && nfp_figure >= 0) { nfp_device = DEVICE_MOUNT; r = 0; }
    int f = nfp_figure; pthread_mutex_unlock(&nfp_lock);
    if (!r) fprintf(stderr, "[amiibo] the game reads %s\n", figures[f].name);
    return r;
}
static unsigned nfp_mount_target(const void *h, int model_type, int target) { (void)target; return nfp_mount(h, model_type); }
static unsigned nfp_unmount(const void *h) {
    (void)h; pthread_mutex_lock(&nfp_lock);
    unsigned r = nfp_device == DEVICE_MOUNT ? 0 : NFP_WRONG_DEVICE_STATE;
    if (!r) nfp_device = DEVICE_ACTIVE;
    pthread_mutex_unlock(&nfp_lock); return r;
}
/* A stable 7-byte NTAG215 serial per figure (NXP's 0x04 first): the game tells figures apart by it, as by a real figure's. */
static unsigned nfp_tag_info(TagInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(0, &r); if (f < 0) return r;
    if (!out) runtime_fail("nfp tag info");
    memset(out, 0, sizeof *out);
    uint64_t x = figures[f].id ^ 0xcbf29ce484222325ull;
    for (int i = 0; i < 4; i++) x = (x ^ (x >> 29)) * 0x100000001b3ull;
    out->uuid[0] = 0x04; for (int i = 1; i < 7; i++) out->uuid[i] = (uint8_t)(x >> (8 * i));
    out->uuid_length = 7; out->protocol = 1; out->tag_type = 2;   /* NFC-A, type 2 tag */
    return 0;
}
/* The id's bytes as on the tag: character id (big-endian), variant, figure type, model number, series. */
static unsigned nfp_model_info(ModelInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (f < 0) return r;
    if (!out) runtime_fail("nfp model info");
    uint64_t id = figures[f].id; memset(out, 0, sizeof *out);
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
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (f < 0) return r;
    if (!out) runtime_fail("nfp common info");
    memset(out, 0, sizeof *out); today(&out->year, &out->month, &out->day); out->application_area_size = 0xd8;
    return 0;
}
/* Registered to no Mii; the nickname is the figure's name, cut to the console's 10 characters. */
static unsigned nfp_register_info(RegisterInfo *out, const void *h) {
    (void)h; unsigned r; int f = nfp_figure_in(1, &r); if (f < 0) return r;
    if (!out) runtime_fail("nfp register info");
    memset(out, 0, sizeof *out); today(&out->year, &out->month, &out->day);
    snprintf(out->nickname, 11, "%s", figures[f].name);
    return 0;
}
static unsigned nfp_open_application_area(const void *h, uint32_t access_id) {
    unsigned r; int f = nfp_figure_in(1, &r); if (f < 0) return r;
    fprintf(stderr, "[amiibo] %s has no application area for %#x\n", figures[f].name, access_id); (void)h;
    return NFP_NO_APPLICATION_AREA;
}
static unsigned nfp_application_area(void *buffer, size_t *size, const void *h, size_t capacity) {
    (void)buffer; (void)h; (void)capacity; if (size) *size = 0;
    unsigned r; return nfp_figure_in(1, &r) < 0 ? r : NFP_NO_APPLICATION_AREA;
}
