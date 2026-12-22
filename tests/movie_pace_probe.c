/* The host movie::Decoder (a game's runtime/movie_host.c): the pictures of the two formats libvpx decodes, VP8 and VP9, and
   the pacing when the game seeks or loops without Flush.
   Every Zelda-line port has a movie_host.c that hands decoded frames over when their presentation time is due, counted
   from an anchor (the host time and pts of the first frame handed over) that only Flush and Stop dropped. Mario Kart 8
   Deluxe's mode-menu preview is one H.264 file of clips: A on Grand Prix moves the reader from ~10 s to the engine-class
   clip at 144 s without a Flush, and the menu opens only when that clip's first frame comes out. Counted from the old
   anchor, the menu waited 134 s on the Mac with every output slot held (2026-11-22). shared/runtime/movie_pace.h: a pts
   going back or jumping more than 1 s ahead starts the count again.
   Built against one game's runtime/movie_host.c (-I that game's runtime/; tests/test_movie_pacing.py builds it for
   every port, games/mk8dx/tests/test_mk8dx.py for Mario Kart). Here, with no game file: VP8 and VP9 frames from libvpx's
   own encoder, a fake clock that moves one 60 Hz game frame per tick, and the game's side as stand-ins (as
   games/eow/tests/movie_stop): each tick calls movie_host_tick (a present), acquires one output, copies its picture and
   releases it. In both formats:
   - every constructor the port answers by name keeps the decoder on the host. VP8 used to be left to the library, whose
     decoder opens the console's video hardware and stops the program (Mario Kart 8 Deluxe's DialogMovie.webm and
     ChgCredits.webm, a player's crash 461, December 2026);
   - every picture is, byte for byte, the one libvpx's own decoder gets from that frame, also after a Flush, which starts a
     new decoder;
   - forward: pts 16.7, 33.3, 50 ms, then 144.0167, 144.0333, 144.05 s: every frame comes out, one per tick, the frame
     after the jump on the tick after the one before it (without the rule: ~8,000 ticks later);
   - backward (a loop): pts 5.0167 .. 5.05 s, then 16.7 .. 50 ms: every frame comes out, none dropped as "late" (without
     the rule the frames after the jump were all due at once and two of three were dropped).
   Prints one JSON line; exit 0 = pass. */
#include "movie_host.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vpx/vp8cx.h>
#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>
#include <vpx/vpx_encoder.h>

/* The host functions a port's movie_host.c calls outside itself; only the texture-mode paths (not run here) reach the
   graphics ones. Weak, so a port that links its own keeps it. */
#define WEAK __attribute__((weak))
WEAK _Noreturn void runtime_fail(const char *s) { fprintf(stderr, "movie pace probe: runtime_fail: %s\n", s); exit(3); }
static void left_to_the_library(void *obj, int type, int format, int mode, int priority);
WEAK void *runtime_symbol(const char *name) { return !strncmp(name, "_ZN5movie7DecoderC", 18) ? (void *)left_to_the_library : NULL; }
WEAK void dm_nvn_write_texels(const void *t, const void *r, const void *src) { (void)t; (void)r; (void)src; }   /* eow */
WEAK int dm_nvn_texture_write_rgba(const void *obj, int w, int h, const void *rgba) { (void)obj; (void)w; (void)h; (void)rgba; return 0; }   /* lm3, mvdk */
WEAK void *nvn_slot_fn(const char *name) { (void)name; return NULL; }   /* dread */
WEAK void dm_guest_write_prepare(void *addr, size_t n) { (void)addr; (void)n; }   /* p5r, w3: write tracking before the copy out */

static int checks;
static void need(int c, const char *fmt, ...) {
    checks++;
    if (c) return;
    va_list ap; va_start(ap, fmt); fprintf(stderr, "movie pace probe: FAILED: "); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
    printf("{\"test\":\"movie_pace\",\"status\":\"fail\",\"checks\":%d}\n", checks);
    exit(1);
}
static void left_to_the_library(void *obj, int type, int format, int mode, int priority) {
    (void)obj; (void)priority;
    need(0, "decoder type %d mode %d format %d is left to the library, which opens the console's video hardware and stops the program", type, mode, format);
}

/* ---- stand-ins for the game (movie::Buffer, movie::MediaData, nn::os events) ---- */
typedef struct { int offset, size; void *data; size_t cap; } Buf;
static void buf_set_range(void *b, int o, int s) { ((Buf *)b)->offset = o; ((Buf *)b)->size = s; }
static void buf_set_data(void *b, void *d, size_t c) { ((Buf *)b)->data = d; ((Buf *)b)->cap = c; }
static void *buf_base(const void *b) { return ((const Buf *)b)->data; }
static size_t buf_capacity(const void *b) { return ((const Buf *)b)->cap; }
typedef struct { const char *mime; int w, h; } Md;
static bool md_find_int32(const void *m, const char *k, int *v) {
    const Md *d = m; if (!strcmp(k, "width")) { *v = d->w; return true; } if (!strcmp(k, "height")) { *v = d->h; return true; }
    return false;
}
static bool md_find_string(const void *m, const char *k, const char **v) {
    if (strcmp(k, "mime")) return false; *v = ((const Md *)m)->mime; return true;
}
static void md_set_int32(void *m, const char *k, int v) { (void)m; (void)k; (void)v; }
static void md_set_rect(void *m, const char *k, int l, int t, int r, int b) { (void)m; (void)k; (void)l; (void)t; (void)r; (void)b; }
static void md_set_string(void *m, const char *k, const char *v) { (void)m; (void)k; (void)v; }
static void signal_event(void *ev) { (void)ev; }
static char fake_vtable[0xa8];

static uint64_t clock_ns;
static uint64_t fake_clock(void) { return clock_ns; }

typedef void (*ctor_t)(void *, int, int, int, int); typedef void (*obj_t)(void *);
typedef int (*md_t)(void *, void *); typedef int (*int_t)(void *); typedef int (*pp_t)(void *, int *, int *);
typedef int (*ib_t)(void *, int, void *); typedef int (*send_t)(void *, int, int, int, int64_t, unsigned);
typedef int (*acq_t)(void *, int *, int64_t *, unsigned *, int *); typedef int (*i_t)(void *, int);
#define E(t, w) ((t)movie_host_entry(w))
enum { W = 64, H = 64, FRAMES = 6, MAX_TICKS = 600 };
#define TICK_NS 16667000ULL   /* one 60 Hz game frame (rounded up to whole microseconds, as the pts are) */

/* The library's number and name for each format (movie::DecoderType, the "mime" of a movie file's track). */
typedef struct { const char *name, *mime; int type; vpx_codec_iface_t *(*encoder)(void), *(*decoder)(void); } Format;
static const Format FORMATS[] = {{"VP8", "video/x-vnd.on2.vp8", 2, vpx_codec_vp8_cx, vpx_codec_vp8_dx},
                                 {"VP9", "video/x-vnd.on2.vp9", 3, vpx_codec_vp9_cx, vpx_codec_vp9_dx}};
enum { PICTURE = W * H + W / 2 * (H / 2) * 2 };   /* what the game is told: rows of luma, then U and V alternating */
static uint8_t expected[FRAMES][PICTURE];

/* FRAMES frames of a W x H picture, from libvpx's encoder. */
static void encode(const Format *f, uint8_t *out[FRAMES], size_t sizes[FRAMES]) {
    vpx_codec_enc_cfg_t cfg; vpx_codec_ctx_t enc;
    need(vpx_codec_enc_config_default(f->encoder(), &cfg, 0) == VPX_CODEC_OK, "%s: encoder config", f->name);
    cfg.g_w = W; cfg.g_h = H; cfg.g_timebase.num = 1; cfg.g_timebase.den = 60; cfg.g_lag_in_frames = 0;
    need(vpx_codec_enc_init(&enc, f->encoder(), &cfg, 0) == VPX_CODEC_OK, "%s: encoder init", f->name);
    vpx_image_t img; need(vpx_img_alloc(&img, VPX_IMG_FMT_I420, W, H, 1) != NULL, "image");
    int n = 0;
    for (int i = 0; i < FRAMES; i++) {
        for (int y = 0; y < H; y++) memset(img.planes[0] + y * img.stride[0], (y * 4 + i * 16) & 0xff, W);
        for (int p = 1; p < 3; p++) for (int y = 0; y < H / 2; y++) memset(img.planes[p] + y * img.stride[p], p * 80 + i * 4, W / 2);
        need(vpx_codec_encode(&enc, &img, i, 1, i == 0 ? VPX_EFLAG_FORCE_KF : 0, VPX_DL_GOOD_QUALITY) == VPX_CODEC_OK, "%s: encode", f->name);
        vpx_codec_iter_t it = NULL; const vpx_codec_cx_pkt_t *pkt;
        while ((pkt = vpx_codec_get_cx_data(&enc, &it)) != NULL) {
            if (pkt->kind != VPX_CODEC_CX_FRAME_PKT || n == FRAMES) continue;
            out[n] = malloc(pkt->data.frame.sz); memcpy(out[n], pkt->data.frame.buf, pkt->data.frame.sz);
            sizes[n++] = pkt->data.frame.sz;
        }
    }
    vpx_img_free(&img); vpx_codec_destroy(&enc);
    need(n == FRAMES, "%d %s frames encoded", n, f->name);
}

/* expected[i] = the picture libvpx's own decoder gets from frame i. */
static void decode(const Format *f, uint8_t *frames[FRAMES], const size_t sizes[FRAMES]) {
    vpx_codec_ctx_t dec; need(vpx_codec_dec_init(&dec, f->decoder(), NULL, 0) == VPX_CODEC_OK, "%s: libvpx's decoder", f->name);
    for (int i = 0; i < FRAMES; i++) {
        need(vpx_codec_decode(&dec, frames[i], (unsigned)sizes[i], NULL, 0) == VPX_CODEC_OK, "%s: libvpx decodes frame %d", f->name, i);
        vpx_codec_iter_t it = NULL; const vpx_image_t *img = vpx_codec_get_frame(&dec, &it);
        need(img && img->d_w == W && img->d_h == H, "%s: libvpx's picture %d", f->name, i);
        uint8_t *out = expected[i];
        for (int y = 0; y < H; y++, out += W) memcpy(out, img->planes[0] + y * img->stride[0], W);
        for (int y = 0; y < H / 2; y++) for (int x = 0; x < W / 2; x++) for (int p = 1; p < 3; p++) *out++ = img->planes[p][y * img->stride[p] + x];
        need(i == 0 || memcmp(expected[i], expected[i - 1], PICTURE), "%s: pictures %d and %d differ", f->name, i - 1, i);
    }
    vpx_codec_destroy(&dec);
}

static void send(void *dec, const Format *f, uint8_t *frames[], const size_t sizes[], const int64_t pts[], int n) {
    for (int i = 0; i < n; i++) {
        int idx = -1, rem = 0; need(E(pp_t, MOVIE_ACQUIRE_INPUT)(dec, &idx, &rem) == 0, "%s: input %d", f->name, i);
        Buf ib = {0}; need(E(ib_t, MOVIE_GET_INPUT)(dec, idx, &ib) == 0 && ib.cap >= sizes[i], "%s: input buffer", f->name);
        memcpy(ib.data, frames[i], sizes[i]);
        need(E(send_t, MOVIE_SEND_INPUT)(dec, idx, 0, (int)sizes[i], pts[i], 0) == 0, "%s: send frame %d", f->name, i);
    }
}

/* Configure, Start and send the frames with the given pts (no Flush anywhere, as the game; `flush`: some of them, a Flush,
   and all of them again), then tick the clock one game frame at a time, taking at most one output per tick as the game does.
   got[i] = pts of the i-th frame out, at[i] = the tick it came out on. Returns how many came out. */
static int play(void *dec, const Format *f, uint8_t *frames[], const size_t sizes[], const int64_t pts[FRAMES], int flush, int64_t got[FRAMES], int at[FRAMES]) {
    Md fmt = {f->mime, W, H};
    need(E(md_t, MOVIE_CONFIGURE)(dec, &fmt) == 0, "%s: Configure", f->name);
    need(E(int_t, MOVIE_START)(dec) == 0, "%s: Start", f->name);
    if (flush) { send(dec, f, frames, sizes, pts, FRAMES / 2); need(E(int_t, MOVIE_FLUSH)(dec) == 0, "%s: Flush", f->name); }
    send(dec, f, frames, sizes, pts, FRAMES);
    int n = 0;
    for (int tick = 1; tick <= MAX_TICKS && n < FRAMES; tick++) {
        clock_ns += TICK_NS; movie_host_tick();
        int idx = -1, rem = 0; int64_t t = 0; unsigned fl = 0;
        if (E(acq_t, MOVIE_ACQUIRE_OUTPUT)(dec, &idx, &t, &fl, &rem) != 0) continue;
        need(idx >= 0 && !(fl & 4), "%s: a frame, not end of stream", f->name);
        int frame = 0; while (frame < FRAMES && pts[frame] != t) frame++;
        need(frame < FRAMES, "%s: a frame with pts %lld was never sent", f->name, (long long)t);
        static uint8_t picture[PICTURE + 1]; memset(picture, 0xa5, sizeof picture); Buf ob = {0, 0, picture, PICTURE};
        need(E(ib_t, MOVIE_GET_OUTPUT)(dec, idx, &ob) == 0 && ob.offset == 0 && ob.size == PICTURE, "%s: the output buffer of frame %d", f->name, frame);
        need(!memcmp(picture, expected[frame], PICTURE) && picture[PICTURE] == 0xa5, "%s: frame %d is the picture libvpx decodes", f->name, frame);
        got[n] = t; at[n++] = tick;
        need(E(i_t, MOVIE_RELEASE_OUTPUT)(dec, idx) == 0, "%s: release output %d", f->name, idx);
    }
    need(E(int_t, MOVIE_STOP)(dec) == 0, "%s: Stop", f->name);
    return n;
}

static void check_run(const Format *f, const char *what, const int64_t pts[FRAMES], int n, const int64_t got[FRAMES], const int at[FRAMES]) {
    need(n == FRAMES, "%s, %s: %d of %d frames came out within %d game frames (the rest held or dropped)", f->name, what, n, FRAMES, MAX_TICKS);
    for (int i = 0; i < FRAMES; i++) need(got[i] == pts[i], "%s, %s: frame %d has pts %lld, expected %lld (dropped or out of order)", f->name, what, i, (long long)got[i], (long long)pts[i]);
    for (int i = 1; i < FRAMES; i++) need(at[i] == at[i - 1] + 1, "%s, %s: frame %d came out %d game frames after frame %d", f->name, what, i, at[i] - at[i - 1], i - 1);
}

/* The library's constructors by the names the games import: with the decoder thread's priority and (SDK 4.4: Mario Kart 8
   Deluxe) without it. A port that does not answer the second leaves it to the library, whose code calls the first. */
#define CTOR(kind) "_ZN5movie7DecoderC" kind "ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE"
static void constructors(const Format *f) {
    static const struct { const char *name; int priority; } ctors[] = {{CTOR("1") "i", 1}, {CTOR("2") "i", 1}, {CTOR("1"), 0}, {CTOR("2"), 0}};
    typedef void (*ctor3_t)(void *, int, int, int);
    for (size_t i = 0; i < sizeof ctors / sizeof *ctors; i++) {
        void *fn = runtime_movie_override(ctors[i].name), *dec[2] = {0};
        need(fn || !ctors[i].priority, "%s is answered", ctors[i].name);
        if (!fn) continue;
        if (ctors[i].priority) ((ctor_t)fn)(dec, f->type, 4, 1, 16); else ((ctor3_t)fn)(dec, f->type, 4, 1);
        need(dec[1] != NULL, "%s decoder on the host (%s)", f->name, ctors[i].name);
        E(obj_t, MOVIE_D2)(dec);
        need(dec[1] == NULL, "%s decoder destroyed", f->name);
    }
}

static void format(const Format *f) {
    uint8_t *frames[FRAMES]; size_t sizes[FRAMES];
    encode(f, frames, sizes); decode(f, frames, sizes);
    constructors(f);
    void *dec[2] = {0}; E(ctor_t, MOVIE_CTOR)(dec, f->type, 4, 1, 16);
    need(dec[1] != NULL, "%s decoder on the host", f->name);
    void *events[4] = {&events[0], &events[1], &events[2], &events[3]};
    need(E(md_t, MOVIE_REGISTER_EVENTS)(dec, events) == 0, "%s: RegisterClientEvents", f->name);

    int64_t got[FRAMES]; int at[FRAMES];
    static const int64_t forward[FRAMES] = {16666, 33333, 50000, 144016666, 144033333, 144050000};
    check_run(f, "forward seek", forward, play(dec, f, frames, sizes, forward, 0, got, at), got, at);
    static const int64_t backward[FRAMES] = {5016666, 5033333, 5050000, 16666, 33333, 50000};
    check_run(f, "loop back", backward, play(dec, f, frames, sizes, backward, 0, got, at), got, at);
    static const int64_t steady[FRAMES] = {16666, 33333, 50000, 66666, 83333, 100000};
    check_run(f, "after a Flush", steady, play(dec, f, frames, sizes, steady, 1, got, at), got, at);

    E(obj_t, MOVIE_D2)(dec);
    for (int i = 0; i < FRAMES; i++) free(frames[i]);
}

int main(void) {
    /* Designated: the ports' MovieGuest differ in their optional members (Odyssey's H.264 codec data, Dread's NVNsync). */
    MovieGuest api = {.signal_event = signal_event, .buf_set_range = buf_set_range, .buf_set_data = buf_set_data,
                      .buf_base = buf_base, .buf_capacity = buf_capacity, .md_find_int32 = md_find_int32,
                      .md_find_string = md_find_string, .md_set_int32 = md_set_int32, .md_set_rect = md_set_rect,
                      .md_set_string = md_set_string, .vptr = fake_vtable + 0x10,
                      .orig = {[MOVIE_CTOR] = (void *)left_to_the_library}};
    movie_host_set_guest(&api);
    movie_host_set_clock(fake_clock);
    clock_ns = 1000000000ULL;
    for (size_t i = 0; i < sizeof FORMATS / sizeof *FORMATS; i++) format(&FORMATS[i]);
    printf("{\"test\":\"movie_pace\",\"status\":\"pass\",\"checks\":%d}\n", checks);
    return 0;
}
