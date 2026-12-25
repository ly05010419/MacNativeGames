/* The H.264 movies of Luigi's Mansion 3 (and Ori, which shares its part of shared/runtime/movie_host.c): decoder type 1,
   mode 2, output format 3 (packed RGBA). They were left to the library in the game's files, which reads through a surface
   the Mac does not have: the game ended as such a movie began (crashes 1594-1596, 2026-12-24).
   No game file: VideoToolbox's encoder makes the frames of a flat colour each. The game's side is stand-ins, as in
   tests/movie_pace_probe.c. Every constructor by name keeps the decoder on the host; the parameter sets come from the
   format's avcC record; every frame comes out once, in order, in its colour; then the end of stream, with the time of the
   last frame although the game's own is garbage; a Flush starts again. Prints one JSON line; exit 0 = pass. */
#include "movie_host.h"
#include <VideoToolbox/VideoToolbox.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static void need(int c, const char *fmt, ...) {
    checks++;
    if (c) return;
    va_list ap; va_start(ap, fmt); fprintf(stderr, "movie avc probe: FAILED: "); vfprintf(stderr, fmt, ap); fputc('\n', stderr); va_end(ap);
    printf("{\"test\":\"movie_avc\",\"status\":\"fail\",\"checks\":%d}\n", checks);
    exit(1);
}
typedef struct { int offset, size; void *data; size_t cap; } Buf;
typedef struct { const char *mime; int w, h; Buf avcc; } Md;
static void buf_set_range(void *b, int o, int s) { ((Buf *)b)->offset = o; ((Buf *)b)->size = s; }
static void buf_set_data(void *b, void *d, size_t c) { ((Buf *)b)->data = d; ((Buf *)b)->cap = c; }
static void *buf_base(const void *b) { return ((const Buf *)b)->data; }
static size_t buf_capacity(const void *b) { return ((const Buf *)b)->cap; }
static const void *buffer_data(const void *b) { return ((const Buf *)b)->data; }
static size_t buffer_size(const void *b) { return (size_t)((const Buf *)b)->size; }
static bool find_buffer(const void *m, const char *k, void **out) { if (strcmp(k, "avcc")) return false; *out = (void *)&((const Md *)m)->avcc; return true; }
static bool md_find_int32(const void *m, const char *k, int *v) {
    const Md *d = m; if (!strcmp(k, "width")) { *v = d->w; return true; } if (!strcmp(k, "height")) { *v = d->h; return true; } return false;
}
static bool md_find_string(const void *m, const char *k, const char **v) { if (strcmp(k, "mime")) return false; *v = ((const Md *)m)->mime; return true; }
static void md_set_int32(void *m, const char *k, int v) { (void)m; (void)k; (void)v; }
static void md_set_rect(void *m, const char *k, int l, int t, int r, int b) { (void)m; (void)k; (void)l; (void)t; (void)r; (void)b; }
static void md_set_string(void *m, const char *k, const char *v) { (void)m; (void)k; (void)v; }
static void signal_event(void *ev) { (void)ev; }
static char fake_vtable[0xa8];
static void left_to_the_library(void *obj, int type, int format, int mode, int priority) {
    (void)obj; (void)priority;
    need(0, "decoder type %d mode %d format %d is left to the library, which has no surface to draw on here", type, mode, format);
}
_Noreturn void runtime_fail(const char *s) { fprintf(stderr, "movie avc probe: runtime_fail: %s\n", s); exit(3); }
void *runtime_symbol(const char *n) {
    if (!strncmp(n, "_ZN5movie7DecoderC", 18)) return (void *)left_to_the_library;
    if (!strcmp(n, "_ZNK5movie6Buffer4DataEv")) return (void *)buffer_data;
    if (!strcmp(n, "_ZNK5movie6Buffer4SizeEv")) return (void *)buffer_size;
    if (!strcmp(n, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE")) return (void *)find_buffer;
    return NULL;
}
enum { W = 320, H = 192, FRAMES = 12 };
static uint8_t texture[W * H * 4];
static int texture_object;   /* the game hands a texture object, not memory (movie_host.c h_get_output) */
int dm_nvn_texture_write_rgba(const void *obj, int w, int h, const void *rgba) {
    if (obj != &texture_object || w != W || h != H) return 0;
    memcpy(texture, rgba, sizeof texture); return 1;
}
static uint64_t clock_ns;
static uint64_t fake_clock(void) { return clock_ns; }

static uint8_t *sample[FRAMES], avcc[512]; static int sample_size[FRAMES], samples, avcc_size;
static int level(int i) { return 20 + i * 18; }   /* frame i: red = level, green = 255 - level, blue = 128 */
static void encoded(void *ref, void *frame, OSStatus st, VTEncodeInfoFlags info, CMSampleBufferRef s) {
    (void)ref; (void)frame; (void)info;
    need(st == noErr && s && samples < FRAMES, "the encoder's frame %d (%d)", samples, (int)st);
    CMBlockBufferRef b = CMSampleBufferGetDataBuffer(s); size_t n = CMBlockBufferGetDataLength(b);
    sample[samples] = malloc(n); need(CMBlockBufferCopyDataBytes(b, 0, n, sample[samples]) == 0, "sample bytes"); sample_size[samples++] = (int)n;
    if (avcc_size) return;
    CFDictionaryRef atoms = CMFormatDescriptionGetExtension(CMSampleBufferGetFormatDescription(s), kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    CFDataRef d = atoms ? CFDictionaryGetValue(atoms, CFSTR("avcC")) : NULL;
    need(d && CFDataGetLength(d) <= (CFIndex)sizeof avcc, "the avcC record"); avcc_size = (int)CFDataGetLength(d); memcpy(avcc, CFDataGetBytePtr(d), (size_t)avcc_size);
}
static void encode(void) {
    VTCompressionSessionRef s; need(!VTCompressionSessionCreate(NULL, W, H, kCMVideoCodecType_H264, NULL, NULL, NULL, encoded, NULL, &s), "the H.264 encoder");
    VTSessionSetProperty(s, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    /* the matrix written into the stream, so encoder and decoder use the same one */
    VTSessionSetProperty(s, kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2);
    VTSessionSetProperty(s, kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2);
    VTSessionSetProperty(s, kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2);
    for (int i = 0; i < FRAMES; i++) {
        CVPixelBufferRef p; need(!CVPixelBufferCreate(NULL, W, H, kCVPixelFormatType_32BGRA, NULL, &p), "a picture");
        CVPixelBufferLockBaseAddress(p, 0); uint8_t *o = CVPixelBufferGetBaseAddress(p); size_t rs = CVPixelBufferGetBytesPerRow(p);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { uint8_t *q = o + (size_t)y * rs + x * 4; q[0] = 128; q[1] = (uint8_t)(255 - level(i)); q[2] = (uint8_t)level(i); q[3] = 255; }
        CVPixelBufferUnlockBaseAddress(p, 0);
        need(!VTCompressionSessionEncodeFrame(s, p, CMTimeMake(i, 30), kCMTimeInvalid, NULL, NULL, NULL), "encode %d", i); CVPixelBufferRelease(p);
    }
    VTCompressionSessionCompleteFrames(s, kCMTimeInvalid); VTCompressionSessionInvalidate(s); CFRelease(s);
    need(samples == FRAMES, "%d frames encoded", samples);
}
typedef void (*ctor_t)(void *, int, int, int, int); typedef void (*obj_t)(void *);
typedef int (*md_t)(void *, void *); typedef int (*int_t)(void *); typedef int (*pp_t)(void *, int *, int *);
typedef int (*ib_t)(void *, int, void *); typedef int (*send_t)(void *, int, int, int, int64_t, unsigned);
typedef int (*acq_t)(void *, int *, int64_t *, unsigned *, int *); typedef int (*i_t)(void *, int);
#define E(t, w) ((t)movie_host_entry(w))
static int64_t pts(int i) { return 1000 + i * 33333LL; }

/* The game's loop: feed inputs while there are buffers, take one output a game frame. */
static void play(void *dec) {
    int sent = 0, out = 0, ended = 0;
    for (int tick = 0; tick < 400 && !ended; tick++) {
        for (;;) {
            int idx = -1, rem = 0; if (sent > FRAMES || E(pp_t, MOVIE_ACQUIRE_INPUT)(dec, &idx, &rem)) break;
            Buf ib = {0}; need(!E(ib_t, MOVIE_GET_INPUT)(dec, idx, &ib), "input buffer");
            if (sent < FRAMES) { memcpy(ib.data, sample[sent], (size_t)sample_size[sent]); need(!E(send_t, MOVIE_SEND_INPUT)(dec, idx, 0, sample_size[sent], pts(sent), 0), "send %d", sent); }
            else need(!E(send_t, MOVIE_SEND_INPUT)(dec, idx, 0, 0, 4500000000LL, 4), "send the end of stream");
            sent++;
        }
        clock_ns += 16667000ULL; movie_host_tick();
        int idx = -1, rem = 0; int64_t t = 0; unsigned fl = 0;
        if (E(acq_t, MOVIE_ACQUIRE_OUTPUT)(dec, &idx, &t, &fl, &rem)) continue;
        if (fl & 4) { ended = 1; need(out == FRAMES && t == pts(FRAMES - 1), "the end of stream after %d of %d frames, at %lld us", out, FRAMES, (long long)t); }
        else {
            need(out < FRAMES && t == pts(out), "frame %d has the time %lld", out, (long long)t);
            Buf ob = {0, 0, &texture_object, 0}; memset(texture, 0, sizeof texture);
            need(!E(ib_t, MOVIE_GET_OUTPUT)(dec, idx, &ob), "the texture of frame %d", out);
            const uint8_t *q = texture + (H / 2 * W + W / 2) * 4; int l = level(out);
            need(abs(q[0] - l) < 12 && abs(q[1] - (255 - l)) < 12 && abs(q[2] - 128) < 12 && q[3] == 255,
                 "frame %d is %d %d %d %d, made as %d %d 128 255", out, q[0], q[1], q[2], q[3], l, 255 - l);
            out++;
        }
        need(!E(i_t, MOVIE_RELEASE_OUTPUT)(dec, idx), "release");
    }
    need(ended, "the end of stream came out (%d of %d frames did)", out, FRAMES);
}
int main(void) {
    static const MovieGuest api = {.vptr = fake_vtable, .signal_event = signal_event, .buf_set_range = buf_set_range, .buf_set_data = buf_set_data,
        .buf_base = buf_base, .buf_capacity = buf_capacity, .md_find_int32 = md_find_int32, .md_find_string = md_find_string,
        .md_set_int32 = md_set_int32, .md_set_rect = md_set_rect, .md_set_string = md_set_string, .orig = {[MOVIE_CTOR] = (void *)left_to_the_library}};
    movie_host_set_guest(&api); movie_host_set_clock(fake_clock); clock_ns = 1000000000ULL;
    encode();
    void *dec[2] = {0}; E(ctor_t, MOVIE_CTOR)(dec, 1, 3, 2, 16); need(dec[1] != NULL, "the decoder is on the host");
    void *events[4] = {&events[0], &events[1], &events[2], &events[3]}; E(md_t, MOVIE_REGISTER_EVENTS)(dec, events);
    Md fmt = {"video/avc", W, H, {0, avcc_size, avcc, sizeof avcc}};
    need(!E(md_t, MOVIE_CONFIGURE)(dec, &fmt), "Configure"); need(!E(int_t, MOVIE_START)(dec), "Start");
    play(dec); need(!E(int_t, MOVIE_FLUSH)(dec), "Flush"); play(dec);
    need(!E(int_t, MOVIE_STOP)(dec), "Stop"); E(obj_t, MOVIE_D2)(dec); need(dec[1] == NULL, "destroyed");
    printf("{\"test\":\"movie_avc\",\"status\":\"pass\",\"checks\":%d}\n", checks);
    return 0;
}
