#if defined(GAME_JAMBOREE) || defined(GAME_MVDK)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   H.264 (Super Mario Odyssey: the 44 .mp4 play guide movies in MovieData, High profile with B-frames, 480x544 at 30 fps)
   goes through the same entries as decoder type 1: VideoToolbox decodes each input (Annex B or length-prefixed NAL units;
   SPS and PPS are taken wherever they appear and build the session), writes NV12 directly, and a reorder buffer of
   AVC_REORDER frames hands them over in presentation order, as MediaCodec does; end of stream flushes it.
   AAC (Mario vs. Donkey Kong: the cutscene .mp4 files carry an AAC track next to the H.264 video) is decoder type 4 to
   16-bit PCM: AudioToolbox's AudioConverter decodes each raw access unit, set up from the AudioSpecificConfig in csd-0.
   Its title-screen movies use H.264 in mode 2 with output format 3, as Luigi's Mansion 3's VP9 (games/ori): the library would
   render into an Android surface, so GetOutputBuffer is handed the game's NVNtexture and the host writes the frame into it
   as packed 8-bit RGBA (VideoToolbox converts to BGRA, swapped to RGBA here). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
int dm_nvn_texture_write_rgba(const void *obj, int w, int h, const void *rgba);   /* hle_nvn.c */
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#if __has_include(<vorbis/codec.h>)
#include <vorbis/codec.h>
#define HAVE_VORBIS 1
#else
#define HAVE_VORBIS 0
#endif
#include <VideoToolbox/VideoToolbox.h>
#include <AudioToolbox/AudioToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16, IN_MAX = 16, OUT_MAX = 8 };
/* Vorbis (Super Smash Bros. Ultimate's movie sound): the buffers the library's audio decoder has, recorded 23.10. with
   TOTK_MOVIE_TRACE: 14 inputs of 32 KiB, 4 outputs; the game copies each output into its own 8 KiB buffer. */
enum { AUD_IN_BUFS = 14, AUD_IN_CAP = 32 << 10, AUD_OUT_BUFS = 4, AUD_OUT_CAP = 8 << 10 };
enum { TYPE_AVC = 1, TYPE_AAC = 4, TYPE_VORBIS = 5, MODE_BUFFER = 1, MODE_TEXTURE = 2, FORMAT_PCM16 = 1, FORMAT_RGBA = 3, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_REORDER = 4, AVC_HOLD = 16, AVC_PARAM = 256 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
#if defined(GAME_JAMBOREE)
    int host_texture;
#endif
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int n_in, n_out, in_cap, out_cap;        /* this decoder's buffers (video: IN_BUFS x IN_CAP, OUT_BUFS frames; Vorbis: AUD_*) */
    uint8_t *in[IN_MAX]; int in_free[IN_MAX], nin_free;
    Pending pending[IN_MAX]; int npending;
    uint8_t *out[OUT_MAX]; int out_bytes[OUT_MAX], out_held[OUT_MAX];
    Ready ready[OUT_MAX]; int nready;
    Ready decoded[OUT_MAX]; int ndecoded;   /* paced: decoded, not due yet */
    int vorbis, channels, rate, bitrate;     /* Vorbis (decoder type 5): 16-bit PCM out, not paced */
    int aac;                                 /* AAC (decoder type 4) through AudioToolbox: 16-bit PCM out, not paced */
    AudioConverterRef aac_conv; const uint8_t *aac_in; UInt32 aac_in_size; AudioStreamPacketDescription aac_desc; int aac_frames;
    int64_t anchor; uint64_t pcm_frames, packets;   /* time of the first output frame, frames handed out since */
#if HAVE_VORBIS
    vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; int vorbis_hdr, vorbis_live;
#endif
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
    int avc;                                 /* H.264 through VideoToolbox (decoder type 1) instead of VP8 / VP9 */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vt_fmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; int nsps, npps;
    struct { uint8_t *nv12; int64_t time; } held[AVC_HOLD]; int nheld;   /* decoded, waiting for presentation order */
    uint8_t *scratch; size_t scratch_cap;    /* one access unit as 4-byte length-prefixed NAL units */
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
/* Breath of the Wild: off by default. The frame pacing holds that game at 30 fps while a movie plays (game_patches_botw.c
   runtime_game_fps_limit), so it takes every frame at the movie's rate as on the console; dropping late frames left the
   first tower's cutscene on a black screen after its last frame, the decoder never stopped (2026-10-20). */
/* Animal Crossing: New Horizons runs at 30 fps (like BOTW): off by default.
   Dropping late frames leaves cutscenes stuck on a black screen after the last frame. */
#define MOVIE_PACE_DEFAULT 0
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = e ? strcmp(e, "0") != 0 : MOVIE_PACE_DEFAULT; } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->format == FORMAT_RGBA ? m->w * m->h * 4 : m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < m->n_out; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on() && !m->vorbis && !m->aac) {   /* sound is consumed as the game's mixer needs it */ m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 through VideoToolbox ---- */
typedef struct { const uint8_t *p; int n; } Nal;
/* The NAL units of one input: Annex B (start codes) or 4-byte length prefixes; -1 when the lengths do not add up. */
static int split_nals(const uint8_t *d, int n, Nal *out, int max) {
    int k = 0;
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1))) {
        int start = -1;
        for (int i = 0; i + 3 <= n;) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                if (start >= 0 && k < max) { int end = i; while (end > start && !d[end - 1]) end--; out[k++] = (Nal){d + start, end - start}; }
                i += 3; start = i; continue;
            }
            i++;
        }
        if (start >= 0 && start < n && k < max) out[k++] = (Nal){d + start, n - start};
        return k;
    }
    for (int i = 0; i + 4 <= n && k < max;) {
        uint32_t len = (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3]; i += 4;
        if (!len || len > (uint32_t)(n - i)) return -1;
        out[k++] = (Nal){d + i, (int)len}; i += (int)len;
    }
    return k;
}
static void avc_close(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vt_fmt) { CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    for (int i = 0; i < m->nheld; i++) free(m->held[i].nv12);
    m->nheld = 0;
}
/* VideoToolbox output (synchronous: inside VTDecompressionSessionDecodeFrame, under the decoder's lock): copy the NV12
   planes into a held frame. */
static void avc_output(void *ref, void *frame, OSStatus st, VTDecodeInfoFlags info, CVImageBufferRef img, CMTime pts, CMTime dur) {
    Movie *m = ref; (void)frame; (void)info; (void)dur;
    if (st != noErr || !img) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 decode error %d", (int)st); return; }
    if (m->nheld == AVC_HOLD) runtime_fail("movie decoder: H.264 reorder buffer full");
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    if (m->format == FORMAT_RGBA) {   /* texture mode: BGRA from VideoToolbox, swapped to packed RGBA */
        if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferIsPlanar(img)) runtime_fail("movie decoder: unexpected H.264 BGRA frame layout");
        uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
        const uint8_t *src = CVPixelBufferGetBaseAddress(img); size_t rs = CVPixelBufferGetBytesPerRow(img);
        for (int r = 0; r < m->h; r++) {
            const uint8x16x4_t *in = (const void *)(src + r * rs); uint8_t *o = f + (size_t)r * m->w * 4; int x = 0;
            for (; x + 16 <= m->w; x += 16) { uint8x16x4_t v = vld4q_u8((const uint8_t *)in + x * 4); uint8x16_t b = v.val[0]; v.val[0] = v.val[2]; v.val[2] = b; vst4q_u8(o + x * 4, v); }
            for (; x < m->w; x++) { const uint8_t *q = src + r * rs + x * 4; o[4 * x] = q[2]; o[4 * x + 1] = q[1]; o[4 * x + 2] = q[0]; o[4 * x + 3] = q[3]; }
        }
        CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
        m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
        return;
    }
    if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferGetPlaneCount(img) != 2) {
        LOG("【红】H.264 frame %zux%zu with %zu planes for the configured %dx%d NV12", CVPixelBufferGetWidth(img), CVPixelBufferGetHeight(img), CVPixelBufferGetPlaneCount(img), m->w, m->h);
        runtime_fail("movie decoder: unexpected H.264 frame layout");
    }
    uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(img, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(img, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(img, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(img, 1);
    for (int r = 0; r < m->h; r++) memcpy(f + (size_t)r * m->w, y + r * ys, (size_t)m->w);
    for (int r = 0; r < m->h / 2; r++) memcpy(f + (size_t)m->w * m->h + (size_t)r * m->w, uv + r * uvs, (size_t)m->w);
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
}
static int avc_session(Movie *m) {
    if (m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    const uint8_t *sets[2] = {m->sps, m->pps}; size_t sizes[2] = {(size_t)m->nsps, (size_t)m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vt_fmt);
    if (st) { LOG("【红】H.264 parameter sets rejected: %d", (int)st); runtime_fail("movie decoder: H.264 parameter sets"); }
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int pf = m->format == FORMAT_RGBA ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionarySetValue(attrs, kCVPixelBufferPixelFormatTypeKey, n); CFRelease(n);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(NULL, m->vt_fmt, NULL, attrs, &cb, &m->vt); CFRelease(attrs);
    if (st) { LOG("【红】VideoToolbox H.264 session: %d", (int)st); runtime_fail("movie decoder: VideoToolbox H.264 session"); }
    LOG("VideoToolbox H.264 session for %dx%d", m->w, m->h);
    return 1;
}
/* An SPS (7) or PPS (8) NAL unit replaces the kept one; returns 1 when it changed. */
static int avc_param(Movie *m, const uint8_t *p, int n) {
    int type = p[0] & 31; uint8_t *dst = type == 7 ? m->sps : m->pps; int *len = type == 7 ? &m->nsps : &m->npps;
    if (n > AVC_PARAM) runtime_fail("movie decoder: H.264 parameter set too large");
    if (*len == n && !memcmp(dst, p, (size_t)n)) return 0;
    memcpy(dst, p, (size_t)n); *len = n; return 1;
}
/* The format's codec-specific data: csd-0 / csd-1 as MediaCodec has them (Annex B parameter sets), or the MP4 avcC record
   (version 1, then SPS and PPS each with a 16-bit length) the movie library keeps under "avcc". Super Mario Odyssey's
   movies carry their SPS and PPS only there (avcc, 61 bytes; the first input is an IDR slice without them). */
static void avc_codec_data(Movie *m, const void *format) {
    static bool (*find_buffer)(const void *, const char *, void **); static void *(*buffer_data)(const void *); static size_t (*buffer_size)(const void *);
    if (!find_buffer) {
        need_symbol((void **)&buffer_data, "_ZNK5movie6Buffer4DataEv"); need_symbol((void **)&buffer_size, "_ZNK5movie6Buffer4SizeEv");
        need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
    }
    static const char *const keys[] = {"csd-0", "csd-1", "csd-2", "avcc", "avcC"};   /* the movie library's own key names */
    for (int k = 0; k < 5; k++) {
        void *buf = NULL; if (!find_buffer(format, keys[k], &buf) || !buf) continue;
        const uint8_t *d = buffer_data(buf); int n = (int)buffer_size(buf); if (!d || n <= 0) continue;
        if (n > 7 && d[0] == 1) {   /* avcC */
            int at = 5, count = d[at++] & 31;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < count && at + 2 <= n; i++) { int len = d[at] << 8 | d[at + 1]; at += 2; if (len <= 0 || at + len > n) break; avc_param(m, d + at, len); at += len; }
                if (!pass && at < n) count = d[at++];
            }
        } else {
            Nal nals[8]; int c = split_nals(d, n, nals, 8);
            for (int i = 0; i < c; i++) if ((nals[i].p[0] & 31) == 7 || (nals[i].p[0] & 31) == 8) avc_param(m, nals[i].p, nals[i].n);
        }
    }
    LOG("H.264 parameter sets from the format: SPS %d bytes, PPS %d bytes", m->nsps, m->npps);
}
/* One input: parameter sets update the session, the other NAL units (access unit delimiters dropped) are one sample. */
static void avc_decode(Movie *m, const uint8_t *d, int n, int64_t time) {
    Nal nals[128]; int k = split_nals(d, n, nals, 128);
    if (k < 0) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 input of %d bytes is neither Annex B nor length-prefixed", n); return; }
    size_t bytes = 0; int changed = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31;
        if (type == 7 || type == 8) changed |= avc_param(m, nals[i].p, nals[i].n);
        else if (type != 9) bytes += 4 + (size_t)nals[i].n;
    }
    if (changed && m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    if (!bytes) return;
    if (!avc_session(m)) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 slice before its SPS and PPS"); return; }
    if (m->scratch_cap < bytes) { free(m->scratch); m->scratch = malloc(bytes); m->scratch_cap = bytes; if (!m->scratch) runtime_fail("movie H.264 sample buffer"); }
    size_t at = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31; if (type == 7 || type == 8 || type == 9) continue;
        uint32_t len = (uint32_t)nals[i].n; uint8_t *o = m->scratch + at;
        o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
        memcpy(o + 4, nals[i].p, len); at += 4 + len;
    }
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    CMSampleTimingInfo timing = {.duration = kCMTimeInvalid, .presentationTimeStamp = CMTimeMake(time, 1000000), .decodeTimeStamp = kCMTimeInvalid};
    if (CMBlockBufferCreateWithMemoryBlock(NULL, m->scratch, bytes, kCFAllocatorNull, NULL, 0, bytes, 0, &block) ||
        CMSampleBufferCreateReady(NULL, block, m->vt_fmt, 1, 1, &timing, 1, &bytes, &sample)) runtime_fail("movie decoder: H.264 sample buffer");
    VTDecodeInfoFlags info = 0;
    OSStatus st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, &info);
    CFRelease(sample); CFRelease(block);
    if (st) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】VideoToolbox DecodeFrame: %d at %lld us", (int)st, (long long)time); }
}
/* Hand held frames over in presentation order: all of them at end of stream, else those beyond the reorder depth. */
static void avc_emit(Movie *m, Signals *s, int all) {
    while (m->nheld > (all ? 0 : AVC_REORDER)) {
        int best = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[best].time) best = i;
        int slot = free_out(m); if (slot < 0) return;
        memcpy(m->out[slot], m->held[best].nv12, (size_t)frame_bytes(m)); free(m->held[best].nv12);
        int64_t time = m->held[best].time; m->held[best] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        push_ready(m, s, slot, 0, time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = eos ? m->nheld + (p->size > 0) + 1 : p->size > 0;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); avc_decode(m, m->in[p->index] + p->offset, p->size, p->time); m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    avc_emit(m, s, 0);
    if (eos) {
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_emit(m, s, 1);
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

static int md_buffer(void *md, const char *key, const uint8_t **data, size_t *size) {
    static int (*find_buffer)(void *, const char *, void **); static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_buffer) { need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                        need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    void *b = NULL; if (!find_buffer(md, key, &b) || !b) return 0;
    const uint8_t *base = G.buf_base(b); if (!base) return 0;
    *data = base + buf_offset(b); *size = buf_size(b); return *size > 0;
}

/* ---- AAC (decoder type 4) with AudioToolbox ----
   csd-0 is the AudioSpecificConfig (object type, sampling-frequency index, channel configuration); every input is one raw
   AAC access unit with its time. Each unit's samples come out as interleaved 16-bit PCM in one output, timed from the first
   output frame on, as the Vorbis decoder above; the output format is audio/raw with the channel count and rate. */
static void aac_close(Movie *m) { if (m->aac_conv) { AudioConverterDispose(m->aac_conv); m->aac_conv = NULL; } }
static OSStatus aac_feed(AudioConverterRef conv, UInt32 *packets, AudioBufferList *data, AudioStreamPacketDescription **desc, void *ref) {
    (void)conv; Movie *m = ref;
    if (!m->aac_in_size) { *packets = 0; return 1; }   /* this unit is used up: the converter returns what it has */
    data->mNumberBuffers = 1; data->mBuffers[0].mData = (void *)m->aac_in; data->mBuffers[0].mDataByteSize = m->aac_in_size;
    data->mBuffers[0].mNumberChannels = (UInt32)m->channels;
    m->aac_desc = (AudioStreamPacketDescription){0, 0, m->aac_in_size};
    if (desc) *desc = &m->aac_desc;
    *packets = 1; m->aac_in_size = 0;
    return noErr;
}
static int aac_configure(Movie *m, void *md) {
    const uint8_t *asc = NULL; size_t nasc = 0;
    int have_asc = md_buffer(md, "csd-0", &asc, &nasc) && nasc >= 2;
    AudioStreamBasicDescription in = {.mSampleRate = m->rate, .mFormatID = kAudioFormatMPEG4AAC, .mChannelsPerFrame = (UInt32)m->channels,
                                      .mFramesPerPacket = 1024};
    if (have_asc) {
        unsigned object = asc[0] >> 3;
        if (object == 5 || object == 29) in.mFormatID = kAudioFormatMPEG4AAC_HE;   /* SBR (HE-AAC v1 / v2) */
    }
    /* One unit's frames: 1024 for AAC-LC, 2048 with SBR. The output buffers are exactly this long: the game copies a whole
       output buffer (GetOutputBufferSize) into the AudioOut, so a longer one played every unit followed by silence. */
    m->aac_frames = in.mFormatID == kAudioFormatMPEG4AAC_HE ? 2048 : 1024;
    AudioStreamBasicDescription out = {.mSampleRate = m->rate, .mFormatID = kAudioFormatLinearPCM,
                                       .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
                                       .mBytesPerPacket = (UInt32)(2 * m->channels), .mFramesPerPacket = 1, .mBytesPerFrame = (UInt32)(2 * m->channels),
                                       .mChannelsPerFrame = (UInt32)m->channels, .mBitsPerChannel = 16};
    OSStatus st = AudioConverterNew(&in, &out, &m->aac_conv);
    if (st) { LOG("【红】AAC decoder for %d ch %d Hz not available (AudioConverterNew %d)", m->channels, m->rate, (int)st); m->aac_conv = NULL; return 0; }
    if (have_asc) {   /* a bare AudioSpecificConfig is accepted as the decompression cookie; without it LC still decodes */
        st = AudioConverterSetProperty(m->aac_conv, kAudioConverterDecompressionMagicCookie, (UInt32)nasc, asc);
        if (st) LOG("AAC: AudioSpecificConfig (%zu bytes) not taken as a cookie (%d); decoding from the track's rate and channels", nasc, (int)st);
    }
    m->packets = 0;
    return 1;
}
static int aac_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = (p->size > 0) + eos;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: AAC output slots counted wrong");
        m->aac_in = m->in[p->index] + p->offset; m->aac_in_size = (UInt32)p->size;
        UInt32 frames = (UInt32)(m->out_cap / (2 * m->channels));
        AudioBufferList list = {.mNumberBuffers = 1, .mBuffers = {{(UInt32)m->channels, (UInt32)m->out_cap, m->out[slot]}}};
        OSStatus st = AudioConverterFillComplexBuffer(m->aac_conv, aac_feed, m, &frames, &list, NULL);
        m->aac_in_size = 0; m->packets++;
        if (st && st != 1) { m->errors++; if (m->errors <= 4) LOG("【红】AAC unit of %d bytes at %lld us rejected (%d)", p->size, (long long)p->time, (int)st); }
        if (frames > 0) {
            if (m->anchor < 0) m->anchor = p->time;
            if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
            push_ready(m, s, slot, 0, m->anchor + (int64_t)(m->pcm_frames * 1000000ULL / (uint64_t)m->rate), (int)(frames * 2 * (UInt32)m->channels));
            m->pcm_frames += frames;
        }
        m->frames++; m->decode_ns += now_ns() - t0;
        if (m->frames % 3000 == 0) LOG("AAC: %llu units, %llu frames (%.1f s), %.3f ms per unit", (unsigned long long)m->frames, (unsigned long long)m->pcm_frames, m->pcm_frames / (double)m->rate, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (eos) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("AAC end of stream after %llu units, %.1f s of sound, %llu errors", (unsigned long long)m->frames, m->pcm_frames / (double)m->rate, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* ---- Vorbis (decoder type 5) with libvorbis ----
   Super Smash Bros. Ultimate's movies carry a Vorbis track. The library decodes it with Android's MediaCodec, which ran
   for ~19 s and then never answered the game's Flush (23.10.: the main thread waited in MediaCodec::flush; other runs
   ran its allocator dry in MatroskaSource::readBlock). Its behaviour, recorded with TOTK_MOVIE_TRACE, is rebuilt here:
   Configure gets the identification header as csd-0 and the setup header as csd-1 (the comment header is not passed);
   every input is one Vorbis packet with its time; every packet's samples come out as interleaved 16-bit PCM in one output
   (2 channels x 1024 frames = 4096 bytes for the long blocks), timed from the first output frame on (the first packet
   only primes the overlap and gives none); the output format is audio/raw with the channel count and rate. */
#if HAVE_VORBIS
static void vorbis_close(Movie *m) {
    if (m->vorbis_live) { vorbis_block_clear(&m->vb); vorbis_dsp_clear(&m->vd); m->vorbis_live = 0; }
    if (m->vorbis_hdr) { vorbis_comment_clear(&m->vc); vorbis_info_clear(&m->vi); m->vorbis_hdr = 0; }
}
static int vorbis_configure(Movie *m, void *md) {
    const uint8_t *id, *setup; size_t nid, nsetup;
    if (!md_buffer(md, "csd-0", &id, &nid) || !md_buffer(md, "csd-1", &setup, &nsetup)) { LOG("【红】Vorbis configure without csd-0 / csd-1"); return 0; }
    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};   /* empty vendor, no comments, framing bit */
    vorbis_info_init(&m->vi); vorbis_comment_init(&m->vc); m->vorbis_hdr = 1;
    ogg_packet op = {.packet = (unsigned char *)id, .bytes = (long)nid, .b_o_s = 1, .packetno = 0};
    int r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op);
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)comment, .bytes = sizeof comment, .packetno = 1}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)setup, .bytes = (long)nsetup, .packetno = 2}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (r) { LOG("【红】Vorbis headers rejected (%d): identification %zu bytes, setup %zu bytes", r, nid, nsetup); return 0; }
    if (m->vi.channels != m->channels || m->vi.rate != m->rate || m->vi.channels < 1 || m->vi.channels > 8) {
        LOG("【红】Vorbis stream %d ch %ld Hz, the track says %d ch %d Hz", m->vi.channels, m->vi.rate, m->channels, m->rate); return 0;
    }
    if (vorbis_synthesis_init(&m->vd, &m->vi) || vorbis_block_init(&m->vd, &m->vb)) { LOG("【红】Vorbis decoder initialisation failed"); return 0; }
    m->vorbis_live = 1; m->packets = 0;
    return 1;
}
static int vorbis_decode_one(Movie *m, Signals *s, const Pending *p) {
    int per = m->out_cap / (2 * m->channels), most = (int)(vorbis_info_blocksize(&m->vi, 1) / 2);
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = (p->size > 0 ? (most + per - 1) / per : 0) + eos;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        ogg_packet op = {.packet = m->in[p->index] + p->offset, .bytes = p->size, .packetno = 3 + (int64_t)m->packets++, .granulepos = -1};
        int r = vorbis_synthesis(&m->vb, &op);
        if (!r) r = vorbis_synthesis_blockin(&m->vd, &m->vb);
        if (r) { m->errors++; if (m->errors <= 4) LOG("【红】Vorbis packet of %d bytes at %lld us rejected (%d)", p->size, (long long)p->time, r); }
        float **pcm; int n;
        while ((n = vorbis_synthesis_pcmout(&m->vd, &pcm)) > 0) {
            if (m->anchor < 0) m->anchor = p->time;
            for (int done = 0; done < n;) {
                int k = n - done < per ? n - done : per, slot = free_out(m);
                if (slot < 0) runtime_fail("movie decoder: Vorbis output slots counted wrong");
                int16_t *o = (int16_t *)m->out[slot];
                for (int f = 0; f < k; f++) for (int c = 0; c < m->channels; c++) {
                    float v = pcm[c][done + f] * 32768.0f;
                    o[f * m->channels + c] = (int16_t)(v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int)lrintf(v));
                }
                if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
                push_ready(m, s, slot, 0, m->anchor + (int64_t)(m->pcm_frames * 1000000ULL / (uint64_t)m->rate), k * m->channels * 2);
                m->pcm_frames += (uint64_t)k; done += k;
            }
            vorbis_synthesis_read(&m->vd, n);
        }
        m->frames++; m->decode_ns += now_ns() - t0;
        if (m->frames % 3000 == 0) LOG("Vorbis: %llu packets, %llu frames (%.1f s), %.3f ms per packet", (unsigned long long)m->frames, (unsigned long long)m->pcm_frames, m->pcm_frames / (double)m->rate, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (eos) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("Vorbis end of stream after %llu packets, %.1f s of sound, %llu errors", (unsigned long long)m->frames, m->pcm_frames / (double)m->rate, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
#else
static void vorbis_close(Movie *m) { (void)m; }
#endif

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    if (m->avc) return avc_decode_one(m, s, p);
    if (m->aac) return aac_decode_one(m, s, p);
#if HAVE_VORBIS
    if (m->vorbis) return vorbis_decode_one(m, s, p);
#endif
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_close(m); m->nsps = m->npps = 0; free(m->scratch); m->scratch = NULL; m->scratch_cap = 0;
    vorbis_close(m); aac_close(m);
    for (int i = 0; i < IN_MAX; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_MAX; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < m->n_in; i++) m->in_free[m->nin_free++] = i;
    m->anchor = -1; m->pcm_frames = 0;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- TOTK_MOVIE_TRACE=1 (diagnostics): the calls the game makes on decoders left to the library, with arguments, results,
   the keys of every MediaData passed in or out and the size and first bytes of every buffer, to rebuild a decoder type on
   the host from what the library really does (Super Smash Bros. Ultimate's Vorbis track, decoder type 5). ---- */
static void *g_traced[MAX_MOVIES]; static int g_traced_type[MAX_MOVIES];
static int trace_on(void) { static int v = -1; if (v < 0) v = getenv("TOTK_MOVIE_TRACE") != NULL; return v; }
static int traced(const void *obj) { if (!trace_on()) return 0; for (int i = 0; i < MAX_MOVIES; i++) if (g_traced[i] == obj) return g_traced_type[i]; return 0; }
static void trace_md(const char *what, void *md) {
    if (!md) { LOG("[trace] %s: (null)", what); return; }
    static int (*find_int64)(void *, const char *, int64_t *), (*find_buffer)(void *, const char *, void **);
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_int64) { need_symbol((void **)&find_int64, "_ZNK5movie9MediaData9FindInt64EPKcPl"); need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                       need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    static const char *const keys[] = {"mime", "channel-count", "sample-rate", "durationUs", "max-input-size", "pcm-encoding", "bitrate", "bit-rate",
        "csd-0", "csd-1", "csd-2", "channel-mask", "encoder-delay", "encoder-padding", "is-adts", "aac-profile", "frame-size", "max-output-size",
        "output-buffer-size", "buffer-size", "num-buffers", "time-us", "timeUs", "is-sync-frame", "track-id", "language"};
    char line[2048]; size_t o = 0;
    for (size_t k = 0; k < sizeof keys / sizeof *keys && o < sizeof line - 128; k++) {
        const char *s = NULL; int i32 = 0; int64_t i64 = 0; void *b = NULL;
        if (G.md_find_string(md, keys[k], &s) && s) o += (size_t)snprintf(line + o, sizeof line - o, " %s=\"%s\"", keys[k], s);
        else if (G.md_find_int32(md, keys[k], &i32)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%d", keys[k], i32);
        else if (find_int64(md, keys[k], &i64)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%lld", keys[k], (long long)i64);
        else if (find_buffer(md, keys[k], &b) && b) {
            const uint8_t *p = G.buf_base(b); size_t n = buf_size(b), off = buf_offset(b);
            o += (size_t)snprintf(line + o, sizeof line - o, " %s=buf[%zu@%zu:", keys[k], n, off);
            for (size_t j = 0; p && j < n && j < 12 && o < sizeof line - 8; j++) o += (size_t)snprintf(line + o, sizeof line - o, "%02x", p[off + j]);
            o += (size_t)snprintf(line + o, sizeof line - o, "]");
        }
    }
    line[o] = 0; LOG("[trace] %s:%s", what, line);
}
static void trace_buf(const char *what, void *buf) {
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!buf_size) { need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    if (!buf) { LOG("[trace] %s: buffer (null)", what); return; }
    const uint8_t *p = G.buf_base(buf); size_t n = buf_size(buf), off = buf_offset(buf), cap = G.buf_capacity(buf);
    char hex[80]; size_t o = 0; for (size_t j = 0; p && j < n && j < 16; j++) o += (size_t)snprintf(hex + o, sizeof hex - o, "%02x", p[off + j]); hex[o] = 0;
    LOG("[trace] %s: size %zu offset %zu capacity %zu base %p head %s", what, n, off, cap, (const void *)p, hex);
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    static int vorbis_off = -1; if (vorbis_off < 0) { const char *e = getenv("TOTK_MOVIE_VORBIS"); vorbis_off = e && !strcmp(e, "0"); }   /* 0: the library's Vorbis (A/B) */
    int host_vorbis = HAVE_VORBIS && !vorbis_off && type == TYPE_VORBIS && format == FORMAT_PCM16;
    int host_aac = type == TYPE_AAC && format == FORMAT_PCM16;
    int host_texture = type == TYPE_AVC && mode == MODE_TEXTURE && format == FORMAT_RGBA;
    if ((!movie_is_vpx(type) && type != TYPE_AVC && !host_vorbis && !host_aac) || (mode != MODE_BUFFER && !host_texture)) {
        LOG("decoder type %d mode %d format %d: left to the library (VP8, VP9, H.264, and AAC / Vorbis to 16-bit PCM in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority);
        if (trace_on()) { pthread_mutex_lock(&g_lock); for (int i = 0; i < MAX_MOVIES; i++) if (!g_traced[i] || g_traced[i] == obj) { g_traced[i] = obj; g_traced_type[i] = type; break; } pthread_mutex_unlock(&g_lock);
                          LOG("[trace] %p ctor type %d format %d mode %d priority %d", obj, type, format, mode, priority); }
        return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->avc = type == TYPE_AVC; m->vorbis = type == TYPE_VORBIS; m->aac = type == TYPE_AAC; m->anchor = -1; pthread_mutex_init(&m->mu, NULL);
#if defined(GAME_JAMBOREE)
    m->host_texture = host_texture;
#endif
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (m->avc) LOG("H.264 decoder %p on the host (VideoToolbox), mode %d, output format %d", obj, mode, format);
    else if (m->aac) LOG("AAC decoder %p on the host (AudioToolbox), 16-bit PCM", obj);
#if HAVE_VORBIS
    else if (m->vorbis) LOG("Vorbis decoder %p on the host (%s), 16-bit PCM", obj, vorbis_version_string());
#endif
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) trace_md("configure in", format); int r = ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format); if (traced(obj)) LOG("[trace] %p configure -> %#x", obj, r); return r; }
    if (!format) return ST_NULL;
    if (m->aac) {
        const char *mime = NULL; int ch = 0, rate = 0, br = 0;
        G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate); G.md_find_int32(format, "bit-rate", &br);
        if (!mime || (strcmp(mime, "audio/mp4a-latm") && strcmp(mime, "audio/aac")) || ch < 1 || ch > 8 || rate < 8000 || rate > 96000) {
            LOG("【红】configure: mime %s %d ch %d Hz not supported", mime ? mime : "(none)", ch, rate); return ST_UNSUPPORTED;
        }
        pthread_mutex_lock(&m->mu);
        release_codec(m); m->channels = ch; m->rate = rate; m->bitrate = br;
        if (!aac_configure(m, format)) { release_codec(m); pthread_mutex_unlock(&m->mu); return ST_UNSUPPORTED; }
        m->n_in = AUD_IN_BUFS; m->in_cap = AUD_IN_CAP; m->n_out = AUD_OUT_BUFS; m->out_cap = m->aac_frames * 2 * ch;
        for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
        for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
        reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
        pthread_mutex_unlock(&m->mu);
        LOG("configured AAC %d ch %d Hz, %d input buffers of %d KiB, %d outputs of %d bytes", ch, rate, m->n_in, m->in_cap >> 10, m->n_out, m->out_cap);
        return ST_OK;
    }
#if HAVE_VORBIS
    if (m->vorbis) {
        const char *mime = NULL; int ch = 0, rate = 0, br = 0;
        G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate); G.md_find_int32(format, "bit-rate", &br);
        if (!mime || strcmp(mime, "audio/vorbis") || ch < 1 || ch > 8 || rate < 8000 || rate > 192000) {
            LOG("【红】configure: mime %s %d ch %d Hz not supported", mime ? mime : "(none)", ch, rate); return ST_UNSUPPORTED;
        }
        pthread_mutex_lock(&m->mu);
        release_codec(m); m->channels = ch; m->rate = rate; m->bitrate = br;
        if (!vorbis_configure(m, format)) { release_codec(m); pthread_mutex_unlock(&m->mu); return ST_UNSUPPORTED; }
        m->n_in = AUD_IN_BUFS; m->in_cap = AUD_IN_CAP; m->n_out = AUD_OUT_BUFS; m->out_cap = AUD_OUT_CAP;
        for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
        for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
        reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
        pthread_mutex_unlock(&m->mu);
        LOG("configured Vorbis %d ch %d Hz (blocks %d / %d), %d input buffers of %d KiB, %d outputs of %d bytes", ch, rate,
            vorbis_info_blocksize(&m->vi, 0), vorbis_info_blocksize(&m->vi, 1), m->n_in, m->in_cap >> 10, m->n_out, m->out_cap);
        return ST_OK;
    }
#endif
    if (m->format != FORMAT_NV12 && !(m->avc && m->format == FORMAT_RGBA)) { LOG("【红】output format %d not implemented on the host (NV12 = 4; RGBA = 3 for H.264)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, m->avc ? "video/avc" : movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->avc) avc_codec_data(m, format);   /* the session is made at the first slice (avc_session) */
    else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    m->n_in = IN_BUFS; m->in_cap = IN_CAP; m->n_out = OUT_BUFS; m->out_cap = frame_bytes(m);
    for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->avc ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) LOG("[trace] %p register events %p", obj, events); return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events); }
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    if (m->vorbis || m->aac) {   /* what the library's Vorbis decoder reports (recorded): mime, channels, rate, the track's bit rate */
        G.md_set_string(md, "mime", "audio/raw"); G.md_set_int32(md, "channel-count", m->channels);
        G.md_set_int32(md, "sample-rate", m->rate); G.md_set_int32(md, "bit-rate", m->bitrate); return;
    }
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->format == FORMAT_RGBA ? m->w * 4 : m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", m->format == FORMAT_RGBA ? 0x7f00a000 : 21);   /* COLOR_Format32bitABGR8888 / COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md); if (traced(obj)) { LOG("[trace] %p output format -> %#x", obj, r); trace_md("output format", md); } return r; }
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p start ...", obj); int r = ((int_fn)G.orig[MOVIE_START])(obj); if (t) LOG("[trace] %p start -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p stop ...", obj); int r = ((int_fn)G.orig[MOVIE_STOP])(obj); if (t) LOG("[trace] %p stop -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p reset ...", obj); int r = ((int_fn)G.orig[MOVIE_RESET])(obj); if (t) LOG("[trace] %p reset -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p flush ...", obj); int r = ((int_fn)G.orig[MOVIE_FLUSH])(obj); if (t) LOG("[trace] %p flush -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->avc) { avc_close(m); reset_queues(m); }   /* the parameter sets stay for the next key frame */
    else if (m->configured && m->aac) { AudioConverterReset(m->aac_conv); reset_queues(m); }
#if HAVE_VORBIS
    else if (m->configured && m->vorbis) { LOG("Vorbis flush after %llu packets, %.1f s of sound", (unsigned long long)m->packets, m->pcm_frames / (double)m->rate); vorbis_synthesis_restart(&m->vd); reset_queues(m); }
#endif
    else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p acquire input #%u -> %#x index %d remaining %d", obj, n, r, index ? *index : -9, remaining ? *remaining : -9); return r; }
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
#if defined(GAME_JAMBOREE)
    /* The texture client continues to ask for input until Stop. Once EOS
       has been queued there can be no more input until a reset or flush.
       Recycling indices here turns the decoder thread into a busy loop. */
    if (m->host_texture && m->eos_in) {
        pthread_mutex_unlock(&m->mu);
        return ST_NO_INPUT;
    }
#endif
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf); static unsigned n; if (traced(obj) && ++n <= 8) { LOG("[trace] %p get input %d -> %#x", obj, index, r); trace_buf("input buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    if (index < 0 || index >= m->n_in || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, m->in_cap); G.buf_set_data(buf, m->in[index], (size_t)m->in_cap);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj);
    if (!m) { int r = ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0 || flags)) LOG("[trace] %p send input #%u index %d offset %d size %d time %lld flags %#x -> %#x", obj, n, index, offset, size, (long long)time, flags, r); return r; }
    if (index < 0 || index >= m->n_in || offset < 0 || size < 0 || (int64_t)offset + size > m->in_cap) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining); static unsigned n; if (traced(obj) && r == 0 && (++n <= 40 || n % 500 == 0 || (flags && *flags))) LOG("[trace] %p acquire output #%u -> index %d time %lld flags %#x remaining %d", obj, n, *index, (long long)*time, *flags, *remaining); return r; }
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
#if defined(GAME_JAMBOREE)
    Signals s = {0};
#endif
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else if (dst && m->format == FORMAT_RGBA && dm_nvn_texture_write_rgba(dst, m->w, m->h, m->out[index])) st = ST_OK;   /* texture mode */
        else { static int said; if (said++ < 4) LOG("【红】output buffer of %zu bytes for a %d-byte frame (not a texture this host can fill)", G.buf_capacity(buf), bytes); }
#if defined(GAME_JAMBOREE)
        /* The native-texture path copies and releases in one operation.
           Only discarded output gets an explicit ReleaseOutputBufferIndex.
           Otherwise all slots fill and the opening movie freezes. */
        if (st == ST_OK && m->host_texture) {
            m->out_held[index] = 0;
            drain_pending(m, &s);
        }
#endif
    }
#if defined(GAME_JAMBOREE)
    pthread_mutex_unlock(&m->mu); fire(&s); return st;
#else
    pthread_mutex_unlock(&m->mu); return st;
#endif
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count); if (traced(obj)) LOG("[trace] %p output size -> %#x size %d count %d", obj, r, size ? *size : -9, count ? *count : -9); return r; }
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? m->out_cap : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj);
    if (!m) { int r = ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p release output %d #%u -> %#x", obj, index, n, r); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md); static unsigned n; if (traced(obj) && ++n <= 6) { LOG("[trace] %p output buffer format %d -> %#x", obj, index, r); trace_md("output buffer format", md); } return r; }
    if (!md) return ST_NULL;
    if (index < 0 || index >= m->n_out || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output+format %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); if (n <= 4) trace_md("output buffer format", md); } return r; }
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_LM3) || defined(GAME_ORI)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
int dm_nvn_texture_write_rgba(const void *obj, int w, int h, const void *rgba);   /* hle_nvn.c */
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 8 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };   /* 8 MiB: LM3 sent samples that filled 2 MiB exactly */
enum { MODE_BUFFER = 1, MODE_LM3 = 2, FORMAT_RGBA = 3, FORMAT_NV12 = 4, FLAG_EOS = 4 };
/* Luigi's Mansion 3 builds its VP9 decoder in mode 2 with output format 3, which the library would render into an Android
   surface it does not have here (the decoder's Configure dereferenced a missing surface producer). It runs on the host
   like TOTK's buffer mode, format 3 handed over as packed 8-bit RGBA (to be confirmed against the picture). The first call
   of every decoder entry is logged so the methods the game really uses show in the log. */
#define TRACE_ONCE() do { static int said_; if (!said_++) LOG("[movie] first call: %s", __func__); } while (0)
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    int64_t last_frame_time;             /* presentation time of the last decoded frame (end of stream is due then) */
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->format == FORMAT_RGBA ? m->w * m->h * 4 : m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }
/* I420 (libvpx, BT.601 video range) -> packed RGBA. */
static uint8_t clamp8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void to_rgba(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) {
        const uint8_t *py = img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y];
        const uint8_t *pu = img->planes[VPX_PLANE_U] + (size_t)(y / 2) * img->stride[VPX_PLANE_U], *pv = img->planes[VPX_PLANE_V] + (size_t)(y / 2) * img->stride[VPX_PLANE_V];
        uint8_t *o = dst + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            int c = 298 * (py[x] - 16), d = pu[x / 2] - 128, e = pv[x / 2] - 128;
            o[4 * x] = clamp8((c + 409 * e + 128) >> 8); o[4 * x + 1] = clamp8((c - 100 * d - 208 * e + 128) >> 8);
            o[4 * x + 2] = clamp8((c + 516 * d + 128) >> 8); o[4 * x + 3] = 255;
        }
    }
}

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p0) {
    /* LM3: past the end of the file the game keeps sending inputs whose size is the whole buffer (the extractor read
       nothing); they carry no sample. Decoding them reported errors and the game stalled on GetLastError. */
    Pending q = *p0; const Pending *p = &q;
    if (q.size > 0 && q.offset + q.size >= IN_CAP) { static int said; if (!said++) LOG("input filling the whole %d-byte buffer at %lld us: no sample, skipped", IN_CAP, (long long)q.time); q.size = 0; }
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                if (m->format == FORMAT_RGBA) to_rgba(img, m->out[slot], m->w, m->h); else to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m)); m->last_frame_time = p->time;
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        /* LM3's end-of-stream input carries no sample and a garbage time (~4,500 s): paced by it, the end of stream was
           never handed over, the game kept reading past the end and its main thread waited for the movie forever. */
        push_ready(m, s, slot, FLAG_EOS, p->size > 0 ? p->time : m->last_frame_time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; if (!m->eos_in) note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0; m->last_frame_time = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || (mode != MODE_BUFFER && mode != MODE_LM3)) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), mode %d, output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), mode, format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    TRACE_ONCE();
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12 && m->format != FORMAT_RGBA) { LOG("【红】output format %d not implemented on the host (NV12 = 4, RGBA = 3)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    TRACE_ONCE();
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->format == FORMAT_RGBA ? m->w * 4 : m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", m->format == FORMAT_RGBA ? 0x7f00a000 : 21);   /* COLOR_Format32bitABGR8888 / COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    TRACE_ONCE();
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    TRACE_ONCE();
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    TRACE_ONCE();
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    TRACE_ONCE();
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    TRACE_ONCE();
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    TRACE_ONCE();
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    /* after end of stream no input is handed out until a flush or reset: LM3's read thread otherwise re-read the end of
       the file and re-sent end of stream in a busy loop that held a virtual core */
    if (m->started && !m->eos_in && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    TRACE_ONCE();
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    TRACE_ONCE();
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) m->in_free[m->nin_free++] = index;   /* after end of stream: keep the buffer for after a flush */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    TRACE_ONCE();
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
        if (r.flags & FLAG_EOS) LOG("game took the end of stream (%llu frames shown, %llu dropped)", (unsigned long long)m->frames, (unsigned long long)m->dropped);
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    TRACE_ONCE();
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else if (dst && m->format == FORMAT_RGBA && dm_nvn_texture_write_rgba(dst, m->w, m->h, m->out[index])) st = ST_OK;   /* LM3: native-texture output */
        else { static int said; if (said++ < 4) LOG("【红】output buffer of %zu bytes for a %d-byte frame (not a texture this host can fill)", G.buf_capacity(buf), bytes); }
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    TRACE_ONCE();
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    TRACE_ONCE();
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    TRACE_ONCE();
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    TRACE_ONCE();
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    TRACE_ONCE();
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#else
#if defined(GAME_P5R) || defined(GAME_W3)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   Odyssey (2026-10-22): its 44 movies (the .mp4 files in MovieData, 41 with an AAC track: the PlayGuide clips Cappy shows, the world postcards) are H.264
   (Baseline / Main / High, 480x272 to 640x360, 4-byte NAL lengths, most with B-frames). The game asks for decoder
   type 1 ("video/avc"), which aborted in NvMMLiteOpenBlock -> NvRmChannelOpen -> NvOsDrvOpen right after the skipped
   intro. Type 1 in buffer mode runs here on VideoToolbox: SPS / PPS come from the format's csd-0 / csd-1 or from the
   stream, samples may be Annex B or length-prefixed, and decoded pictures wait in `held` until they can leave in
   presentation order (AVC_REORDER pictures behind, all at end of stream). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { TYPE_AVC = 1, MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_HELD = 24, AVC_REORDER = 4, AVC_PARAM = 512 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; int decoded; } Pending;   /* decoded: AVC input already sent to VideoToolbox */
typedef struct { CVPixelBufferRef px; int64_t time; } Held;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int codec;                           /* TYPE_AVC, or a type of movie_vpx.h */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vfmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; size_t nsps, npps; int params_new;
    uint8_t *sample; size_t nsample, sample_cap;
    Held held[AVC_HELD]; int nheld;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
/* TOTK_MOVIE_LOG: calls of the output side, in movie_host_tick's line */
static _Atomic unsigned long long g_n_acq, g_n_get, g_n_fmt, g_n_rel, g_n_rel_bad;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        G.md_find_buffer = runtime_symbol("_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
        G.buf_data = runtime_symbol("_ZNK5movie6Buffer4DataEv"); G.buf_size = runtime_symbol("_ZNK5movie6Buffer4SizeEv");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock());
        /* TOTK_MOVIE_LOG=1: each decoder's queues every 2 s (a menu preview that does not move). */
        static int log_on = -1; static uint64_t ticks; if (log_on < 0) log_on = getenv("TOTK_MOVIE_LOG") != NULL;
        if (log_on && ++ticks % 120 == 0)
            LOG("decoder %p: started %d configured %d, inputs free %d pending %d, held %d decoded %d ready %d, frames %llu, errors %llu; acquired %llu got %llu formats %llu released %llu (refused %llu)",
                m->guest, m->started, m->configured, m->nin_free, m->npending, m->nheld, m->ndecoded, m->nready, (unsigned long long)m->frames, (unsigned long long)m->errors,
                g_n_acq, g_n_get, g_n_fmt, g_n_rel, g_n_rel_bad);
        if (log_on && ticks % 120 == 0 && m->ndecoded)
            LOG("  paced: next pts %lld us, first pts %lld us, %.3f s since the first frame", (long long)m->decoded[0].time, (long long)m->pts0, m->t0 ? (g_clock() - m->t0) / 1e9 : 0.0);
        pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 on VideoToolbox (Odyssey) ---- */
static void avc_drop_held(Movie *m) { for (int i = 0; i < m->nheld; i++) CVPixelBufferRelease(m->held[i].px); m->nheld = 0; }
static void avc_release(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    avc_drop_held(m); free(m->sample); m->sample = NULL; m->nsample = m->sample_cap = 0;
}
static void avc_param(uint8_t *dst, size_t *n, const uint8_t *nal, size_t len, int *changed) {
    if (len > AVC_PARAM || (len == *n && !memcmp(dst, nal, len))) return;
    memcpy(dst, nal, len); *n = len; *changed = 1;
}
/* One NAL unit: parameter sets are kept for the format description, delimiters dropped, the rest appended to the sample
   as a 4-byte big-endian length and the unit (the layout VideoToolbox's AVC format description expects). */
static void avc_nal(Movie *m, const uint8_t *nal, size_t len) {
    if (!len) return;
    int type = nal[0] & 0x1f;
    if (type == 7) { avc_param(m->sps, &m->nsps, nal, len, &m->params_new); return; }
    if (type == 8) { avc_param(m->pps, &m->npps, nal, len, &m->params_new); return; }
    if (type == 9) return;
    if (m->nsample + 4 + len > m->sample_cap) {
        size_t cap = (m->nsample + 4 + len) * 2; uint8_t *s = realloc(m->sample, cap);
        if (!s) runtime_fail("movie H.264 sample buffer"); m->sample = s; m->sample_cap = cap;
    }
    uint8_t *o = m->sample + m->nsample;
    o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
    memcpy(o + 4, nal, len); m->nsample += 4 + len;
}
/* Length-prefixed when 4-byte lengths chain exactly to the end, otherwise Annex B (start codes). */
static void avc_parse(Movie *m, const uint8_t *d, size_t n) {
    size_t off = 0;
    while (off + 4 <= n) {
        size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3];
        if (!len || len > n - off - 4 || d[off + 4] & 0x80) break;
        off += 4 + len;
    }
    if (off == n && n) {
        for (off = 0; off < n;) { size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3]; avc_nal(m, d + off + 4, len); off += 4 + len; }
        return;
    }
    size_t start = SIZE_MAX;
    for (size_t i = 0; i + 3 <= n; i++) {
        if (d[i] || d[i + 1] || d[i + 2] != 1) continue;
        if (start != SIZE_MAX) { size_t end = i; while (end > start && !d[end - 1]) end--; avc_nal(m, d + start, end - start); }
        start = i + 3; i += 2;
    }
    if (start != SIZE_MAX && start < n) avc_nal(m, d + start, n - start);
}
/* csd-0 / csd-1 as an Android extractor gives them (Annex B parameter sets), or an avcC record. */
static void avc_csd(Movie *m, const uint8_t *d, size_t n) {
    if (n > 7 && d[0] == 1) {
        size_t off = 6; int nsps = d[5] & 0x1f;
        for (int k = 0; k < 2; k++) {
            int count = k ? (off < n ? d[off++] : 0) : nsps;
            for (int i = 0; i < count && off + 2 <= n; i++) {
                size_t len = (size_t)d[off] << 8 | d[off + 1]; off += 2;
                if (len > n - off) return;
                avc_nal(m, d + off, len); off += len;
            }
        }
        return;
    }
    avc_parse(m, d, n);
}
static void avc_output(void *refcon, void *frame, OSStatus st, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime pts, CMTime dur) {
    (void)frame; (void)flags; (void)dur;
    Movie *m = refcon;
    if (st != noErr || !img) { if (++m->errors <= 4) LOG("【红】H.264 picture not decoded (VideoToolbox %d)", (int)st); return; }
    if (m->nheld == AVC_HELD) { if (++m->errors <= 4) LOG("【红】H.264 reorder queue full: picture dropped"); return; }
    m->held[m->nheld++] = (Held){CVPixelBufferRetain(img), pts.value};
}
static int avc_session(Movie *m) {
    if (!m->params_new && m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    const uint8_t *sets[2] = {m->sps, m->pps}; const size_t sizes[2] = {m->nsps, m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vfmt);
    if (st != noErr) { LOG("【红】H.264 parameter sets rejected by CoreMedia (%d)", (int)st); return 0; }
    int fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef pf = CFNumberCreate(NULL, kCFNumberIntType, &fmt);
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey}, *vals[] = {pf};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(kCFAllocatorDefault, m->vfmt, NULL, attrs, &cb, &m->vt);
    CFRelease(attrs); CFRelease(pf);
    if (st != noErr) { LOG("【红】VideoToolbox H.264 session not created (%d)", (int)st); m->vt = NULL; return 0; }
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(m->vfmt);
    LOG("VideoToolbox H.264 session %dx%d (configured %dx%d)", dim.width, dim.height, m->w, m->h);
    m->params_new = 0; return 1;
}
/* VideoToolbox NV12 picture -> packed NV12 at the configured size (rows / columns beyond the picture left black). */
static void px_to_nv12(CVPixelBufferRef px, uint8_t *dst, int w, int h) {
    CVPixelBufferLockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
    int pw = (int)CVPixelBufferGetWidthOfPlane(px, 0), ph = (int)CVPixelBufferGetHeightOfPlane(px, 0);
    int cw = pw < w ? pw : w, ch = ph < h ? ph : h;
    if (cw < w || ch < h) { memset(dst, 16, (size_t)w * h); memset(dst + (size_t)w * h, 128, (size_t)w * (h / 2)); }
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(px, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(px, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(px, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(px, 1);
    for (int r = 0; r < ch; r++) memcpy(dst + (size_t)r * w, y + r * ys, (size_t)cw);
    uint8_t *o = dst + (size_t)w * h;
    for (int r = 0; r < ch / 2; r++) memcpy(o + (size_t)r * w, uv + r * uvs, (size_t)(cw & ~1));
    CVPixelBufferUnlockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
}
/* Hand held pictures over in presentation order while more than `keep` are held and output slots are free. */
static void avc_emit(Movie *m, Signals *s, int keep) {
    while (m->nheld > keep) {
        int slot = free_out(m); if (slot < 0) return;
        int first = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[first].time) first = i;
        Held h = m->held[first]; m->held[first] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        px_to_nv12(h.px, m->out[slot], m->w, m->h); CVPixelBufferRelease(h.px);
        push_ready(m, s, slot, 0, h.time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, Pending *p) {
    if (p->size > 0 && !p->decoded) {
        if (m->nheld >= AVC_HELD - 4) return 0;   /* wait until the game takes pictures */
        uint64_t t0 = now_ns();
        m->nsample = 0; avc_parse(m, m->in[p->index] + p->offset, (size_t)p->size);
        if (m->nsample && avc_session(m)) {
            CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
            CMSampleTimingInfo timing = {kCMTimeInvalid, CMTimeMake(p->time, 1000000), kCMTimeInvalid};
            OSStatus st = CMBlockBufferCreateWithMemoryBlock(NULL, m->sample, m->nsample, kCFAllocatorNull, NULL, 0, m->nsample, 0, &block);
            if (st == noErr) st = CMSampleBufferCreateReady(NULL, block, m->vfmt, 1, 1, &timing, 1, &m->nsample, &sample);
            if (st == noErr) st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, NULL);
            if (st != noErr && ++m->errors <= 4) LOG("【红】H.264 decode of a %d-byte sample at %lld us failed (%d)", p->size, (long long)p->time, (int)st);
            if (sample) CFRelease(sample);
            if (block) CFRelease(block);
        } else if (m->nsample && ++m->errors <= 4) LOG("【红】H.264 sample at %lld us before its parameter sets: skipped", (long long)p->time);
        p->decoded = 1; m->decode_ns += now_ns() - t0;
    }
    int eos = p->flags & FLAG_EOS && !m->eos_in;
    if (eos && m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
    avc_emit(m, s, eos ? 0 : AVC_REORDER);
    if (eos) {
        int slot = free_out(m);
        if (m->nheld || slot < 0) return 0;   /* the rest leaves as the game releases output slots */
        m->eos_in = 1; push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, Pending *p) {
    if (m->codec == TYPE_AVC) return avc_decode_one(m, s, p);
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_release(m);
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->codec = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (type == TYPE_AVC) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
/* SDK 4.4 (Mario Kart 8 Deluxe's menu previews, H.264): the constructor without the thread priority. Its own code
   passes the library's default on to the four-argument one, which is what the library-path fallback above does too. */
static void h_ctor3(void *obj, int type, int format, int mode) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 in buffer mode run on the host)", type, mode, format);
        typedef void (*ctor3_fn)(void *, int, int, int);
        ((ctor3_fn)runtime_symbol("_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE"))(obj, type, format, mode); return;
    }
    h_ctor(obj, type, format, mode, 0);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    const char *want = m->codec == TYPE_AVC ? "video/avc" : movie_vpx_mime(m->vpx_type);
    if (!mime || strcmp(mime, want) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->codec == TYPE_AVC) {
        m->nsps = m->npps = 0; m->params_new = 0;
        /* The library's MP4 reader keeps the avcC record under "avcc" (the NVIDIA decoder derived csd-0 / csd-1 from it);
           an Android-style extractor gives csd-0 / csd-1. Take whichever is there. */
        static const char *const keys[] = {"csd-0", "csd-1", "avcc", "avcC", "csd"};
        for (int k = 0; k < 5 && G.md_find_buffer && G.buf_data && G.buf_size; k++) {
            void *b = NULL;
            if (!G.md_find_buffer(format, keys[k], &b) || !b) continue;
            const uint8_t *d = G.buf_data(b); size_t n = G.buf_size(b);
            LOG("H.264 format buffer \"%s\": %zu bytes%s", keys[k], n, d && n ? (d[0] == 1 ? " (avcC record)" : "") : " (empty)");
            if (d && n && n < 4096) avc_csd(m, d, n);
        }
        m->nsample = 0;   /* csd carries parameter sets only */
        LOG("H.264 csd: SPS %zu bytes, PPS %zu bytes%s", m->nsps, m->npps, m->nsps && m->npps ? "" : " (waiting for in-band parameter sets)");
    } else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->codec == TYPE_AVC ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->codec == TYPE_AVC) {   /* parameter sets and session stay; held pictures belong to the old position */
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_drop_held(m); reset_queues(m);
    } else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags, 0};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK; g_n_acq++;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    g_n_get++;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        /* A host write into guest memory, announced to the dirty-page tracker first as fs reads do (a client buffer may lie
           in a pool whose textures the graphics layer mirrors). Persona 5 Royal's CRI Mana copies the frame from here
           into its texture slots itself (nvn_mtl.m tex_mirrored). */
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { dm_guest_write_prepare(dst, (size_t)bytes); memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        /* A freed slot takes the next held picture even while inputs wait: inputs wait exactly when the held pictures
           are full (avc_decode_one), and emitting only without pending inputs then deadlocked (Mario Kart 8 Deluxe's menu
           previews, 2026-11-21: 20 held, 4 pending, every slot released; the preview stood still and the menu ignored A).
           AVC_REORDER pictures stay held, so the order is kept. */
        if (!queued) { m->out_held[index] = 0; if (m->codec == TYPE_AVC && (!m->npending || m->nheld >= AVC_HELD - 4)) avc_emit(m, &s, AVC_REORDER); drain_pending(m, &s); st = ST_OK; }
    }
    if (st == ST_OK) g_n_rel++; else g_n_rel_bad++;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    g_n_fmt++;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    if (!strcmp(name, "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE") ||
        !strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE")) return h_ctor3;
    return NULL;
}
#endif   /* libvpx */
#else
#if defined(GAME_XC3)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - after an input with end of stream, no input buffer is handed out until Flush, as MediaCodec does: handing them back
     let Xenoblade Chronicles 3's feeder read its WebM extractor past the end ~250,000 times per movie, after which the
     extractor's seek at Flush crashed (in NuMediaExtractor::fetchTrackSamples);
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; if (!m->eos_in) note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && !m->eos_in && m->nin_free > 0) {   /* after end of stream, no input until a flush (as MediaCodec) */
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) m->in_free[m->nin_free++] = index;   /* after end of stream: take the buffer back, hand none out until a flush */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_PSV)
/* movie::Decoder for VP9 video on the host with libvpx.
   the earlier port's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - after an input with end of stream, no input buffer is handed out until Flush, as MediaCodec does: handing them back
     let Xenoblade Chronicles 3's feeder read its WebM extractor past the end ~250,000 times per movie, after which the
     extractor's seek at Flush crashed (in NuMediaExtractor::fetchTrackSamples);
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. PSV_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("PSV_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("PSV_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; if (!m->eos_in) note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && !m->eos_in && m->nin_free > 0) {   /* after end of stream, no input until a flush (as MediaCodec) */
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) m->in_free[m->nin_free++] = index;   /* after end of stream: take the buffer back, hand none out until a flush */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("PSV_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_SSBU)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   H.264 (Super Mario Odyssey: the 44 .mp4 play guide movies in MovieData, High profile with B-frames, 480x544 at 30 fps)
   goes through the same entries as decoder type 1: VideoToolbox decodes each input (Annex B or length-prefixed NAL units;
   SPS and PPS are taken wherever they appear and build the session), writes NV12 directly, and a reorder buffer of
   AVC_REORDER frames hands them over in presentation order, as MediaCodec does; end of stream flushes it. */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#if __has_include(<vorbis/codec.h>)
#include <vorbis/codec.h>
#define HAVE_VORBIS 1
#else
#define HAVE_VORBIS 0
#endif
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16, IN_MAX = 16, OUT_MAX = 8 };
/* Vorbis (Super Smash Bros. Ultimate's movie sound): the buffers the library's audio decoder has, recorded 23.10. with
   TOTK_MOVIE_TRACE: 14 inputs of 32 KiB, 4 outputs; the game copies each output into its own 8 KiB buffer. */
enum { AUD_IN_BUFS = 14, AUD_IN_CAP = 32 << 10, AUD_OUT_BUFS = 4, AUD_OUT_CAP = 8 << 10 };
enum { TYPE_AVC = 1, TYPE_VORBIS = 5, MODE_BUFFER = 1, FORMAT_PCM16 = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_REORDER = 4, AVC_HOLD = 16, AVC_PARAM = 256 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int n_in, n_out, in_cap, out_cap;        /* this decoder's buffers (video: IN_BUFS x IN_CAP, OUT_BUFS frames; Vorbis: AUD_*) */
    uint8_t *in[IN_MAX]; int in_free[IN_MAX], nin_free;
    Pending pending[IN_MAX]; int npending;
    uint8_t *out[OUT_MAX]; int out_bytes[OUT_MAX], out_held[OUT_MAX];
    Ready ready[OUT_MAX]; int nready;
    Ready decoded[OUT_MAX]; int ndecoded;   /* paced: decoded, not due yet */
    int vorbis, channels, rate, bitrate;     /* Vorbis (decoder type 5): 16-bit PCM out, not paced */
    int64_t anchor; uint64_t pcm_frames, packets;   /* time of the first output frame, frames handed out since */
#if HAVE_VORBIS
    vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; int vorbis_hdr, vorbis_live;
#endif
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
    int avc;                                 /* H.264 through VideoToolbox (decoder type 1) instead of VP8 / VP9 */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vt_fmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; int nsps, npps;
    struct { uint8_t *nv12; int64_t time; } held[AVC_HOLD]; int nheld;   /* decoded, waiting for presentation order */
    uint8_t *scratch; size_t scratch_cap;    /* one access unit as 4-byte length-prefixed NAL units */
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
/* Breath of the Wild: off by default. The frame pacing holds that game at 30 fps while a movie plays (game_patches_botw.c
   runtime_game_fps_limit), so it takes every frame at the movie's rate as on the console; dropping late frames left the
   first tower's cutscene on a black screen after its last frame, the decoder never stopped (2026-10-20). */
#define MOVIE_PACE_DEFAULT 1
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = e ? strcmp(e, "0") != 0 : MOVIE_PACE_DEFAULT; } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < m->n_out; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on() && !m->vorbis) {   /* sound is consumed as the game's mixer needs it */ m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 through VideoToolbox ---- */
typedef struct { const uint8_t *p; int n; } Nal;
/* The NAL units of one input: Annex B (start codes) or 4-byte length prefixes; -1 when the lengths do not add up. */
static int split_nals(const uint8_t *d, int n, Nal *out, int max) {
    int k = 0;
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1))) {
        int start = -1;
        for (int i = 0; i + 3 <= n;) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                if (start >= 0 && k < max) { int end = i; while (end > start && !d[end - 1]) end--; out[k++] = (Nal){d + start, end - start}; }
                i += 3; start = i; continue;
            }
            i++;
        }
        if (start >= 0 && start < n && k < max) out[k++] = (Nal){d + start, n - start};
        return k;
    }
    for (int i = 0; i + 4 <= n && k < max;) {
        uint32_t len = (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3]; i += 4;
        if (!len || len > (uint32_t)(n - i)) return -1;
        out[k++] = (Nal){d + i, (int)len}; i += (int)len;
    }
    return k;
}
static void avc_close(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vt_fmt) { CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    for (int i = 0; i < m->nheld; i++) free(m->held[i].nv12);
    m->nheld = 0;
}
/* VideoToolbox output (synchronous: inside VTDecompressionSessionDecodeFrame, under the decoder's lock): copy the NV12
   planes into a held frame. */
static void avc_output(void *ref, void *frame, OSStatus st, VTDecodeInfoFlags info, CVImageBufferRef img, CMTime pts, CMTime dur) {
    Movie *m = ref; (void)frame; (void)info; (void)dur;
    if (st != noErr || !img) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 decode error %d", (int)st); return; }
    if (m->nheld == AVC_HOLD) runtime_fail("movie decoder: H.264 reorder buffer full");
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferGetPlaneCount(img) != 2) {
        LOG("【红】H.264 frame %zux%zu with %zu planes for the configured %dx%d NV12", CVPixelBufferGetWidth(img), CVPixelBufferGetHeight(img), CVPixelBufferGetPlaneCount(img), m->w, m->h);
        runtime_fail("movie decoder: unexpected H.264 frame layout");
    }
    uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(img, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(img, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(img, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(img, 1);
    for (int r = 0; r < m->h; r++) memcpy(f + (size_t)r * m->w, y + r * ys, (size_t)m->w);
    for (int r = 0; r < m->h / 2; r++) memcpy(f + (size_t)m->w * m->h + (size_t)r * m->w, uv + r * uvs, (size_t)m->w);
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
}
static int avc_session(Movie *m) {
    if (m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    const uint8_t *sets[2] = {m->sps, m->pps}; size_t sizes[2] = {(size_t)m->nsps, (size_t)m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vt_fmt);
    if (st) { LOG("【红】H.264 parameter sets rejected: %d", (int)st); runtime_fail("movie decoder: H.264 parameter sets"); }
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int pf = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionarySetValue(attrs, kCVPixelBufferPixelFormatTypeKey, n); CFRelease(n);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(NULL, m->vt_fmt, NULL, attrs, &cb, &m->vt); CFRelease(attrs);
    if (st) { LOG("【红】VideoToolbox H.264 session: %d", (int)st); runtime_fail("movie decoder: VideoToolbox H.264 session"); }
    LOG("VideoToolbox H.264 session for %dx%d", m->w, m->h);
    return 1;
}
/* An SPS (7) or PPS (8) NAL unit replaces the kept one; returns 1 when it changed. */
static int avc_param(Movie *m, const uint8_t *p, int n) {
    int type = p[0] & 31; uint8_t *dst = type == 7 ? m->sps : m->pps; int *len = type == 7 ? &m->nsps : &m->npps;
    if (n > AVC_PARAM) runtime_fail("movie decoder: H.264 parameter set too large");
    if (*len == n && !memcmp(dst, p, (size_t)n)) return 0;
    memcpy(dst, p, (size_t)n); *len = n; return 1;
}
/* The format's codec-specific data: csd-0 / csd-1 as MediaCodec has them (Annex B parameter sets), or the MP4 avcC record
   (version 1, then SPS and PPS each with a 16-bit length) the movie library keeps under "avcc". Super Mario Odyssey's
   movies carry their SPS and PPS only there (avcc, 61 bytes; the first input is an IDR slice without them). */
static void avc_codec_data(Movie *m, const void *format) {
    static bool (*find_buffer)(const void *, const char *, void **); static void *(*buffer_data)(const void *); static size_t (*buffer_size)(const void *);
    if (!find_buffer) {
        need_symbol((void **)&buffer_data, "_ZNK5movie6Buffer4DataEv"); need_symbol((void **)&buffer_size, "_ZNK5movie6Buffer4SizeEv");
        need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
    }
    static const char *const keys[] = {"csd-0", "csd-1", "csd-2", "avcc", "avcC"};   /* the movie library's own key names */
    for (int k = 0; k < 5; k++) {
        void *buf = NULL; if (!find_buffer(format, keys[k], &buf) || !buf) continue;
        const uint8_t *d = buffer_data(buf); int n = (int)buffer_size(buf); if (!d || n <= 0) continue;
        if (n > 7 && d[0] == 1) {   /* avcC */
            int at = 5, count = d[at++] & 31;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < count && at + 2 <= n; i++) { int len = d[at] << 8 | d[at + 1]; at += 2; if (len <= 0 || at + len > n) break; avc_param(m, d + at, len); at += len; }
                if (!pass && at < n) count = d[at++];
            }
        } else {
            Nal nals[8]; int c = split_nals(d, n, nals, 8);
            for (int i = 0; i < c; i++) if ((nals[i].p[0] & 31) == 7 || (nals[i].p[0] & 31) == 8) avc_param(m, nals[i].p, nals[i].n);
        }
    }
    LOG("H.264 parameter sets from the format: SPS %d bytes, PPS %d bytes", m->nsps, m->npps);
}
/* One input: parameter sets update the session, the other NAL units (access unit delimiters dropped) are one sample. */
static void avc_decode(Movie *m, const uint8_t *d, int n, int64_t time) {
    Nal nals[128]; int k = split_nals(d, n, nals, 128);
    if (k < 0) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 input of %d bytes is neither Annex B nor length-prefixed", n); return; }
    size_t bytes = 0; int changed = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31;
        if (type == 7 || type == 8) changed |= avc_param(m, nals[i].p, nals[i].n);
        else if (type != 9) bytes += 4 + (size_t)nals[i].n;
    }
    if (changed && m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    if (!bytes) return;
    if (!avc_session(m)) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 slice before its SPS and PPS"); return; }
    if (m->scratch_cap < bytes) { free(m->scratch); m->scratch = malloc(bytes); m->scratch_cap = bytes; if (!m->scratch) runtime_fail("movie H.264 sample buffer"); }
    size_t at = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31; if (type == 7 || type == 8 || type == 9) continue;
        uint32_t len = (uint32_t)nals[i].n; uint8_t *o = m->scratch + at;
        o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
        memcpy(o + 4, nals[i].p, len); at += 4 + len;
    }
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    CMSampleTimingInfo timing = {.duration = kCMTimeInvalid, .presentationTimeStamp = CMTimeMake(time, 1000000), .decodeTimeStamp = kCMTimeInvalid};
    if (CMBlockBufferCreateWithMemoryBlock(NULL, m->scratch, bytes, kCFAllocatorNull, NULL, 0, bytes, 0, &block) ||
        CMSampleBufferCreateReady(NULL, block, m->vt_fmt, 1, 1, &timing, 1, &bytes, &sample)) runtime_fail("movie decoder: H.264 sample buffer");
    VTDecodeInfoFlags info = 0;
    OSStatus st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, &info);
    CFRelease(sample); CFRelease(block);
    if (st) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】VideoToolbox DecodeFrame: %d at %lld us", (int)st, (long long)time); }
}
/* Hand held frames over in presentation order: all of them at end of stream, else those beyond the reorder depth. */
static void avc_emit(Movie *m, Signals *s, int all) {
    while (m->nheld > (all ? 0 : AVC_REORDER)) {
        int best = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[best].time) best = i;
        int slot = free_out(m); if (slot < 0) return;
        memcpy(m->out[slot], m->held[best].nv12, (size_t)frame_bytes(m)); free(m->held[best].nv12);
        int64_t time = m->held[best].time; m->held[best] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        push_ready(m, s, slot, 0, time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = eos ? m->nheld + (p->size > 0) + 1 : p->size > 0;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); avc_decode(m, m->in[p->index] + p->offset, p->size, p->time); m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    avc_emit(m, s, 0);
    if (eos) {
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_emit(m, s, 1);
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* ---- Vorbis (decoder type 5) with libvorbis ----
   Super Smash Bros. Ultimate's movies carry a Vorbis track. The library decodes it with Android's MediaCodec, which ran
   for ~19 s and then never answered the game's Flush (23.10.: the main thread waited in MediaCodec::flush; other runs
   ran its allocator dry in MatroskaSource::readBlock). Its behaviour, recorded with TOTK_MOVIE_TRACE, is rebuilt here:
   Configure gets the identification header as csd-0 and the setup header as csd-1 (the comment header is not passed);
   every input is one Vorbis packet with its time; every packet's samples come out as interleaved 16-bit PCM in one output
   (2 channels x 1024 frames = 4096 bytes for the long blocks), timed from the first output frame on (the first packet
   only primes the overlap and gives none); the output format is audio/raw with the channel count and rate. */
#if HAVE_VORBIS
static void vorbis_close(Movie *m) {
    if (m->vorbis_live) { vorbis_block_clear(&m->vb); vorbis_dsp_clear(&m->vd); m->vorbis_live = 0; }
    if (m->vorbis_hdr) { vorbis_comment_clear(&m->vc); vorbis_info_clear(&m->vi); m->vorbis_hdr = 0; }
}
static int md_buffer(void *md, const char *key, const uint8_t **data, size_t *size) {
    static int (*find_buffer)(void *, const char *, void **); static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_buffer) { need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                        need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    void *b = NULL; if (!find_buffer(md, key, &b) || !b) return 0;
    const uint8_t *base = G.buf_base(b); if (!base) return 0;
    *data = base + buf_offset(b); *size = buf_size(b); return *size > 0;
}
static int vorbis_configure(Movie *m, void *md) {
    const uint8_t *id, *setup; size_t nid, nsetup;
    if (!md_buffer(md, "csd-0", &id, &nid) || !md_buffer(md, "csd-1", &setup, &nsetup)) { LOG("【红】Vorbis configure without csd-0 / csd-1"); return 0; }
    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};   /* empty vendor, no comments, framing bit */
    vorbis_info_init(&m->vi); vorbis_comment_init(&m->vc); m->vorbis_hdr = 1;
    ogg_packet op = {.packet = (unsigned char *)id, .bytes = (long)nid, .b_o_s = 1, .packetno = 0};
    int r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op);
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)comment, .bytes = sizeof comment, .packetno = 1}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)setup, .bytes = (long)nsetup, .packetno = 2}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (r) { LOG("【红】Vorbis headers rejected (%d): identification %zu bytes, setup %zu bytes", r, nid, nsetup); return 0; }
    if (m->vi.channels != m->channels || m->vi.rate != m->rate || m->vi.channels < 1 || m->vi.channels > 8) {
        LOG("【红】Vorbis stream %d ch %ld Hz, the track says %d ch %d Hz", m->vi.channels, m->vi.rate, m->channels, m->rate); return 0;
    }
    if (vorbis_synthesis_init(&m->vd, &m->vi) || vorbis_block_init(&m->vd, &m->vb)) { LOG("【红】Vorbis decoder initialisation failed"); return 0; }
    m->vorbis_live = 1; m->packets = 0;
    return 1;
}
static int vorbis_decode_one(Movie *m, Signals *s, const Pending *p) {
    int per = m->out_cap / (2 * m->channels), most = (int)(vorbis_info_blocksize(&m->vi, 1) / 2);
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = (p->size > 0 ? (most + per - 1) / per : 0) + eos;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        ogg_packet op = {.packet = m->in[p->index] + p->offset, .bytes = p->size, .packetno = 3 + (int64_t)m->packets++, .granulepos = -1};
        int r = vorbis_synthesis(&m->vb, &op);
        if (!r) r = vorbis_synthesis_blockin(&m->vd, &m->vb);
        if (r) { m->errors++; if (m->errors <= 4) LOG("【红】Vorbis packet of %d bytes at %lld us rejected (%d)", p->size, (long long)p->time, r); }
        float **pcm; int n;
        while ((n = vorbis_synthesis_pcmout(&m->vd, &pcm)) > 0) {
            if (m->anchor < 0) m->anchor = p->time;
            for (int done = 0; done < n;) {
                int k = n - done < per ? n - done : per, slot = free_out(m);
                if (slot < 0) runtime_fail("movie decoder: Vorbis output slots counted wrong");
                int16_t *o = (int16_t *)m->out[slot];
                for (int f = 0; f < k; f++) for (int c = 0; c < m->channels; c++) {
                    float v = pcm[c][done + f] * 32768.0f;
                    o[f * m->channels + c] = (int16_t)(v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int)lrintf(v));
                }
                if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
                push_ready(m, s, slot, 0, m->anchor + (int64_t)(m->pcm_frames * 1000000ULL / (uint64_t)m->rate), k * m->channels * 2);
                m->pcm_frames += (uint64_t)k; done += k;
            }
            vorbis_synthesis_read(&m->vd, n);
        }
        m->frames++; m->decode_ns += now_ns() - t0;
        if (m->frames % 3000 == 0) LOG("Vorbis: %llu packets, %llu frames (%.1f s), %.3f ms per packet", (unsigned long long)m->frames, (unsigned long long)m->pcm_frames, m->pcm_frames / (double)m->rate, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (eos) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("Vorbis end of stream after %llu packets, %.1f s of sound, %llu errors", (unsigned long long)m->frames, m->pcm_frames / (double)m->rate, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
#else
static void vorbis_close(Movie *m) { (void)m; }
#endif

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    if (m->avc) return avc_decode_one(m, s, p);
#if HAVE_VORBIS
    if (m->vorbis) return vorbis_decode_one(m, s, p);
#endif
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_close(m); m->nsps = m->npps = 0; free(m->scratch); m->scratch = NULL; m->scratch_cap = 0;
    vorbis_close(m);
    for (int i = 0; i < IN_MAX; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_MAX; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < m->n_in; i++) m->in_free[m->nin_free++] = i;
    m->anchor = -1; m->pcm_frames = 0;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- TOTK_MOVIE_TRACE=1 (diagnostics): the calls the game makes on decoders left to the library, with arguments, results,
   the keys of every MediaData passed in or out and the size and first bytes of every buffer, to rebuild a decoder type on
   the host from what the library really does (Super Smash Bros. Ultimate's Vorbis track, decoder type 5). ---- */
static void *g_traced[MAX_MOVIES]; static int g_traced_type[MAX_MOVIES];
static int trace_on(void) { static int v = -1; if (v < 0) v = getenv("TOTK_MOVIE_TRACE") != NULL; return v; }
static int traced(const void *obj) { if (!trace_on()) return 0; for (int i = 0; i < MAX_MOVIES; i++) if (g_traced[i] == obj) return g_traced_type[i]; return 0; }
static void trace_md(const char *what, void *md) {
    if (!md) { LOG("[trace] %s: (null)", what); return; }
    static int (*find_int64)(void *, const char *, int64_t *), (*find_buffer)(void *, const char *, void **);
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_int64) { need_symbol((void **)&find_int64, "_ZNK5movie9MediaData9FindInt64EPKcPl"); need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                       need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    static const char *const keys[] = {"mime", "channel-count", "sample-rate", "durationUs", "max-input-size", "pcm-encoding", "bitrate", "bit-rate",
        "csd-0", "csd-1", "csd-2", "channel-mask", "encoder-delay", "encoder-padding", "is-adts", "aac-profile", "frame-size", "max-output-size",
        "output-buffer-size", "buffer-size", "num-buffers", "time-us", "timeUs", "is-sync-frame", "track-id", "language"};
    char line[2048]; size_t o = 0;
    for (size_t k = 0; k < sizeof keys / sizeof *keys && o < sizeof line - 128; k++) {
        const char *s = NULL; int i32 = 0; int64_t i64 = 0; void *b = NULL;
        if (G.md_find_string(md, keys[k], &s) && s) o += (size_t)snprintf(line + o, sizeof line - o, " %s=\"%s\"", keys[k], s);
        else if (G.md_find_int32(md, keys[k], &i32)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%d", keys[k], i32);
        else if (find_int64(md, keys[k], &i64)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%lld", keys[k], (long long)i64);
        else if (find_buffer(md, keys[k], &b) && b) {
            const uint8_t *p = G.buf_base(b); size_t n = buf_size(b), off = buf_offset(b);
            o += (size_t)snprintf(line + o, sizeof line - o, " %s=buf[%zu@%zu:", keys[k], n, off);
            for (size_t j = 0; p && j < n && j < 12 && o < sizeof line - 8; j++) o += (size_t)snprintf(line + o, sizeof line - o, "%02x", p[off + j]);
            o += (size_t)snprintf(line + o, sizeof line - o, "]");
        }
    }
    line[o] = 0; LOG("[trace] %s:%s", what, line);
}
static void trace_buf(const char *what, void *buf) {
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!buf_size) { need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    if (!buf) { LOG("[trace] %s: buffer (null)", what); return; }
    const uint8_t *p = G.buf_base(buf); size_t n = buf_size(buf), off = buf_offset(buf), cap = G.buf_capacity(buf);
    char hex[80]; size_t o = 0; for (size_t j = 0; p && j < n && j < 16; j++) o += (size_t)snprintf(hex + o, sizeof hex - o, "%02x", p[off + j]); hex[o] = 0;
    LOG("[trace] %s: size %zu offset %zu capacity %zu base %p head %s", what, n, off, cap, (const void *)p, hex);
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    static int vorbis_off = -1; if (vorbis_off < 0) { const char *e = getenv("TOTK_MOVIE_VORBIS"); vorbis_off = e && !strcmp(e, "0"); }   /* 0: the library's Vorbis (A/B) */
    int host_vorbis = HAVE_VORBIS && !vorbis_off && type == TYPE_VORBIS && format == FORMAT_PCM16;
    if ((!movie_is_vpx(type) && type != TYPE_AVC && !host_vorbis) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (VP8, VP9, H.264 and Vorbis to 16-bit PCM in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority);
        if (trace_on()) { pthread_mutex_lock(&g_lock); for (int i = 0; i < MAX_MOVIES; i++) if (!g_traced[i] || g_traced[i] == obj) { g_traced[i] = obj; g_traced_type[i] = type; break; } pthread_mutex_unlock(&g_lock);
                          LOG("[trace] %p ctor type %d format %d mode %d priority %d", obj, type, format, mode, priority); }
        return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->avc = type == TYPE_AVC; m->vorbis = type == TYPE_VORBIS; m->anchor = -1; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (m->avc) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
#if HAVE_VORBIS
    else if (m->vorbis) LOG("Vorbis decoder %p on the host (%s), 16-bit PCM", obj, vorbis_version_string());
#endif
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) trace_md("configure in", format); int r = ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format); if (traced(obj)) LOG("[trace] %p configure -> %#x", obj, r); return r; }
    if (!format) return ST_NULL;
#if HAVE_VORBIS
    if (m->vorbis) {
        const char *mime = NULL; int ch = 0, rate = 0, br = 0;
        G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate); G.md_find_int32(format, "bit-rate", &br);
        if (!mime || strcmp(mime, "audio/vorbis") || ch < 1 || ch > 8 || rate < 8000 || rate > 192000) {
            LOG("【红】configure: mime %s %d ch %d Hz not supported", mime ? mime : "(none)", ch, rate); return ST_UNSUPPORTED;
        }
        pthread_mutex_lock(&m->mu);
        release_codec(m); m->channels = ch; m->rate = rate; m->bitrate = br;
        if (!vorbis_configure(m, format)) { release_codec(m); pthread_mutex_unlock(&m->mu); return ST_UNSUPPORTED; }
        m->n_in = AUD_IN_BUFS; m->in_cap = AUD_IN_CAP; m->n_out = AUD_OUT_BUFS; m->out_cap = AUD_OUT_CAP;
        for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
        for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
        reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
        pthread_mutex_unlock(&m->mu);
        LOG("configured Vorbis %d ch %d Hz (blocks %d / %d), %d input buffers of %d KiB, %d outputs of %d bytes", ch, rate,
            vorbis_info_blocksize(&m->vi, 0), vorbis_info_blocksize(&m->vi, 1), m->n_in, m->in_cap >> 10, m->n_out, m->out_cap);
        return ST_OK;
    }
#endif
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, m->avc ? "video/avc" : movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->avc) avc_codec_data(m, format);   /* the session is made at the first slice (avc_session) */
    else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    m->n_in = IN_BUFS; m->in_cap = IN_CAP; m->n_out = OUT_BUFS; m->out_cap = frame_bytes(m);
    for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->avc ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) LOG("[trace] %p register events %p", obj, events); return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events); }
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    if (m->vorbis) {   /* what the library's Vorbis decoder reports (recorded): mime, channels, rate, the track's bit rate */
        G.md_set_string(md, "mime", "audio/raw"); G.md_set_int32(md, "channel-count", m->channels);
        G.md_set_int32(md, "sample-rate", m->rate); G.md_set_int32(md, "bit-rate", m->bitrate); return;
    }
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md); if (traced(obj)) { LOG("[trace] %p output format -> %#x", obj, r); trace_md("output format", md); } return r; }
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p start ...", obj); int r = ((int_fn)G.orig[MOVIE_START])(obj); if (t) LOG("[trace] %p start -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p stop ...", obj); int r = ((int_fn)G.orig[MOVIE_STOP])(obj); if (t) LOG("[trace] %p stop -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p reset ...", obj); int r = ((int_fn)G.orig[MOVIE_RESET])(obj); if (t) LOG("[trace] %p reset -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p flush ...", obj); int r = ((int_fn)G.orig[MOVIE_FLUSH])(obj); if (t) LOG("[trace] %p flush -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->avc) { avc_close(m); reset_queues(m); }   /* the parameter sets stay for the next key frame */
#if HAVE_VORBIS
    else if (m->configured && m->vorbis) { LOG("Vorbis flush after %llu packets, %.1f s of sound", (unsigned long long)m->packets, m->pcm_frames / (double)m->rate); vorbis_synthesis_restart(&m->vd); reset_queues(m); }
#endif
    else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p acquire input #%u -> %#x index %d remaining %d", obj, n, r, index ? *index : -9, remaining ? *remaining : -9); return r; }
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf); static unsigned n; if (traced(obj) && ++n <= 8) { LOG("[trace] %p get input %d -> %#x", obj, index, r); trace_buf("input buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    if (index < 0 || index >= m->n_in || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, m->in_cap); G.buf_set_data(buf, m->in[index], (size_t)m->in_cap);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj);
    if (!m) { int r = ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0 || flags)) LOG("[trace] %p send input #%u index %d offset %d size %d time %lld flags %#x -> %#x", obj, n, index, offset, size, (long long)time, flags, r); return r; }
    if (index < 0 || index >= m->n_in || offset < 0 || size < 0 || (int64_t)offset + size > m->in_cap) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining); static unsigned n; if (traced(obj) && r == 0 && (++n <= 40 || n % 500 == 0 || (flags && *flags))) LOG("[trace] %p acquire output #%u -> index %d time %lld flags %#x remaining %d", obj, n, *index, (long long)*time, *flags, *remaining); return r; }
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count); if (traced(obj)) LOG("[trace] %p output size -> %#x size %d count %d", obj, r, size ? *size : -9, count ? *count : -9); return r; }
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? m->out_cap : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj);
    if (!m) { int r = ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p release output %d #%u -> %#x", obj, index, n, r); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md); static unsigned n; if (traced(obj) && ++n <= 6) { LOG("[trace] %p output buffer format %d -> %#x", obj, index, r); trace_md("output buffer format", md); } return r; }
    if (!md) return ST_NULL;
    if (index < 0 || index >= m->n_out || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output+format %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); if (n <= 4) trace_md("output buffer format", md); } return r; }
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_TMNT)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   H.264 (Super Mario Odyssey: the 44 .mp4 play guide movies in MovieData, High profile with B-frames, 480x544 at 30 fps)
   goes through the same entries as decoder type 1: VideoToolbox decodes each input (Annex B or length-prefixed NAL units;
   SPS and PPS are taken wherever they appear and build the session), writes NV12 directly, and a reorder buffer of
   AVC_REORDER frames hands them over in presentation order, as MediaCodec does; end of stream flushes it. */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#if defined(TMNT_EXTERNAL_VORBIS)
#include <vorbis/codec.h>
#define HAVE_VORBIS 1
#else
#define HAVE_VORBIS 0
#endif
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16, IN_MAX = 16, OUT_MAX = 8 };
/* Vorbis (Super Smash Bros. Ultimate's movie sound): the buffers the library's audio decoder has, recorded 23.10. with
   TOTK_MOVIE_TRACE: 14 inputs of 32 KiB, 4 outputs; the game copies each output into its own 8 KiB buffer. */
enum { AUD_IN_BUFS = 14, AUD_IN_CAP = 32 << 10, AUD_OUT_BUFS = 4, AUD_OUT_CAP = 8 << 10 };
enum { TYPE_AVC = 1, TYPE_VORBIS = 5, MODE_BUFFER = 1, FORMAT_PCM16 = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_REORDER = 4, AVC_HOLD = 16, AVC_PARAM = 256 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int n_in, n_out, in_cap, out_cap;        /* this decoder's buffers (video: IN_BUFS x IN_CAP, OUT_BUFS frames; Vorbis: AUD_*) */
    uint8_t *in[IN_MAX]; int in_free[IN_MAX], nin_free;
    Pending pending[IN_MAX]; int npending;
    uint8_t *out[OUT_MAX]; int out_bytes[OUT_MAX], out_held[OUT_MAX];
    Ready ready[OUT_MAX]; int nready;
    Ready decoded[OUT_MAX]; int ndecoded;   /* paced: decoded, not due yet */
    int vorbis, channels, rate, bitrate;     /* Vorbis (decoder type 5): 16-bit PCM out, not paced */
    int64_t anchor; uint64_t pcm_frames, packets;   /* time of the first output frame, frames handed out since */
#if HAVE_VORBIS
    vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; int vorbis_hdr, vorbis_live;
#endif
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
    int avc;                                 /* H.264 through VideoToolbox (decoder type 1) instead of VP8 / VP9 */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vt_fmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; int nsps, npps;
    struct { uint8_t *nv12; int64_t time; } held[AVC_HOLD]; int nheld;   /* decoded, waiting for presentation order */
    uint8_t *scratch; size_t scratch_cap;    /* one access unit as 4-byte length-prefixed NAL units */
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
/* Breath of the Wild: off by default. The frame pacing holds that game at 30 fps while a movie plays (game_patches_botw.c
   runtime_game_fps_limit), so it takes every frame at the movie's rate as on the console; dropping late frames left the
   first tower's cutscene on a black screen after its last frame, the decoder never stopped (2026-10-20). */
#define MOVIE_PACE_DEFAULT 1
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = e ? strcmp(e, "0") != 0 : MOVIE_PACE_DEFAULT; } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < m->n_out; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on() && !m->vorbis) {   /* sound is consumed as the game's mixer needs it */ m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 through VideoToolbox ---- */
typedef struct { const uint8_t *p; int n; } Nal;
/* The NAL units of one input: Annex B (start codes) or 4-byte length prefixes; -1 when the lengths do not add up. */
static int split_nals(const uint8_t *d, int n, Nal *out, int max) {
    int k = 0;
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1))) {
        int start = -1;
        for (int i = 0; i + 3 <= n;) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                if (start >= 0 && k < max) { int end = i; while (end > start && !d[end - 1]) end--; out[k++] = (Nal){d + start, end - start}; }
                i += 3; start = i; continue;
            }
            i++;
        }
        if (start >= 0 && start < n && k < max) out[k++] = (Nal){d + start, n - start};
        return k;
    }
    for (int i = 0; i + 4 <= n && k < max;) {
        uint32_t len = (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3]; i += 4;
        if (!len || len > (uint32_t)(n - i)) return -1;
        out[k++] = (Nal){d + i, (int)len}; i += (int)len;
    }
    return k;
}
static void avc_close(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vt_fmt) { CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    for (int i = 0; i < m->nheld; i++) free(m->held[i].nv12);
    m->nheld = 0;
}
/* VideoToolbox output (synchronous: inside VTDecompressionSessionDecodeFrame, under the decoder's lock): copy the NV12
   planes into a held frame. */
static void avc_output(void *ref, void *frame, OSStatus st, VTDecodeInfoFlags info, CVImageBufferRef img, CMTime pts, CMTime dur) {
    Movie *m = ref; (void)frame; (void)info; (void)dur;
    if (st != noErr || !img) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 decode error %d", (int)st); return; }
    if (m->nheld == AVC_HOLD) runtime_fail("movie decoder: H.264 reorder buffer full");
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferGetPlaneCount(img) != 2) {
        LOG("【红】H.264 frame %zux%zu with %zu planes for the configured %dx%d NV12", CVPixelBufferGetWidth(img), CVPixelBufferGetHeight(img), CVPixelBufferGetPlaneCount(img), m->w, m->h);
        runtime_fail("movie decoder: unexpected H.264 frame layout");
    }
    uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(img, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(img, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(img, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(img, 1);
    for (int r = 0; r < m->h; r++) memcpy(f + (size_t)r * m->w, y + r * ys, (size_t)m->w);
    for (int r = 0; r < m->h / 2; r++) memcpy(f + (size_t)m->w * m->h + (size_t)r * m->w, uv + r * uvs, (size_t)m->w);
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
}
static int avc_session(Movie *m) {
    if (m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    const uint8_t *sets[2] = {m->sps, m->pps}; size_t sizes[2] = {(size_t)m->nsps, (size_t)m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vt_fmt);
    if (st) { LOG("【红】H.264 parameter sets rejected: %d", (int)st); runtime_fail("movie decoder: H.264 parameter sets"); }
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int pf = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionarySetValue(attrs, kCVPixelBufferPixelFormatTypeKey, n); CFRelease(n);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(NULL, m->vt_fmt, NULL, attrs, &cb, &m->vt); CFRelease(attrs);
    if (st) { LOG("【红】VideoToolbox H.264 session: %d", (int)st); runtime_fail("movie decoder: VideoToolbox H.264 session"); }
    LOG("VideoToolbox H.264 session for %dx%d", m->w, m->h);
    return 1;
}
/* An SPS (7) or PPS (8) NAL unit replaces the kept one; returns 1 when it changed. */
static int avc_param(Movie *m, const uint8_t *p, int n) {
    int type = p[0] & 31; uint8_t *dst = type == 7 ? m->sps : m->pps; int *len = type == 7 ? &m->nsps : &m->npps;
    if (n > AVC_PARAM) runtime_fail("movie decoder: H.264 parameter set too large");
    if (*len == n && !memcmp(dst, p, (size_t)n)) return 0;
    memcpy(dst, p, (size_t)n); *len = n; return 1;
}
/* The format's codec-specific data: csd-0 / csd-1 as MediaCodec has them (Annex B parameter sets), or the MP4 avcC record
   (version 1, then SPS and PPS each with a 16-bit length) the movie library keeps under "avcc". Super Mario Odyssey's
   movies carry their SPS and PPS only there (avcc, 61 bytes; the first input is an IDR slice without them). */
static void avc_codec_data(Movie *m, const void *format) {
    static bool (*find_buffer)(const void *, const char *, void **); static void *(*buffer_data)(const void *); static size_t (*buffer_size)(const void *);
    if (!find_buffer) {
        need_symbol((void **)&buffer_data, "_ZNK5movie6Buffer4DataEv"); need_symbol((void **)&buffer_size, "_ZNK5movie6Buffer4SizeEv");
        need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
    }
    static const char *const keys[] = {"csd-0", "csd-1", "csd-2", "avcc", "avcC"};   /* the movie library's own key names */
    for (int k = 0; k < 5; k++) {
        void *buf = NULL; if (!find_buffer(format, keys[k], &buf) || !buf) continue;
        const uint8_t *d = buffer_data(buf); int n = (int)buffer_size(buf); if (!d || n <= 0) continue;
        if (n > 7 && d[0] == 1) {   /* avcC */
            int at = 5, count = d[at++] & 31;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < count && at + 2 <= n; i++) { int len = d[at] << 8 | d[at + 1]; at += 2; if (len <= 0 || at + len > n) break; avc_param(m, d + at, len); at += len; }
                if (!pass && at < n) count = d[at++];
            }
        } else {
            Nal nals[8]; int c = split_nals(d, n, nals, 8);
            for (int i = 0; i < c; i++) if ((nals[i].p[0] & 31) == 7 || (nals[i].p[0] & 31) == 8) avc_param(m, nals[i].p, nals[i].n);
        }
    }
    LOG("H.264 parameter sets from the format: SPS %d bytes, PPS %d bytes", m->nsps, m->npps);
}
/* One input: parameter sets update the session, the other NAL units (access unit delimiters dropped) are one sample. */
static void avc_decode(Movie *m, const uint8_t *d, int n, int64_t time) {
    Nal nals[128]; int k = split_nals(d, n, nals, 128);
    if (k < 0) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 input of %d bytes is neither Annex B nor length-prefixed", n); return; }
    size_t bytes = 0; int changed = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31;
        if (type == 7 || type == 8) changed |= avc_param(m, nals[i].p, nals[i].n);
        else if (type != 9) bytes += 4 + (size_t)nals[i].n;
    }
    if (changed && m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    if (!bytes) return;
    if (!avc_session(m)) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 slice before its SPS and PPS"); return; }
    if (m->scratch_cap < bytes) { free(m->scratch); m->scratch = malloc(bytes); m->scratch_cap = bytes; if (!m->scratch) runtime_fail("movie H.264 sample buffer"); }
    size_t at = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31; if (type == 7 || type == 8 || type == 9) continue;
        uint32_t len = (uint32_t)nals[i].n; uint8_t *o = m->scratch + at;
        o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
        memcpy(o + 4, nals[i].p, len); at += 4 + len;
    }
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    CMSampleTimingInfo timing = {.duration = kCMTimeInvalid, .presentationTimeStamp = CMTimeMake(time, 1000000), .decodeTimeStamp = kCMTimeInvalid};
    if (CMBlockBufferCreateWithMemoryBlock(NULL, m->scratch, bytes, kCFAllocatorNull, NULL, 0, bytes, 0, &block) ||
        CMSampleBufferCreateReady(NULL, block, m->vt_fmt, 1, 1, &timing, 1, &bytes, &sample)) runtime_fail("movie decoder: H.264 sample buffer");
    VTDecodeInfoFlags info = 0;
    OSStatus st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, &info);
    CFRelease(sample); CFRelease(block);
    if (st) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】VideoToolbox DecodeFrame: %d at %lld us", (int)st, (long long)time); }
}
/* Hand held frames over in presentation order: all of them at end of stream, else those beyond the reorder depth. */
static void avc_emit(Movie *m, Signals *s, int all) {
    while (m->nheld > (all ? 0 : AVC_REORDER)) {
        int best = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[best].time) best = i;
        int slot = free_out(m); if (slot < 0) return;
        memcpy(m->out[slot], m->held[best].nv12, (size_t)frame_bytes(m)); free(m->held[best].nv12);
        int64_t time = m->held[best].time; m->held[best] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        push_ready(m, s, slot, 0, time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = eos ? m->nheld + (p->size > 0) + 1 : p->size > 0;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); avc_decode(m, m->in[p->index] + p->offset, p->size, p->time); m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    avc_emit(m, s, 0);
    if (eos) {
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_emit(m, s, 1);
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* ---- Vorbis (decoder type 5) with libvorbis ----
   Super Smash Bros. Ultimate's movies carry a Vorbis track. The library decodes it with Android's MediaCodec, which ran
   for ~19 s and then never answered the game's Flush (23.10.: the main thread waited in MediaCodec::flush; other runs
   ran its allocator dry in MatroskaSource::readBlock). Its behaviour, recorded with TOTK_MOVIE_TRACE, is rebuilt here:
   Configure gets the identification header as csd-0 and the setup header as csd-1 (the comment header is not passed);
   every input is one Vorbis packet with its time; every packet's samples come out as interleaved 16-bit PCM in one output
   (2 channels x 1024 frames = 4096 bytes for the long blocks), timed from the first output frame on (the first packet
   only primes the overlap and gives none); the output format is audio/raw with the channel count and rate. */
#if HAVE_VORBIS
static void vorbis_close(Movie *m) {
    if (m->vorbis_live) { vorbis_block_clear(&m->vb); vorbis_dsp_clear(&m->vd); m->vorbis_live = 0; }
    if (m->vorbis_hdr) { vorbis_comment_clear(&m->vc); vorbis_info_clear(&m->vi); m->vorbis_hdr = 0; }
}
static int md_buffer(void *md, const char *key, const uint8_t **data, size_t *size) {
    static int (*find_buffer)(void *, const char *, void **); static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_buffer) { need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                        need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    void *b = NULL; if (!find_buffer(md, key, &b) || !b) return 0;
    const uint8_t *base = G.buf_base(b); if (!base) return 0;
    *data = base + buf_offset(b); *size = buf_size(b); return *size > 0;
}
static int vorbis_configure(Movie *m, void *md) {
    const uint8_t *id, *setup; size_t nid, nsetup;
    if (!md_buffer(md, "csd-0", &id, &nid) || !md_buffer(md, "csd-1", &setup, &nsetup)) { LOG("【红】Vorbis configure without csd-0 / csd-1"); return 0; }
    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};   /* empty vendor, no comments, framing bit */
    vorbis_info_init(&m->vi); vorbis_comment_init(&m->vc); m->vorbis_hdr = 1;
    ogg_packet op = {.packet = (unsigned char *)id, .bytes = (long)nid, .b_o_s = 1, .packetno = 0};
    int r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op);
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)comment, .bytes = sizeof comment, .packetno = 1}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)setup, .bytes = (long)nsetup, .packetno = 2}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (r) { LOG("【红】Vorbis headers rejected (%d): identification %zu bytes, setup %zu bytes", r, nid, nsetup); return 0; }
    if (m->vi.channels != m->channels || m->vi.rate != m->rate || m->vi.channels < 1 || m->vi.channels > 8) {
        LOG("【红】Vorbis stream %d ch %ld Hz, the track says %d ch %d Hz", m->vi.channels, m->vi.rate, m->channels, m->rate); return 0;
    }
    if (vorbis_synthesis_init(&m->vd, &m->vi) || vorbis_block_init(&m->vd, &m->vb)) { LOG("【红】Vorbis decoder initialisation failed"); return 0; }
    m->vorbis_live = 1; m->packets = 0;
    return 1;
}
static int vorbis_decode_one(Movie *m, Signals *s, const Pending *p) {
    int per = m->out_cap / (2 * m->channels), most = (int)(vorbis_info_blocksize(&m->vi, 1) / 2);
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = (p->size > 0 ? (most + per - 1) / per : 0) + eos;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        ogg_packet op = {.packet = m->in[p->index] + p->offset, .bytes = p->size, .packetno = 3 + (int64_t)m->packets++, .granulepos = -1};
        int r = vorbis_synthesis(&m->vb, &op);
        if (!r) r = vorbis_synthesis_blockin(&m->vd, &m->vb);
        if (r) { m->errors++; if (m->errors <= 4) LOG("【红】Vorbis packet of %d bytes at %lld us rejected (%d)", p->size, (long long)p->time, r); }
        float **pcm; int n;
        while ((n = vorbis_synthesis_pcmout(&m->vd, &pcm)) > 0) {
            if (m->anchor < 0) m->anchor = p->time;
            for (int done = 0; done < n;) {
                int k = n - done < per ? n - done : per, slot = free_out(m);
                if (slot < 0) runtime_fail("movie decoder: Vorbis output slots counted wrong");
                int16_t *o = (int16_t *)m->out[slot];
                for (int f = 0; f < k; f++) for (int c = 0; c < m->channels; c++) {
                    float v = pcm[c][done + f] * 32768.0f;
                    o[f * m->channels + c] = (int16_t)(v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int)lrintf(v));
                }
                if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
                push_ready(m, s, slot, 0, m->anchor + (int64_t)(m->pcm_frames * 1000000ULL / (uint64_t)m->rate), k * m->channels * 2);
                m->pcm_frames += (uint64_t)k; done += k;
            }
            vorbis_synthesis_read(&m->vd, n);
        }
        m->frames++; m->decode_ns += now_ns() - t0;
        if (m->frames % 3000 == 0) LOG("Vorbis: %llu packets, %llu frames (%.1f s), %.3f ms per packet", (unsigned long long)m->frames, (unsigned long long)m->pcm_frames, m->pcm_frames / (double)m->rate, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (eos) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("Vorbis end of stream after %llu packets, %.1f s of sound, %llu errors", (unsigned long long)m->frames, m->pcm_frames / (double)m->rate, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
#else
static void vorbis_close(Movie *m) { (void)m; }
#endif

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    if (m->avc) return avc_decode_one(m, s, p);
#if HAVE_VORBIS
    if (m->vorbis) return vorbis_decode_one(m, s, p);
#endif
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_close(m); m->nsps = m->npps = 0; free(m->scratch); m->scratch = NULL; m->scratch_cap = 0;
    vorbis_close(m);
    for (int i = 0; i < IN_MAX; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_MAX; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < m->n_in; i++) m->in_free[m->nin_free++] = i;
    m->anchor = -1; m->pcm_frames = 0;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- TOTK_MOVIE_TRACE=1 (diagnostics): the calls the game makes on decoders left to the library, with arguments, results,
   the keys of every MediaData passed in or out and the size and first bytes of every buffer, to rebuild a decoder type on
   the host from what the library really does (Super Smash Bros. Ultimate's Vorbis track, decoder type 5). ---- */
static void *g_traced[MAX_MOVIES]; static int g_traced_type[MAX_MOVIES];
static int trace_on(void) { static int v = -1; if (v < 0) v = getenv("TOTK_MOVIE_TRACE") != NULL; return v; }
static int traced(const void *obj) { if (!trace_on()) return 0; for (int i = 0; i < MAX_MOVIES; i++) if (g_traced[i] == obj) return g_traced_type[i]; return 0; }
static void trace_md(const char *what, void *md) {
    if (!md) { LOG("[trace] %s: (null)", what); return; }
    static int (*find_int64)(void *, const char *, int64_t *), (*find_buffer)(void *, const char *, void **);
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_int64) { need_symbol((void **)&find_int64, "_ZNK5movie9MediaData9FindInt64EPKcPl"); need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                       need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    static const char *const keys[] = {"mime", "channel-count", "sample-rate", "durationUs", "max-input-size", "pcm-encoding", "bitrate", "bit-rate",
        "csd-0", "csd-1", "csd-2", "channel-mask", "encoder-delay", "encoder-padding", "is-adts", "aac-profile", "frame-size", "max-output-size",
        "output-buffer-size", "buffer-size", "num-buffers", "time-us", "timeUs", "is-sync-frame", "track-id", "language"};
    char line[2048]; size_t o = 0;
    for (size_t k = 0; k < sizeof keys / sizeof *keys && o < sizeof line - 128; k++) {
        const char *s = NULL; int i32 = 0; int64_t i64 = 0; void *b = NULL;
        if (G.md_find_string(md, keys[k], &s) && s) o += (size_t)snprintf(line + o, sizeof line - o, " %s=\"%s\"", keys[k], s);
        else if (G.md_find_int32(md, keys[k], &i32)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%d", keys[k], i32);
        else if (find_int64(md, keys[k], &i64)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%lld", keys[k], (long long)i64);
        else if (find_buffer(md, keys[k], &b) && b) {
            const uint8_t *p = G.buf_base(b); size_t n = buf_size(b), off = buf_offset(b);
            o += (size_t)snprintf(line + o, sizeof line - o, " %s=buf[%zu@%zu:", keys[k], n, off);
            for (size_t j = 0; p && j < n && j < 12 && o < sizeof line - 8; j++) o += (size_t)snprintf(line + o, sizeof line - o, "%02x", p[off + j]);
            o += (size_t)snprintf(line + o, sizeof line - o, "]");
        }
    }
    line[o] = 0; LOG("[trace] %s:%s", what, line);
}
static void trace_buf(const char *what, void *buf) {
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!buf_size) { need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    if (!buf) { LOG("[trace] %s: buffer (null)", what); return; }
    const uint8_t *p = G.buf_base(buf); size_t n = buf_size(buf), off = buf_offset(buf), cap = G.buf_capacity(buf);
    char hex[80]; size_t o = 0; for (size_t j = 0; p && j < n && j < 16; j++) o += (size_t)snprintf(hex + o, sizeof hex - o, "%02x", p[off + j]); hex[o] = 0;
    LOG("[trace] %s: size %zu offset %zu capacity %zu base %p head %s", what, n, off, cap, (const void *)p, hex);
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    static int vorbis_off = -1; if (vorbis_off < 0) { const char *e = getenv("TOTK_MOVIE_VORBIS"); vorbis_off = e && !strcmp(e, "0"); }   /* 0: the library's Vorbis (A/B) */
    int host_vorbis = HAVE_VORBIS && !vorbis_off && type == TYPE_VORBIS && format == FORMAT_PCM16;
    if ((!movie_is_vpx(type) && type != TYPE_AVC && !host_vorbis) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (VP8, VP9, H.264 and Vorbis to 16-bit PCM in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority);
        if (trace_on()) { pthread_mutex_lock(&g_lock); for (int i = 0; i < MAX_MOVIES; i++) if (!g_traced[i] || g_traced[i] == obj) { g_traced[i] = obj; g_traced_type[i] = type; break; } pthread_mutex_unlock(&g_lock);
                          LOG("[trace] %p ctor type %d format %d mode %d priority %d", obj, type, format, mode, priority); }
        return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->avc = type == TYPE_AVC; m->vorbis = type == TYPE_VORBIS; m->anchor = -1; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (m->avc) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
#if HAVE_VORBIS
    else if (m->vorbis) LOG("Vorbis decoder %p on the host (%s), 16-bit PCM", obj, vorbis_version_string());
#endif
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) trace_md("configure in", format); int r = ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format); if (traced(obj)) LOG("[trace] %p configure -> %#x", obj, r); return r; }
    if (!format) return ST_NULL;
#if HAVE_VORBIS
    if (m->vorbis) {
        const char *mime = NULL; int ch = 0, rate = 0, br = 0;
        G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate); G.md_find_int32(format, "bit-rate", &br);
        if (!mime || strcmp(mime, "audio/vorbis") || ch < 1 || ch > 8 || rate < 8000 || rate > 192000) {
            LOG("【红】configure: mime %s %d ch %d Hz not supported", mime ? mime : "(none)", ch, rate); return ST_UNSUPPORTED;
        }
        pthread_mutex_lock(&m->mu);
        release_codec(m); m->channels = ch; m->rate = rate; m->bitrate = br;
        if (!vorbis_configure(m, format)) { release_codec(m); pthread_mutex_unlock(&m->mu); return ST_UNSUPPORTED; }
        m->n_in = AUD_IN_BUFS; m->in_cap = AUD_IN_CAP; m->n_out = AUD_OUT_BUFS; m->out_cap = AUD_OUT_CAP;
        for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
        for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
        reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
        pthread_mutex_unlock(&m->mu);
        LOG("configured Vorbis %d ch %d Hz (blocks %d / %d), %d input buffers of %d KiB, %d outputs of %d bytes", ch, rate,
            vorbis_info_blocksize(&m->vi, 0), vorbis_info_blocksize(&m->vi, 1), m->n_in, m->in_cap >> 10, m->n_out, m->out_cap);
        return ST_OK;
    }
#endif
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, m->avc ? "video/avc" : movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->avc) avc_codec_data(m, format);   /* the session is made at the first slice (avc_session) */
    else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    m->n_in = IN_BUFS; m->in_cap = IN_CAP; m->n_out = OUT_BUFS; m->out_cap = frame_bytes(m);
    for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->avc ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) LOG("[trace] %p register events %p", obj, events); return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events); }
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    if (m->vorbis) {   /* what the library's Vorbis decoder reports (recorded): mime, channels, rate, the track's bit rate */
        G.md_set_string(md, "mime", "audio/raw"); G.md_set_int32(md, "channel-count", m->channels);
        G.md_set_int32(md, "sample-rate", m->rate); G.md_set_int32(md, "bit-rate", m->bitrate); return;
    }
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md); if (traced(obj)) { LOG("[trace] %p output format -> %#x", obj, r); trace_md("output format", md); } return r; }
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p start ...", obj); int r = ((int_fn)G.orig[MOVIE_START])(obj); if (t) LOG("[trace] %p start -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p stop ...", obj); int r = ((int_fn)G.orig[MOVIE_STOP])(obj); if (t) LOG("[trace] %p stop -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p reset ...", obj); int r = ((int_fn)G.orig[MOVIE_RESET])(obj); if (t) LOG("[trace] %p reset -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p flush ...", obj); int r = ((int_fn)G.orig[MOVIE_FLUSH])(obj); if (t) LOG("[trace] %p flush -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->avc) { avc_close(m); reset_queues(m); }   /* the parameter sets stay for the next key frame */
#if HAVE_VORBIS
    else if (m->configured && m->vorbis) { LOG("Vorbis flush after %llu packets, %.1f s of sound", (unsigned long long)m->packets, m->pcm_frames / (double)m->rate); vorbis_synthesis_restart(&m->vd); reset_queues(m); }
#endif
    else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p acquire input #%u -> %#x index %d remaining %d", obj, n, r, index ? *index : -9, remaining ? *remaining : -9); return r; }
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf); static unsigned n; if (traced(obj) && ++n <= 8) { LOG("[trace] %p get input %d -> %#x", obj, index, r); trace_buf("input buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    if (index < 0 || index >= m->n_in || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, m->in_cap); G.buf_set_data(buf, m->in[index], (size_t)m->in_cap);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj);
    if (!m) { int r = ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0 || flags)) LOG("[trace] %p send input #%u index %d offset %d size %d time %lld flags %#x -> %#x", obj, n, index, offset, size, (long long)time, flags, r); return r; }
    if (index < 0 || index >= m->n_in || offset < 0 || size < 0 || (int64_t)offset + size > m->in_cap) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining); static unsigned n; if (traced(obj) && r == 0 && (++n <= 40 || n % 500 == 0 || (flags && *flags))) LOG("[trace] %p acquire output #%u -> index %d time %lld flags %#x remaining %d", obj, n, *index, (long long)*time, *flags, *remaining); return r; }
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count); if (traced(obj)) LOG("[trace] %p output size -> %#x size %d count %d", obj, r, size ? *size : -9, count ? *count : -9); return r; }
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? m->out_cap : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj);
    if (!m) { int r = ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p release output %d #%u -> %#x", obj, index, n, r); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md); static unsigned n; if (traced(obj) && ++n <= 6) { LOG("[trace] %p output buffer format %d -> %#x", obj, index, r); trace_md("output buffer format", md); } return r; }
    if (!md) return ST_NULL;
    if (index < 0 || index >= m->n_out || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output+format %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); if (n <= 4) trace_md("output buffer format", md); } return r; }
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#else
#if defined(GAME_DREAD)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   Texture mode (mode 2, output format 3; Metroid Dread): the game hands GetOutputBuffer a movie::Buffer whose data is one
   of its NVN texture objects (the NVNtexture itself, with a nominal capacity of 8) and whose NvnSync it waits on, and the library copies the frame into that texture
   and releases the index (DecoderImpl::CopyOutputBufferToClientTextureAndRelease). Here the NV12 frame is converted to
   the texture's format with the colour matrix and range the VP9 stream declares (BT.709 when it declares none and the
   picture is 720 lines or more, else BT.601), written with the graphics layer's own nvnTextureWriteTexels, and the sync
   is fenced with nvnQueueFenceSync, which signals once the work submitted so far (the write included) has finished. */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <stdatomic.h>
#include <mach/mach.h>
#include "mach_vm_compat.h"   /* <mach/mach_vm.h> is an #error in the iOS SDK */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, MODE_TEXTURE = 2, FORMAT_TEXTURE = 3, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, mode, configured, started, w, h, eos_in, format_sent, last_error;
    int cs, full_range;                  /* colour space and range the stream declares (vpx_color_space_t / range) */
    uint8_t *rgba;                       /* texture mode: the converted frame */
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    int start_pending;                   /* Start's first "input available", delivered at the next present */
    _Atomic uint64_t epoch;              /* bumped (under g_signal) by Stop, Reset, RegisterClientEvents and destruction */
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.buf_nvn_sync, "_ZNK5movie6Buffer10GetNvnSyncEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
/* As the library, no client event is signalled once Stop, Reset, a new RegisterClientEvents or the destructor has
   returned: the game finalizes the events and frees their memory right after (Metroid Dread's movie thread). Each noted
   signal keeps its decoder and epoch; those calls bump the epoch under g_signal's write lock, which also waits for
   signals being fired, and fire() drops a signal whose decoder is gone or whose epoch has changed. */
static pthread_rwlock_t g_signal = PTHREAD_RWLOCK_INITIALIZER;
typedef struct { void *ev[8]; const Movie *m[8]; uint64_t epoch[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) {
    if (m->events && m->events[which] && s->n < 8) { s->ev[s->n] = m->events[which]; s->m[s->n] = m; s->epoch[s->n++] = m->epoch; }
}
static void fire(const Signals *s) {
    if (!s->n) return;
    pthread_rwlock_rdlock(&g_signal);
    for (int i = 0; i < s->n; i++) {
        int live = 0;
        pthread_mutex_lock(&g_lock);
        for (int k = 0; k < MAX_MOVIES; k++) if (g_movies[k] == s->m[i]) live = g_movies[k]->epoch == s->epoch[i];
        pthread_mutex_unlock(&g_lock);
        if (live) G.signal_event(s->ev[i]);
    }
    pthread_rwlock_unlock(&g_signal);
}
static void revoke_events(Movie *m) { pthread_rwlock_wrlock(&g_signal); m->epoch++; pthread_rwlock_unlock(&g_signal); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu);
        if (m->started && m->start_pending) { m->start_pending = 0; note(m, &s, EV_INPUT); }
        if (m->started) release_due(m, &s, g_clock());
        pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h); m->cs = img->cs; m->full_range = img->range == VPX_CR_FULL_RANGE;
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    /* After the end-of-stream input no further input is offered until a flush or reset (MediaCodec): an "input
       available" signal here made Metroid Dread's movie threads feed end of stream again in a busy loop. */
    m->in_free[m->nin_free++] = p->index; if (!m->eos_in) note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    free(m->rgba); m->rgba = NULL;
    /* No slot stays held over freed memory (Echoes of Wisdom's movie_host.c, as Kirby's, PR #819): the game can ask for a
       frame it acquired just before Stop or Reset from another thread; that call now gets ST_ERROR instead of
       converting from a freed frame (in texture mode nv12_to_rgba read m->out[index] after it was freed). */
    memset(m->out_held, 0, sizeof m->out_held); memset(m->out_bytes, 0, sizeof m->out_bytes);
    m->configured = m->started = m->start_pending = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || !(mode == MODE_BUFFER || (mode == MODE_TEXTURE && format == FORMAT_TEXTURE))) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode and in texture mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->mode = mode; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d, mode %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format, mode);
}
static int player_trace(void) { static int on = -1; if (on < 0) on = getenv("DREAD_OS_TRACE") != NULL; return on; }
/* Diagnostic (DREAD_OS_TRACE): Metroid Dread's movie player state (decoder = wrapper + 0x50, wrapper + 0x30 = player, player + 0x2c =
   state), read safely; -1 when unreadable. Logged at Stop and destruction. */
static int player_state(const void *obj) {
    uint64_t player = 0; int32_t state = -1; mach_vm_size_t got = 0;
    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)(uintptr_t)obj - 0x50 + 0x30, 8, (mach_vm_address_t)(uintptr_t)&player, &got) != KERN_SUCCESS || !player) return -1;
    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)(player + 0x2c), 4, (mach_vm_address_t)(uintptr_t)&state, &got) != KERN_SUCCESS) return -1;
    return state;
}
static int player_tracks(const void *obj) {   /* the player's track count (player + 0x68), -1 when unreadable */
    uint64_t player = 0; int32_t n = -1; mach_vm_size_t got = 0;
    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)(uintptr_t)obj - 0x50 + 0x30, 8, (mach_vm_address_t)(uintptr_t)&player, &got) != KERN_SUCCESS || !player) return -1;
    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)(player + 0x68), 4, (mach_vm_address_t)(uintptr_t)&n, &got) != KERN_SUCCESS) return -1;
    return n;
}
static void destroy(void *obj) {
    pthread_rwlock_wrlock(&g_signal);   /* no signal of this decoder is in flight or fires later */
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    pthread_rwlock_unlock(&g_signal);
    if (!m) return;
    if (player_trace()) LOG("decoder %p destroyed after %llu frames (player state %d)", obj, (unsigned long long)m->frames, player_state(obj));
    else LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12 && !(m->mode == MODE_TEXTURE && m->format == FORMAT_TEXTURE)) { LOG("【红】output format %d not implemented on the host (NV12 = 4, or 3 in texture mode)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    revoke_events(m); m->events = events;
    if (events && player_trace()) LOG("decoder %p client events %p: %p %p %p %p", obj, events, ((void **)events)[0], ((void **)events)[1], ((void **)events)[2], ((void **)events)[3]);
    return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    /* The library signals the first "input available" later, from its own thread. Metroid Dread links the new decoder's
       wait holders on another thread after Start returns; a signal from inside Start reached a holder not linked yet
       (nn::os::SignalEvent, null multi-wait). It is delivered at the next present (movie_host_tick) instead. */
    m->started = 1; m->start_pending = 1;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    revoke_events(m);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); if (player_trace()) LOG("  player state %d, tracks %d", player_state(obj), player_tracks(obj)); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    revoke_events(m);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && !m->eos_in && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) m->in_free[m->nin_free++] = index;   /* after end of stream: the buffer goes back, no new input is offered */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
/* ---- texture mode ---- */
void *nvn_slot_fn(const char *name);   /* graphics layer: an NVN entry point by name */
typedef struct { int x, y, z, w, h, d; } CopyRegion;   /* NVNcopyRegion */
enum { NVN_RGBA8 = 0x25, NVN_RGBX8_SRGB = 0x37, NVN_RGBA8_SRGB = 0x38, NVN_BGRA8 = 0x9A, NVN_ALL_GPU_COMMANDS_COMPLETE = 0 };
#define TEX_MAGIC ((uint32_t)'T' | (uint32_t)'E' << 8 | (uint32_t)'X' << 16)
/* NV12 -> 8-bit RGBA or BGRA. Coefficients in 1/65536: BT.709 or BT.601, limited (16-235 / 16-240) or full range. */
static void nv12_to_rgba(const Movie *m, const uint8_t *src, uint8_t *dst, int bgra) {
    int bt709 = m->cs == VPX_CS_BT_709 || (m->cs == VPX_CS_UNKNOWN && m->h >= 720);
    int ky = m->full_range ? 65536 : 76309, y0 = m->full_range ? 0 : 16;
    int kr, kgu, kgv, kb;
    if (bt709) { kr = m->full_range ? 103206 : 117489; kgu = m->full_range ? 12276 : 13975; kgv = m->full_range ? 30679 : 34925; kb = m->full_range ? 121609 : 138438; }
    else { kr = m->full_range ? 91881 : 104597; kgu = m->full_range ? 22553 : 25675; kgv = m->full_range ? 46802 : 53279; kb = m->full_range ? 116130 : 132201; }
    const uint8_t *uv = src + (size_t)m->w * m->h;
    for (int y = 0; y < m->h; y++) {
        const uint8_t *yr = src + (size_t)y * m->w, *c = uv + (size_t)(y / 2) * m->w; uint8_t *o = dst + (size_t)y * m->w * 4;
        for (int x = 0; x < m->w; x++) {
            int l = (yr[x] - y0) * ky, u = c[x & ~1] - 128, v = c[(x & ~1) + 1] - 128;
            int r = (l + kr * v + 32768) >> 16, g = (l - kgu * u - kgv * v + 32768) >> 16, b = (l + kb * u + 32768) >> 16;
            r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
            o[4 * x] = (uint8_t)(bgra ? b : r); o[4 * x + 1] = (uint8_t)g; o[4 * x + 2] = (uint8_t)(bgra ? r : b); o[4 * x + 3] = 255;
        }
    }
}
/* Copy output frame `index` into the game's texture (the Buffer's data is the NVNtexture object) and fence its sync. */
static int to_texture(Movie *m, int index, void *buf) {
    static void (*write_texels)(const void *, const void *, const CopyRegion *, const void *);
    static int (*get_format)(const void *), (*get_width)(const void *), (*get_height)(const void *);
    static void (*fence_sync)(void *, void *, int, int);
    if (!write_texels) {
        get_format = nvn_slot_fn("nvnTextureGetFormat"); get_width = nvn_slot_fn("nvnTextureGetWidth");
        get_height = nvn_slot_fn("nvnTextureGetHeight"); fence_sync = nvn_slot_fn("nvnQueueFenceSync");
        write_texels = nvn_slot_fn("nvnTextureWriteTexels");
    }
    const void *tex = G.buf_base(buf); void *sync = G.buf_nvn_sync(buf);
    if (!tex) { LOG("【红】texture mode: the output buffer holds no texture"); return ST_NULL; }
    uint32_t magic = 0; mach_vm_size_t got = 0;
    if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)(uintptr_t)tex, sizeof magic, (mach_vm_address_t)(uintptr_t)&magic, &got) != KERN_SUCCESS || magic != TEX_MAGIC) {
        LOG("【红】texture mode: buffer data %p (capacity %zu) is not an initialized NVN texture (first word %#x)", tex, G.buf_capacity(buf), magic);
        runtime_fail("movie decoder: texture mode buffer layout not understood");
    }
    int format = get_format(tex), w = get_width(tex), h = get_height(tex);
    static int said; if (!said++) LOG("texture mode: first frame into texture %dx%d format %#x, %s %s range", w, h, format,
        m->cs == VPX_CS_BT_709 || (m->cs == VPX_CS_UNKNOWN && m->h >= 720) ? "BT.709" : "BT.601", m->full_range ? "full" : "limited");
    /* Four 8-bit channels; the sRGB ones take the video's gamma-encoded bytes as they are (Metroid Dread: RGBX8_SRGB). */
    if (format != NVN_RGBA8 && format != NVN_RGBX8_SRGB && format != NVN_RGBA8_SRGB && format != NVN_BGRA8) {
        LOG("【红】texture mode: texture format %#x not implemented (RGBA8, RGBX8_SRGB, RGBA8_SRGB, BGRA8)", format); runtime_fail("movie decoder: texture format not implemented");
    }
    if (w != m->w || h != m->h) { LOG("【红】texture mode: texture %dx%d for a %dx%d movie", w, h, m->w, m->h); return ST_ERROR; }
    if (!m->rgba && !(m->rgba = malloc((size_t)m->w * m->h * 4))) runtime_fail("movie texture frame");
    nv12_to_rgba(m, m->out[index], m->rgba, format == NVN_BGRA8);
    CopyRegion r = {0, 0, 0, w, h, 1};
    write_texels(tex, NULL, &r, m->rgba);
    if (sync) fence_sync(NULL, sync, NVN_ALL_GPU_COMMANDS_COMPLETE, 0);
    return ST_OK;
}
static int h_release_output(void *obj, int index);
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (m->mode == MODE_TEXTURE) {   /* the library copies into the client's texture and releases the index */
        if (!buf) return ST_NULL;
        pthread_mutex_lock(&m->mu);
        int st = index >= 0 && index < OUT_BUFS && m->out_held[index] ? (m->out_bytes[index] ? to_texture(m, index, buf) : ST_OK) : ST_ERROR;
        pthread_mutex_unlock(&m->mu);
        return st == ST_OK ? h_release_output(obj, index) : st;
    }
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_EOW)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include "../third_party/d2r_gfx/gfx/nvn/nvn_obj.h"   /* tex_t: mode 2 hands the decoder the game's NVNtexture */
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, MODE_TEXTURE = 2, FORMAT_NV12_KEYED = 3, FORMAT_NV12 = 4, FLAG_EOS = 4 };
/* Echoes of Wisdom asks for mode 2 and output format 3. In mode 2 the Buffer given to GetOutputBuffer holds no pixels:
   its data pointer is the game's own NVNtexture (8 bytes of capacity; seen: 1920x1080, NVN format 0x38 RGBA8 sRGB,
   flags video-decode | image), and the Switch's video engine writes the frame into that texture as RGBA. The host
   converts the decoded frame (BT.709, limited range) and writes it with the graphics layer's WriteTexels path. The
   frame's MediaData still carries the NV12 keys the game reads (main+0x1897040). Mode 1 / format 4 stay as in TotK. */
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    uint8_t *rgba;                           /* mode 2: the frame converted for the game's texture */
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    free(m->rgba); m->rgba = NULL;
    /* No slot stays held over freed memory (as Kirby's movie_host.c, PR #819): the game's movie player can ask for a
       frame it acquired just before Stop from its other thread; that read now gets ST_ERROR instead of converting from
       a null frame (the intermittent crash in h_get_output when the intro movie stops, main+0x189714c). */
    memset(m->out_held, 0, sizeof m->out_held); memset(m->out_bytes, 0, sizeof m->out_bytes);
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || (mode != MODE_BUFFER && mode != MODE_TEXTURE)) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer or texture mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12 && m->format != FORMAT_NV12_KEYED) { LOG("【红】output format %d not implemented on the host (NV12 = 3, 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
void dm_nvn_write_texels(const NVNtexture *t, const NVNcopyRegion *r, const void *src);   /* hle_nvn.c */
void *objc_autoreleasePoolPush(void); void objc_autoreleasePoolPop(void *pool);   /* libobjc: the game's thread has no pool */
/* Packed NV12 -> RGBA8, BT.709 limited range (8-bit fixed point), into rgba (w * h * 4 bytes). */
static void nv12_to_rgba(const uint8_t *nv12, int w, int h, uint8_t *rgba) {
    const uint8_t *uv = nv12 + (size_t)w * h;
    for (int y = 0; y < h; y++) {
        const uint8_t *yr = nv12 + (size_t)y * w, *cr = uv + (size_t)(y >> 1) * w; uint8_t *o = rgba + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            int c = 298 * ((int)yr[x] - 16), u = (int)cr[x & ~1] - 128, v = (int)cr[(x & ~1) + 1] - 128;
            int r = (c + 459 * v + 128) >> 8, g = (c - 55 * u - 136 * v + 128) >> 8, b = (c + 541 * u + 128) >> 8;
            o[4 * x] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r); o[4 * x + 1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            o[4 * x + 2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b); o[4 * x + 3] = 255;
        }
    }
}
/* Mode 2: the buffer's data is an RGBA8 NVNtexture of the frame's size. */
static int texture_output(Movie *m, int index, uint8_t *dst, size_t capacity) {
    if (capacity != 8 || !dst) return 0;
    const tex_t *t = (const tex_t *)dst;
    if (t->magic != MAGIC('T', 'E', 'X', 0)) return 0;
    if ((t->d.format != NVN_FORMAT_RGBA8 && t->d.format != NVN_FORMAT_RGBA8_SRGB) || t->d.width != (uint32_t)m->w || t->d.height != (uint32_t)m->h) {
        static int said; if (!said++) LOG("【红】mode-2 output texture format %#x %ux%u for a %dx%d movie: not written", t->d.format, t->d.width, t->d.height, m->w, m->h);
        return 1;
    }
    if (!m->rgba && !(m->rgba = malloc((size_t)m->w * m->h * 4))) runtime_fail("movie RGBA frame");
    nv12_to_rgba(m->out[index], m->w, m->h, m->rgba);
    NVNcopyRegion r = {0, 0, 0, m->w, m->h, 1};
    /* The upload makes autoreleased Metal objects (a staging buffer, a command buffer) on the game's thread, which has no
       autorelease pool: without one each frame's ~16 MB stayed allocated until the GPU budget guard stopped the game. */
    void *pool = objc_autoreleasePoolPush();
    dm_nvn_write_texels((const NVNtexture *)t, &r, m->rgba);
    objc_autoreleasePoolPop(pool);
    static int said; if (!said++) LOG("mode 2: frames written into the game's texture (serial %llu, %dx%d RGBA)", (unsigned long long)t->serial, m->w, m->h);
    return 1;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (texture_output(m, index, dst, G.buf_capacity(buf))) { G.buf_set_range(buf, 0, 8); st = ST_OK; }
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else {
            LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
        }
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_XCX)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
int movie_host_playing(void) { return 0; }
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

int movie_host_playing(void) {
    int active = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); active |= m->started; pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    return active;
}

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#else
#if defined(GAME_ACNH)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   H.264 (Super Mario Odyssey: the 44 .mp4 play guide movies in MovieData, High profile with B-frames, 480x544 at 30 fps)
   goes through the same entries as decoder type 1: VideoToolbox decodes each input (Annex B or length-prefixed NAL units;
   SPS and PPS are taken wherever they appear and build the session), writes NV12 directly, and a reorder buffer of
   AVC_REORDER frames hands them over in presentation order, as MediaCodec does; end of stream flushes it. */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#if __has_include(<vorbis/codec.h>)
#include <vorbis/codec.h>
#define HAVE_VORBIS 1
#else
#define HAVE_VORBIS 0
#endif
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16, IN_MAX = 16, OUT_MAX = 8 };
/* Vorbis (Super Smash Bros. Ultimate's movie sound): the buffers the library's audio decoder has, recorded 23.10. with
   TOTK_MOVIE_TRACE: 14 inputs of 32 KiB, 4 outputs; the game copies each output into its own 8 KiB buffer. */
enum { AUD_IN_BUFS = 14, AUD_IN_CAP = 32 << 10, AUD_OUT_BUFS = 4, AUD_OUT_CAP = 8 << 10 };
enum { TYPE_AVC = 1, TYPE_VORBIS = 5, MODE_BUFFER = 1, FORMAT_PCM16 = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_REORDER = 4, AVC_HOLD = 16, AVC_PARAM = 256 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int n_in, n_out, in_cap, out_cap;        /* this decoder's buffers (video: IN_BUFS x IN_CAP, OUT_BUFS frames; Vorbis: AUD_*) */
    uint8_t *in[IN_MAX]; int in_free[IN_MAX], nin_free;
    Pending pending[IN_MAX]; int npending;
    uint8_t *out[OUT_MAX]; int out_bytes[OUT_MAX], out_held[OUT_MAX];
    Ready ready[OUT_MAX]; int nready;
    Ready decoded[OUT_MAX]; int ndecoded;   /* paced: decoded, not due yet */
    int vorbis, channels, rate, bitrate;     /* Vorbis (decoder type 5): 16-bit PCM out, not paced */
    int64_t anchor; uint64_t pcm_frames, packets;   /* time of the first output frame, frames handed out since */
#if HAVE_VORBIS
    vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; int vorbis_hdr, vorbis_live;
#endif
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
    int avc;                                 /* H.264 through VideoToolbox (decoder type 1) instead of VP8 / VP9 */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vt_fmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; int nsps, npps;
    struct { uint8_t *nv12; int64_t time; } held[AVC_HOLD]; int nheld;   /* decoded, waiting for presentation order */
    uint8_t *scratch; size_t scratch_cap;    /* one access unit as 4-byte length-prefixed NAL units */
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
/* Breath of the Wild: off by default. The frame pacing holds that game at 30 fps while a movie plays (game_patches_botw.c
   runtime_game_fps_limit), so it takes every frame at the movie's rate as on the console; dropping late frames left the
   first tower's cutscene on a black screen after its last frame, the decoder never stopped (2026-10-20). */
/* Animal Crossing: New Horizons runs at 30 fps (like BOTW): off by default.
   Dropping late frames leaves cutscenes stuck on a black screen after the last frame. */
#define MOVIE_PACE_DEFAULT 0
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = e ? strcmp(e, "0") != 0 : MOVIE_PACE_DEFAULT; } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < m->n_out; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on() && !m->vorbis) {   /* sound is consumed as the game's mixer needs it */ m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 through VideoToolbox ---- */
typedef struct { const uint8_t *p; int n; } Nal;
/* The NAL units of one input: Annex B (start codes) or 4-byte length prefixes; -1 when the lengths do not add up. */
static int split_nals(const uint8_t *d, int n, Nal *out, int max) {
    int k = 0;
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1))) {
        int start = -1;
        for (int i = 0; i + 3 <= n;) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                if (start >= 0 && k < max) { int end = i; while (end > start && !d[end - 1]) end--; out[k++] = (Nal){d + start, end - start}; }
                i += 3; start = i; continue;
            }
            i++;
        }
        if (start >= 0 && start < n && k < max) out[k++] = (Nal){d + start, n - start};
        return k;
    }
    for (int i = 0; i + 4 <= n && k < max;) {
        uint32_t len = (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3]; i += 4;
        if (!len || len > (uint32_t)(n - i)) return -1;
        out[k++] = (Nal){d + i, (int)len}; i += (int)len;
    }
    return k;
}
static void avc_close(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vt_fmt) { CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    for (int i = 0; i < m->nheld; i++) free(m->held[i].nv12);
    m->nheld = 0;
}
/* VideoToolbox output (synchronous: inside VTDecompressionSessionDecodeFrame, under the decoder's lock): copy the NV12
   planes into a held frame. */
static void avc_output(void *ref, void *frame, OSStatus st, VTDecodeInfoFlags info, CVImageBufferRef img, CMTime pts, CMTime dur) {
    Movie *m = ref; (void)frame; (void)info; (void)dur;
    if (st != noErr || !img) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 decode error %d", (int)st); return; }
    if (m->nheld == AVC_HOLD) runtime_fail("movie decoder: H.264 reorder buffer full");
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferGetPlaneCount(img) != 2) {
        LOG("【红】H.264 frame %zux%zu with %zu planes for the configured %dx%d NV12", CVPixelBufferGetWidth(img), CVPixelBufferGetHeight(img), CVPixelBufferGetPlaneCount(img), m->w, m->h);
        runtime_fail("movie decoder: unexpected H.264 frame layout");
    }
    uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(img, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(img, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(img, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(img, 1);
    for (int r = 0; r < m->h; r++) memcpy(f + (size_t)r * m->w, y + r * ys, (size_t)m->w);
    for (int r = 0; r < m->h / 2; r++) memcpy(f + (size_t)m->w * m->h + (size_t)r * m->w, uv + r * uvs, (size_t)m->w);
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
}
static int avc_session(Movie *m) {
    if (m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    const uint8_t *sets[2] = {m->sps, m->pps}; size_t sizes[2] = {(size_t)m->nsps, (size_t)m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vt_fmt);
    if (st) { LOG("【红】H.264 parameter sets rejected: %d", (int)st); runtime_fail("movie decoder: H.264 parameter sets"); }
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int pf = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionarySetValue(attrs, kCVPixelBufferPixelFormatTypeKey, n); CFRelease(n);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(NULL, m->vt_fmt, NULL, attrs, &cb, &m->vt); CFRelease(attrs);
    if (st) { LOG("【红】VideoToolbox H.264 session: %d", (int)st); runtime_fail("movie decoder: VideoToolbox H.264 session"); }
    LOG("VideoToolbox H.264 session for %dx%d", m->w, m->h);
    return 1;
}
/* An SPS (7) or PPS (8) NAL unit replaces the kept one; returns 1 when it changed. */
static int avc_param(Movie *m, const uint8_t *p, int n) {
    int type = p[0] & 31; uint8_t *dst = type == 7 ? m->sps : m->pps; int *len = type == 7 ? &m->nsps : &m->npps;
    if (n > AVC_PARAM) runtime_fail("movie decoder: H.264 parameter set too large");
    if (*len == n && !memcmp(dst, p, (size_t)n)) return 0;
    memcpy(dst, p, (size_t)n); *len = n; return 1;
}
/* The format's codec-specific data: csd-0 / csd-1 as MediaCodec has them (Annex B parameter sets), or the MP4 avcC record
   (version 1, then SPS and PPS each with a 16-bit length) the movie library keeps under "avcc". Super Mario Odyssey's
   movies carry their SPS and PPS only there (avcc, 61 bytes; the first input is an IDR slice without them). */
static void avc_codec_data(Movie *m, const void *format) {
    static bool (*find_buffer)(const void *, const char *, void **); static void *(*buffer_data)(const void *); static size_t (*buffer_size)(const void *);
    if (!find_buffer) {
        need_symbol((void **)&buffer_data, "_ZNK5movie6Buffer4DataEv"); need_symbol((void **)&buffer_size, "_ZNK5movie6Buffer4SizeEv");
        need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
    }
    static const char *const keys[] = {"csd-0", "csd-1", "csd-2", "avcc", "avcC"};   /* the movie library's own key names */
    for (int k = 0; k < 5; k++) {
        void *buf = NULL; if (!find_buffer(format, keys[k], &buf) || !buf) continue;
        const uint8_t *d = buffer_data(buf); int n = (int)buffer_size(buf); if (!d || n <= 0) continue;
        if (n > 7 && d[0] == 1) {   /* avcC */
            int at = 5, count = d[at++] & 31;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < count && at + 2 <= n; i++) { int len = d[at] << 8 | d[at + 1]; at += 2; if (len <= 0 || at + len > n) break; avc_param(m, d + at, len); at += len; }
                if (!pass && at < n) count = d[at++];
            }
        } else {
            Nal nals[8]; int c = split_nals(d, n, nals, 8);
            for (int i = 0; i < c; i++) if ((nals[i].p[0] & 31) == 7 || (nals[i].p[0] & 31) == 8) avc_param(m, nals[i].p, nals[i].n);
        }
    }
    LOG("H.264 parameter sets from the format: SPS %d bytes, PPS %d bytes", m->nsps, m->npps);
}
/* One input: parameter sets update the session, the other NAL units (access unit delimiters dropped) are one sample. */
static void avc_decode(Movie *m, const uint8_t *d, int n, int64_t time) {
    Nal nals[128]; int k = split_nals(d, n, nals, 128);
    if (k < 0) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 input of %d bytes is neither Annex B nor length-prefixed", n); return; }
    size_t bytes = 0; int changed = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31;
        if (type == 7 || type == 8) changed |= avc_param(m, nals[i].p, nals[i].n);
        else if (type != 9) bytes += 4 + (size_t)nals[i].n;
    }
    if (changed && m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    if (!bytes) return;
    if (!avc_session(m)) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 slice before its SPS and PPS"); return; }
    if (m->scratch_cap < bytes) { free(m->scratch); m->scratch = malloc(bytes); m->scratch_cap = bytes; if (!m->scratch) runtime_fail("movie H.264 sample buffer"); }
    size_t at = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31; if (type == 7 || type == 8 || type == 9) continue;
        uint32_t len = (uint32_t)nals[i].n; uint8_t *o = m->scratch + at;
        o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
        memcpy(o + 4, nals[i].p, len); at += 4 + len;
    }
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    CMSampleTimingInfo timing = {.duration = kCMTimeInvalid, .presentationTimeStamp = CMTimeMake(time, 1000000), .decodeTimeStamp = kCMTimeInvalid};
    if (CMBlockBufferCreateWithMemoryBlock(NULL, m->scratch, bytes, kCFAllocatorNull, NULL, 0, bytes, 0, &block) ||
        CMSampleBufferCreateReady(NULL, block, m->vt_fmt, 1, 1, &timing, 1, &bytes, &sample)) runtime_fail("movie decoder: H.264 sample buffer");
    VTDecodeInfoFlags info = 0;
    OSStatus st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, &info);
    CFRelease(sample); CFRelease(block);
    if (st) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】VideoToolbox DecodeFrame: %d at %lld us", (int)st, (long long)time); }
}
/* Hand held frames over in presentation order: all of them at end of stream, else those beyond the reorder depth. */
static void avc_emit(Movie *m, Signals *s, int all) {
    while (m->nheld > (all ? 0 : AVC_REORDER)) {
        int best = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[best].time) best = i;
        int slot = free_out(m); if (slot < 0) return;
        memcpy(m->out[slot], m->held[best].nv12, (size_t)frame_bytes(m)); free(m->held[best].nv12);
        int64_t time = m->held[best].time; m->held[best] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        push_ready(m, s, slot, 0, time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = eos ? m->nheld + (p->size > 0) + 1 : p->size > 0;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); avc_decode(m, m->in[p->index] + p->offset, p->size, p->time); m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    avc_emit(m, s, 0);
    if (eos) {
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_emit(m, s, 1);
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* ---- Vorbis (decoder type 5) with libvorbis ----
   Super Smash Bros. Ultimate's movies carry a Vorbis track. The library decodes it with Android's MediaCodec, which ran
   for ~19 s and then never answered the game's Flush (23.10.: the main thread waited in MediaCodec::flush; other runs
   ran its allocator dry in MatroskaSource::readBlock). Its behaviour, recorded with TOTK_MOVIE_TRACE, is rebuilt here:
   Configure gets the identification header as csd-0 and the setup header as csd-1 (the comment header is not passed);
   every input is one Vorbis packet with its time; every packet's samples come out as interleaved 16-bit PCM in one output
   (2 channels x 1024 frames = 4096 bytes for the long blocks), timed from the first output frame on (the first packet
   only primes the overlap and gives none); the output format is audio/raw with the channel count and rate. */
#if HAVE_VORBIS
static void vorbis_close(Movie *m) {
    if (m->vorbis_live) { vorbis_block_clear(&m->vb); vorbis_dsp_clear(&m->vd); m->vorbis_live = 0; }
    if (m->vorbis_hdr) { vorbis_comment_clear(&m->vc); vorbis_info_clear(&m->vi); m->vorbis_hdr = 0; }
}
static int md_buffer(void *md, const char *key, const uint8_t **data, size_t *size) {
    static int (*find_buffer)(void *, const char *, void **); static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_buffer) { need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                        need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    void *b = NULL; if (!find_buffer(md, key, &b) || !b) return 0;
    const uint8_t *base = G.buf_base(b); if (!base) return 0;
    *data = base + buf_offset(b); *size = buf_size(b); return *size > 0;
}
static int vorbis_configure(Movie *m, void *md) {
    const uint8_t *id, *setup; size_t nid, nsetup;
    if (!md_buffer(md, "csd-0", &id, &nid) || !md_buffer(md, "csd-1", &setup, &nsetup)) { LOG("【红】Vorbis configure without csd-0 / csd-1"); return 0; }
    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};   /* empty vendor, no comments, framing bit */
    vorbis_info_init(&m->vi); vorbis_comment_init(&m->vc); m->vorbis_hdr = 1;
    ogg_packet op = {.packet = (unsigned char *)id, .bytes = (long)nid, .b_o_s = 1, .packetno = 0};
    int r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op);
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)comment, .bytes = sizeof comment, .packetno = 1}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (!r) { op = (ogg_packet){.packet = (unsigned char *)setup, .bytes = (long)nsetup, .packetno = 2}; r = vorbis_synthesis_headerin(&m->vi, &m->vc, &op); }
    if (r) { LOG("【红】Vorbis headers rejected (%d): identification %zu bytes, setup %zu bytes", r, nid, nsetup); return 0; }
    if (m->vi.channels != m->channels || m->vi.rate != m->rate || m->vi.channels < 1 || m->vi.channels > 8) {
        LOG("【红】Vorbis stream %d ch %ld Hz, the track says %d ch %d Hz", m->vi.channels, m->vi.rate, m->channels, m->rate); return 0;
    }
    if (vorbis_synthesis_init(&m->vd, &m->vi) || vorbis_block_init(&m->vd, &m->vb)) { LOG("【红】Vorbis decoder initialisation failed"); return 0; }
    m->vorbis_live = 1; m->packets = 0;
    return 1;
}
static int vorbis_decode_one(Movie *m, Signals *s, const Pending *p) {
    int per = m->out_cap / (2 * m->channels), most = (int)(vorbis_info_blocksize(&m->vi, 1) / 2);
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = (p->size > 0 ? (most + per - 1) / per : 0) + eos;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        ogg_packet op = {.packet = m->in[p->index] + p->offset, .bytes = p->size, .packetno = 3 + (int64_t)m->packets++, .granulepos = -1};
        int r = vorbis_synthesis(&m->vb, &op);
        if (!r) r = vorbis_synthesis_blockin(&m->vd, &m->vb);
        if (r) { m->errors++; if (m->errors <= 4) LOG("【红】Vorbis packet of %d bytes at %lld us rejected (%d)", p->size, (long long)p->time, r); }
        float **pcm; int n;
        while ((n = vorbis_synthesis_pcmout(&m->vd, &pcm)) > 0) {
            if (m->anchor < 0) m->anchor = p->time;
            for (int done = 0; done < n;) {
                int k = n - done < per ? n - done : per, slot = free_out(m);
                if (slot < 0) runtime_fail("movie decoder: Vorbis output slots counted wrong");
                int16_t *o = (int16_t *)m->out[slot];
                for (int f = 0; f < k; f++) for (int c = 0; c < m->channels; c++) {
                    float v = pcm[c][done + f] * 32768.0f;
                    o[f * m->channels + c] = (int16_t)(v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int)lrintf(v));
                }
                if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
                push_ready(m, s, slot, 0, m->anchor + (int64_t)(m->pcm_frames * 1000000ULL / (uint64_t)m->rate), k * m->channels * 2);
                m->pcm_frames += (uint64_t)k; done += k;
            }
            vorbis_synthesis_read(&m->vd, n);
        }
        m->frames++; m->decode_ns += now_ns() - t0;
        if (m->frames % 3000 == 0) LOG("Vorbis: %llu packets, %llu frames (%.1f s), %.3f ms per packet", (unsigned long long)m->frames, (unsigned long long)m->pcm_frames, m->pcm_frames / (double)m->rate, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (eos) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("Vorbis end of stream after %llu packets, %.1f s of sound, %llu errors", (unsigned long long)m->frames, m->pcm_frames / (double)m->rate, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
#else
static void vorbis_close(Movie *m) { (void)m; }
#endif

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    if (m->avc) return avc_decode_one(m, s, p);
#if HAVE_VORBIS
    if (m->vorbis) return vorbis_decode_one(m, s, p);
#endif
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_close(m); m->nsps = m->npps = 0; free(m->scratch); m->scratch = NULL; m->scratch_cap = 0;
    vorbis_close(m);
    for (int i = 0; i < IN_MAX; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_MAX; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < m->n_in; i++) m->in_free[m->nin_free++] = i;
    m->anchor = -1; m->pcm_frames = 0;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- TOTK_MOVIE_TRACE=1 (diagnostics): the calls the game makes on decoders left to the library, with arguments, results,
   the keys of every MediaData passed in or out and the size and first bytes of every buffer, to rebuild a decoder type on
   the host from what the library really does (Super Smash Bros. Ultimate's Vorbis track, decoder type 5). ---- */
static void *g_traced[MAX_MOVIES]; static int g_traced_type[MAX_MOVIES];
static int trace_on(void) { static int v = -1; if (v < 0) v = getenv("TOTK_MOVIE_TRACE") != NULL; return v; }
static int traced(const void *obj) { if (!trace_on()) return 0; for (int i = 0; i < MAX_MOVIES; i++) if (g_traced[i] == obj) return g_traced_type[i]; return 0; }
static void trace_md(const char *what, void *md) {
    if (!md) { LOG("[trace] %s: (null)", what); return; }
    static int (*find_int64)(void *, const char *, int64_t *), (*find_buffer)(void *, const char *, void **);
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!find_int64) { need_symbol((void **)&find_int64, "_ZNK5movie9MediaData9FindInt64EPKcPl"); need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
                       need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    static const char *const keys[] = {"mime", "channel-count", "sample-rate", "durationUs", "max-input-size", "pcm-encoding", "bitrate", "bit-rate",
        "csd-0", "csd-1", "csd-2", "channel-mask", "encoder-delay", "encoder-padding", "is-adts", "aac-profile", "frame-size", "max-output-size",
        "output-buffer-size", "buffer-size", "num-buffers", "time-us", "timeUs", "is-sync-frame", "track-id", "language"};
    char line[2048]; size_t o = 0;
    for (size_t k = 0; k < sizeof keys / sizeof *keys && o < sizeof line - 128; k++) {
        const char *s = NULL; int i32 = 0; int64_t i64 = 0; void *b = NULL;
        if (G.md_find_string(md, keys[k], &s) && s) o += (size_t)snprintf(line + o, sizeof line - o, " %s=\"%s\"", keys[k], s);
        else if (G.md_find_int32(md, keys[k], &i32)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%d", keys[k], i32);
        else if (find_int64(md, keys[k], &i64)) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%lld", keys[k], (long long)i64);
        else if (find_buffer(md, keys[k], &b) && b) {
            const uint8_t *p = G.buf_base(b); size_t n = buf_size(b), off = buf_offset(b);
            o += (size_t)snprintf(line + o, sizeof line - o, " %s=buf[%zu@%zu:", keys[k], n, off);
            for (size_t j = 0; p && j < n && j < 12 && o < sizeof line - 8; j++) o += (size_t)snprintf(line + o, sizeof line - o, "%02x", p[off + j]);
            o += (size_t)snprintf(line + o, sizeof line - o, "]");
        }
    }
    line[o] = 0; LOG("[trace] %s:%s", what, line);
}
static void trace_buf(const char *what, void *buf) {
    static size_t (*buf_size)(void *), (*buf_offset)(void *);
    if (!buf_size) { need_symbol((void **)&buf_size, "_ZNK5movie6Buffer4SizeEv"); need_symbol((void **)&buf_offset, "_ZNK5movie6Buffer6OffsetEv"); }
    if (!buf) { LOG("[trace] %s: buffer (null)", what); return; }
    const uint8_t *p = G.buf_base(buf); size_t n = buf_size(buf), off = buf_offset(buf), cap = G.buf_capacity(buf);
    char hex[80]; size_t o = 0; for (size_t j = 0; p && j < n && j < 16; j++) o += (size_t)snprintf(hex + o, sizeof hex - o, "%02x", p[off + j]); hex[o] = 0;
    LOG("[trace] %s: size %zu offset %zu capacity %zu base %p head %s", what, n, off, cap, (const void *)p, hex);
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    static int vorbis_off = -1; if (vorbis_off < 0) { const char *e = getenv("TOTK_MOVIE_VORBIS"); vorbis_off = e && !strcmp(e, "0"); }   /* 0: the library's Vorbis (A/B) */
    int host_vorbis = HAVE_VORBIS && !vorbis_off && type == TYPE_VORBIS && format == FORMAT_PCM16;
    if ((!movie_is_vpx(type) && type != TYPE_AVC && !host_vorbis) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (VP8, VP9, H.264 and Vorbis to 16-bit PCM in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority);
        if (trace_on()) { pthread_mutex_lock(&g_lock); for (int i = 0; i < MAX_MOVIES; i++) if (!g_traced[i] || g_traced[i] == obj) { g_traced[i] = obj; g_traced_type[i] = type; break; } pthread_mutex_unlock(&g_lock);
                          LOG("[trace] %p ctor type %d format %d mode %d priority %d", obj, type, format, mode, priority); }
        return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->avc = type == TYPE_AVC; m->vorbis = type == TYPE_VORBIS; m->anchor = -1; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (m->avc) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
#if HAVE_VORBIS
    else if (m->vorbis) LOG("Vorbis decoder %p on the host (%s), 16-bit PCM", obj, vorbis_version_string());
#endif
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) trace_md("configure in", format); int r = ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format); if (traced(obj)) LOG("[trace] %p configure -> %#x", obj, r); return r; }
    if (!format) return ST_NULL;
#if HAVE_VORBIS
    if (m->vorbis) {
        const char *mime = NULL; int ch = 0, rate = 0, br = 0;
        G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate); G.md_find_int32(format, "bit-rate", &br);
        if (!mime || strcmp(mime, "audio/vorbis") || ch < 1 || ch > 8 || rate < 8000 || rate > 192000) {
            LOG("【红】configure: mime %s %d ch %d Hz not supported", mime ? mime : "(none)", ch, rate); return ST_UNSUPPORTED;
        }
        pthread_mutex_lock(&m->mu);
        release_codec(m); m->channels = ch; m->rate = rate; m->bitrate = br;
        if (!vorbis_configure(m, format)) { release_codec(m); pthread_mutex_unlock(&m->mu); return ST_UNSUPPORTED; }
        m->n_in = AUD_IN_BUFS; m->in_cap = AUD_IN_CAP; m->n_out = AUD_OUT_BUFS; m->out_cap = AUD_OUT_CAP;
        for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
        for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
        reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
        pthread_mutex_unlock(&m->mu);
        LOG("configured Vorbis %d ch %d Hz (blocks %d / %d), %d input buffers of %d KiB, %d outputs of %d bytes", ch, rate,
            vorbis_info_blocksize(&m->vi, 0), vorbis_info_blocksize(&m->vi, 1), m->n_in, m->in_cap >> 10, m->n_out, m->out_cap);
        return ST_OK;
    }
#endif
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, m->avc ? "video/avc" : movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->avc) avc_codec_data(m, format);   /* the session is made at the first slice (avc_session) */
    else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    m->n_in = IN_BUFS; m->in_cap = IN_CAP; m->n_out = OUT_BUFS; m->out_cap = frame_bytes(m);
    for (int i = 0; i < m->n_in; i++) if (!(m->in[i] = malloc((size_t)m->in_cap))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->n_out; i++) if (!(m->out[i] = malloc((size_t)m->out_cap))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->avc ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj);
    if (!m) { if (traced(obj)) LOG("[trace] %p register events %p", obj, events); return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events); }
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    if (m->vorbis) {   /* what the library's Vorbis decoder reports (recorded): mime, channels, rate, the track's bit rate */
        G.md_set_string(md, "mime", "audio/raw"); G.md_set_int32(md, "channel-count", m->channels);
        G.md_set_int32(md, "sample-rate", m->rate); G.md_set_int32(md, "bit-rate", m->bitrate); return;
    }
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md); if (traced(obj)) { LOG("[trace] %p output format -> %#x", obj, r); trace_md("output format", md); } return r; }
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p start ...", obj); int r = ((int_fn)G.orig[MOVIE_START])(obj); if (t) LOG("[trace] %p start -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p stop ...", obj); int r = ((int_fn)G.orig[MOVIE_STOP])(obj); if (t) LOG("[trace] %p stop -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p reset ...", obj); int r = ((int_fn)G.orig[MOVIE_RESET])(obj); if (t) LOG("[trace] %p reset -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj);
    if (!m) { int t = traced(obj); uint64_t t0 = now_ns(); if (t) LOG("[trace] %p flush ...", obj); int r = ((int_fn)G.orig[MOVIE_FLUSH])(obj); if (t) LOG("[trace] %p flush -> %#x after %.1f ms", obj, r, (now_ns() - t0) / 1e6); return r; }
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->avc) { avc_close(m); reset_queues(m); }   /* the parameter sets stay for the next key frame */
#if HAVE_VORBIS
    else if (m->configured && m->vorbis) { LOG("Vorbis flush after %llu packets, %.1f s of sound", (unsigned long long)m->packets, m->pcm_frames / (double)m->rate); vorbis_synthesis_restart(&m->vd); reset_queues(m); }
#endif
    else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p acquire input #%u -> %#x index %d remaining %d", obj, n, r, index ? *index : -9, remaining ? *remaining : -9); return r; }
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf); static unsigned n; if (traced(obj) && ++n <= 8) { LOG("[trace] %p get input %d -> %#x", obj, index, r); trace_buf("input buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    if (index < 0 || index >= m->n_in || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, m->in_cap); G.buf_set_data(buf, m->in[index], (size_t)m->in_cap);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj);
    if (!m) { int r = ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0 || flags)) LOG("[trace] %p send input #%u index %d offset %d size %d time %lld flags %#x -> %#x", obj, n, index, offset, size, (long long)time, flags, r); return r; }
    if (index < 0 || index >= m->n_in || offset < 0 || size < 0 || (int64_t)offset + size > m->in_cap) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj);
    if (!m) { int r = ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining); static unsigned n; if (traced(obj) && r == 0 && (++n <= 40 || n % 500 == 0 || (flags && *flags))) LOG("[trace] %p acquire output #%u -> index %d time %lld flags %#x remaining %d", obj, n, *index, (long long)*time, *flags, *remaining); return r; }
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); } return r; }
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj);
    if (!m) { int r = ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count); if (traced(obj)) LOG("[trace] %p output size -> %#x size %d count %d", obj, r, size ? *size : -9, count ? *count : -9); return r; }
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? m->out_cap : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj);
    if (!m) { int r = ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index); static unsigned n; if (traced(obj) && (++n <= 30 || n % 500 == 0)) LOG("[trace] %p release output %d #%u -> %#x", obj, index, n, r); return r; }
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->n_out && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md); static unsigned n; if (traced(obj) && ++n <= 6) { LOG("[trace] %p output buffer format %d -> %#x", obj, index, r); trace_md("output buffer format", md); } return r; }
    if (!md) return ST_NULL;
    if (index < 0 || index >= m->n_out || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj);
    if (!m) { int r = ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md); static unsigned n; if (traced(obj) && (++n <= 40 || n % 500 == 0)) { LOG("[trace] %p get output+format %d #%u -> %#x", obj, index, n, r); trace_buf("output buffer", buf); if (n <= 4) trace_md("output buffer format", md); } return r; }
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_KIRBY)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   Odyssey (2026-10-22): its 44 movies (the .mp4 files in MovieData, 41 with an AAC track: the PlayGuide clips Cappy shows, the world postcards) are H.264
   (Baseline / Main / High, 480x272 to 640x360, 4-byte NAL lengths, most with B-frames). The game asks for decoder
   type 1 ("video/avc"), which aborted in NvMMLiteOpenBlock -> NvRmChannelOpen -> NvOsDrvOpen right after the skipped
   intro. Type 1 in buffer mode runs here on VideoToolbox: SPS / PPS come from the format's csd-0 / csd-1 or from the
   stream, samples may be Annex B or length-prefixed, and decoded pictures wait in `held` until they can leave in
   presentation order (AVC_REORDER pictures behind, all at end of stream).
   Kirby (2026-10-28): the opening movie (mov/EventMovie, 1920x1080 VP9) carries a Vorbis track. The game builds a second
   decoder for it, type 5 with output format 1 (interleaved PCM16), which went to the library, failed there, and the movie
   player waited for sound that never came: a black screen without sound until + skipped it. Vorbis runs here with
   stb_vorbis, as nxnative's hle_movie.c does it (seedds/nxnative, where the same movie plays): csd-0 / csd-1 are the
   identification and setup headers, and each raw WebM packet goes in as an Ogg page of its own. Audio outputs are not
   paced (the player follows its own audio clock) and there are AUDIO_OUTS of them: a movie player takes every output it
   is offered, and with as few audio outputs as video ones its extractor stops at a full audio track. */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#include <VideoToolbox/VideoToolbox.h>
/* Vorbis (the movies' sound tracks): stb_vorbis built into this file, push-data API only, floats out */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PULLDATA_API
#define STB_VORBIS_NO_INTEGER_CONVERSION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "../third_party/stb_vorbis/stb_vorbis.c"
#pragma clang diagnostic pop
#undef L
#undef C
#undef R

enum { IN_BUFS = 4, IN_CAP = 2 << 20, VIDEO_OUTS = 8, AUDIO_OUTS = 64, OUT_BUFS = AUDIO_OUTS, MAX_MOVIES = 16 };
enum { TYPE_AVC = 1, TYPE_VORBIS = 5, MODE_BUFFER = 1, FORMAT_PCM16 = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { PCM_CAP = 8192 * 8 * 2 };   /* bytes per audio output: a Vorbis packet gives at most 4096 samples per channel, 8 channels at most */
enum { AVC_HELD = 24, AVC_REORDER = 4, AVC_PARAM = 512 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; int decoded; } Pending;   /* decoded: AVC input already sent to VideoToolbox */
typedef struct { CVPixelBufferRef px; int64_t time; } Held;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int codec, nout;                     /* TYPE_AVC, TYPE_VORBIS or a type of movie_vpx.h; output slots in use (VIDEO_OUTS / AUDIO_OUTS) */
    uint8_t *vhdr[2]; int vhdr_n[2];     /* Vorbis: identification and setup headers (csd-0, csd-1) */
    stb_vorbis *vb; int ch, rate; uint32_t ogg_seq; int64_t ogg_gran;
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vfmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; size_t nsps, npps; int params_new;
    uint8_t *sample; size_t nsample, sample_cap;
    Held held[AVC_HELD]; int nheld;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        G.md_find_buffer = runtime_symbol("_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
        G.buf_data = runtime_symbol("_ZNK5movie6Buffer4DataEv"); G.buf_size = runtime_symbol("_ZNK5movie6Buffer4SizeEv");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

#define AUDIO(m) ((m)->codec == TYPE_VORBIS)
static int frame_bytes(const Movie *m) { return AUDIO(m) ? PCM_CAP : m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < m->nout; i++) if (!m->out_held[i]) return i; return -1; }
static int free_outs(const Movie *m) { int n = 0; for (int i = 0; i < m->nout; i++) n += !m->out_held[i]; return n; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on() && !AUDIO(m)) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 on VideoToolbox (Odyssey) ---- */
static void avc_drop_held(Movie *m) { for (int i = 0; i < m->nheld; i++) CVPixelBufferRelease(m->held[i].px); m->nheld = 0; }
static void avc_release(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    avc_drop_held(m); free(m->sample); m->sample = NULL; m->nsample = m->sample_cap = 0;
}
static void avc_param(uint8_t *dst, size_t *n, const uint8_t *nal, size_t len, int *changed) {
    if (len > AVC_PARAM || (len == *n && !memcmp(dst, nal, len))) return;
    memcpy(dst, nal, len); *n = len; *changed = 1;
}
/* One NAL unit: parameter sets are kept for the format description, delimiters dropped, the rest appended to the sample
   as a 4-byte big-endian length and the unit (the layout VideoToolbox's AVC format description expects). */
static void avc_nal(Movie *m, const uint8_t *nal, size_t len) {
    if (!len) return;
    int type = nal[0] & 0x1f;
    if (type == 7) { avc_param(m->sps, &m->nsps, nal, len, &m->params_new); return; }
    if (type == 8) { avc_param(m->pps, &m->npps, nal, len, &m->params_new); return; }
    if (type == 9) return;
    if (m->nsample + 4 + len > m->sample_cap) {
        size_t cap = (m->nsample + 4 + len) * 2; uint8_t *s = realloc(m->sample, cap);
        if (!s) runtime_fail("movie H.264 sample buffer"); m->sample = s; m->sample_cap = cap;
    }
    uint8_t *o = m->sample + m->nsample;
    o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
    memcpy(o + 4, nal, len); m->nsample += 4 + len;
}
/* Length-prefixed when 4-byte lengths chain exactly to the end, otherwise Annex B (start codes). */
static void avc_parse(Movie *m, const uint8_t *d, size_t n) {
    size_t off = 0;
    while (off + 4 <= n) {
        size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3];
        if (!len || len > n - off - 4 || d[off + 4] & 0x80) break;
        off += 4 + len;
    }
    if (off == n && n) {
        for (off = 0; off < n;) { size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3]; avc_nal(m, d + off + 4, len); off += 4 + len; }
        return;
    }
    size_t start = SIZE_MAX;
    for (size_t i = 0; i + 3 <= n; i++) {
        if (d[i] || d[i + 1] || d[i + 2] != 1) continue;
        if (start != SIZE_MAX) { size_t end = i; while (end > start && !d[end - 1]) end--; avc_nal(m, d + start, end - start); }
        start = i + 3; i += 2;
    }
    if (start != SIZE_MAX && start < n) avc_nal(m, d + start, n - start);
}
/* csd-0 / csd-1 as an Android extractor gives them (Annex B parameter sets), or an avcC record. */
static void avc_csd(Movie *m, const uint8_t *d, size_t n) {
    if (n > 7 && d[0] == 1) {
        size_t off = 6; int nsps = d[5] & 0x1f;
        for (int k = 0; k < 2; k++) {
            int count = k ? (off < n ? d[off++] : 0) : nsps;
            for (int i = 0; i < count && off + 2 <= n; i++) {
                size_t len = (size_t)d[off] << 8 | d[off + 1]; off += 2;
                if (len > n - off) return;
                avc_nal(m, d + off, len); off += len;
            }
        }
        return;
    }
    avc_parse(m, d, n);
}
static void avc_output(void *refcon, void *frame, OSStatus st, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime pts, CMTime dur) {
    (void)frame; (void)flags; (void)dur;
    Movie *m = refcon;
    if (st != noErr || !img) { if (++m->errors <= 4) LOG("【红】H.264 picture not decoded (VideoToolbox %d)", (int)st); return; }
    if (m->nheld == AVC_HELD) { if (++m->errors <= 4) LOG("【红】H.264 reorder queue full: picture dropped"); return; }
    m->held[m->nheld++] = (Held){CVPixelBufferRetain(img), pts.value};
}
static int avc_session(Movie *m) {
    if (!m->params_new && m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    const uint8_t *sets[2] = {m->sps, m->pps}; const size_t sizes[2] = {m->nsps, m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vfmt);
    if (st != noErr) { LOG("【红】H.264 parameter sets rejected by CoreMedia (%d)", (int)st); return 0; }
    int fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef pf = CFNumberCreate(NULL, kCFNumberIntType, &fmt);
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey}, *vals[] = {pf};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(kCFAllocatorDefault, m->vfmt, NULL, attrs, &cb, &m->vt);
    CFRelease(attrs); CFRelease(pf);
    if (st != noErr) { LOG("【红】VideoToolbox H.264 session not created (%d)", (int)st); m->vt = NULL; return 0; }
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(m->vfmt);
    LOG("VideoToolbox H.264 session %dx%d (configured %dx%d)", dim.width, dim.height, m->w, m->h);
    m->params_new = 0; return 1;
}
/* VideoToolbox NV12 picture -> packed NV12 at the configured size (rows / columns beyond the picture left black). */
static void px_to_nv12(CVPixelBufferRef px, uint8_t *dst, int w, int h) {
    CVPixelBufferLockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
    int pw = (int)CVPixelBufferGetWidthOfPlane(px, 0), ph = (int)CVPixelBufferGetHeightOfPlane(px, 0);
    int cw = pw < w ? pw : w, ch = ph < h ? ph : h;
    if (cw < w || ch < h) { memset(dst, 16, (size_t)w * h); memset(dst + (size_t)w * h, 128, (size_t)w * (h / 2)); }
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(px, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(px, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(px, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(px, 1);
    for (int r = 0; r < ch; r++) memcpy(dst + (size_t)r * w, y + r * ys, (size_t)cw);
    uint8_t *o = dst + (size_t)w * h;
    for (int r = 0; r < ch / 2; r++) memcpy(o + (size_t)r * w, uv + r * uvs, (size_t)(cw & ~1));
    CVPixelBufferUnlockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
}
/* Hand held pictures over in presentation order while more than `keep` are held and output slots are free. */
static void avc_emit(Movie *m, Signals *s, int keep) {
    while (m->nheld > keep) {
        int slot = free_out(m); if (slot < 0) return;
        int first = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[first].time) first = i;
        Held h = m->held[first]; m->held[first] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        px_to_nv12(h.px, m->out[slot], m->w, m->h); CVPixelBufferRelease(h.px);
        push_ready(m, s, slot, 0, h.time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, Pending *p) {
    if (p->size > 0 && !p->decoded) {
        if (m->nheld >= AVC_HELD - 4) return 0;   /* wait until the game takes pictures */
        uint64_t t0 = now_ns();
        m->nsample = 0; avc_parse(m, m->in[p->index] + p->offset, (size_t)p->size);
        if (m->nsample && avc_session(m)) {
            CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
            CMSampleTimingInfo timing = {kCMTimeInvalid, CMTimeMake(p->time, 1000000), kCMTimeInvalid};
            OSStatus st = CMBlockBufferCreateWithMemoryBlock(NULL, m->sample, m->nsample, kCFAllocatorNull, NULL, 0, m->nsample, 0, &block);
            if (st == noErr) st = CMSampleBufferCreateReady(NULL, block, m->vfmt, 1, 1, &timing, 1, &m->nsample, &sample);
            if (st == noErr) st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, NULL);
            if (st != noErr && ++m->errors <= 4) LOG("【红】H.264 decode of a %d-byte sample at %lld us failed (%d)", p->size, (long long)p->time, (int)st);
            if (sample) CFRelease(sample);
            if (block) CFRelease(block);
        } else if (m->nsample && ++m->errors <= 4) LOG("【红】H.264 sample at %lld us before its parameter sets: skipped", (long long)p->time);
        p->decoded = 1; m->decode_ns += now_ns() - t0;
    }
    int eos = p->flags & FLAG_EOS && !m->eos_in;
    if (eos && m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
    avc_emit(m, s, eos ? 0 : AVC_REORDER);
    if (eos) {
        int slot = free_out(m);
        if (m->nheld || slot < 0) return 0;   /* the rest leaves as the game releases output slots */
        m->eos_in = 1; push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* ---- Vorbis with stb_vorbis (Kirby's opening movie; after nxnative's hle_movie.c) ----
   stb_vorbis reads Ogg pages, the demuxer hands over raw packets: the three headers go in first (identification and setup
   from Configure, a comment header made up here: stb_vorbis only checks its type), then one page per packet. The page CRC
   is filled in, since stb_vorbis checks it when it resynchronises after an error. */
static uint32_t ogg_crc(const uint8_t *p, size_t n) {
    static uint32_t t[256]; if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t r = i << 24; for (int k = 0; k < 8; k++) r = r & 0x80000000u ? r << 1 ^ 0x04c11db7u : r << 1; t[i] = r; }
    uint32_t c = 0; for (size_t i = 0; i < n; i++) c = c << 8 ^ t[(c >> 24 ^ p[i]) & 0xff];
    return c;
}
static size_t ogg_page(Movie *m, uint8_t *out, const uint8_t *pkt, int n, int bos) {   /* out holds n + 27 + 255 bytes; n < 65025 */
    int seg = n / 255 + 1; uint8_t *h = out;
    memcpy(h, "OggS", 4); h[4] = 0; h[5] = bos ? 2 : 0;
    int64_t g = m->ogg_gran; memcpy(h + 6, &g, 8); uint32_t serial = 0x4b525659u; memcpy(h + 14, &serial, 4);
    uint32_t q = m->ogg_seq++; memcpy(h + 18, &q, 4); memset(h + 22, 0, 4); h[26] = (uint8_t)seg;
    for (int i = 0; i < seg - 1; i++) h[27 + i] = 255;
    h[27 + seg - 1] = (uint8_t)(n % 255);
    memcpy(h + 27 + seg, pkt, (size_t)n);
    size_t len = 27 + (size_t)seg + (size_t)n; uint32_t c = ogg_crc(out, len); memcpy(h + 22, &c, 4);
    return len;
}
static void vorbis_close(Movie *m) { if (m->vb) { stb_vorbis_close(m->vb); m->vb = NULL; } }
static int vorbis_open(Movie *m) {
    if (!m->vhdr[0] || !m->vhdr[1]) { LOG("【红】Vorbis decoder configured without headers (csd-0 / csd-1): the track stays silent"); return 0; }
    static const uint8_t comment[] = {3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1};
    size_t cap = (size_t)m->vhdr_n[0] + m->vhdr_n[1] + sizeof comment + 3 * (27 + 255); uint8_t *buf = malloc(cap);
    if (!buf) runtime_fail("movie Vorbis header pages");
    m->ogg_seq = 0; m->ogg_gran = 0;
    size_t n = ogg_page(m, buf, m->vhdr[0], m->vhdr_n[0], 1);
    n += ogg_page(m, buf + n, comment, sizeof comment, 0);
    n += ogg_page(m, buf + n, m->vhdr[1], m->vhdr_n[1], 0);
    int used = 0, err = 0; m->vb = stb_vorbis_open_pushdata(buf, (int)n, &used, &err, NULL); free(buf);
    if (!m->vb) { LOG("【红】Vorbis headers not decoded (stb_vorbis error %d): the track stays silent", err); return 0; }
    stb_vorbis_info in = stb_vorbis_get_info(m->vb); m->ch = in.channels; m->rate = (int)in.sample_rate;
    LOG("Vorbis decoder: %d channels %d Hz", m->ch, m->rate);
    return 1;
}
/* One packet -> interleaved PCM16 in dst; returns its bytes (0: no samples, as for the first packet, which only primes the overlap). */
static int vorbis_packet(Movie *m, const uint8_t *p, int n, uint8_t *dst) {
    if (!m->vb || n >= 65025) { if (n >= 65025 && ++m->errors <= 4) LOG("【红】Vorbis packet of %d bytes, larger than one page", n); return 0; }
    uint8_t *page = malloc((size_t)n + 27 + 255); if (!page) runtime_fail("movie Vorbis page");
    size_t len = ogg_page(m, page, p, n, 0);
    int ch = 0, ns = 0; float **pcm = NULL;
    stb_vorbis_decode_frame_pushdata(m->vb, page, (int)len, &ch, &pcm, &ns); free(page);
    if (ns <= 0 || ch <= 0 || !pcm) return 0;
    if ((size_t)ns * ch * 2 > PCM_CAP) { if (++m->errors <= 4) LOG("【红】Vorbis packet of %d samples x %d channels does not fit an output", ns, ch); return 0; }
    m->ogg_gran += ns;
    int16_t *o = (int16_t *)dst;
    for (int i = 0; i < ns; i++) for (int c = 0; c < ch; c++) { float v = pcm[c][i] * 32767.0f; o[i * ch + c] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v); }
    return ns * ch * 2;
}
static int vorbis_decode_one(Movie *m, Signals *s, Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in;
    if (free_outs(m) < (p->size > 0) + eos) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); int slot = free_out(m);
        int bytes = vorbis_packet(m, m->in[p->index] + p->offset, p->size, m->out[slot]);
        if (bytes > 0) {
            if (!m->format_sent) { m->format_sent = 1; note(m, s, EV_FORMAT); }
            push_ready(m, s, slot, 0, p->time, bytes); m->frames++;
        }
        m->decode_ns += now_ns() - t0;
    }
    if (eos) {
        m->eos_in = 1; push_ready(m, s, free_out(m), FLAG_EOS, p->time, 0);
        LOG("Vorbis end of stream after %llu packets (%.3f ms per packet, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, Pending *p) {
    if (m->codec == TYPE_AVC) return avc_decode_one(m, s, p);
    if (AUDIO(m)) return vorbis_decode_one(m, s, p);
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    if (free_outs(m) < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_release(m); vorbis_close(m);
    for (int k = 0; k < 2; k++) { free(m->vhdr[k]); m->vhdr[k] = NULL; m->vhdr_n[k] = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    /* No slot stays held over freed memory: the opening movie's player reads a held PCM output after Stop (a crash in
       h_get_output's copy from a null buffer); that read now gets ST_ERROR. */
    memset(m->out_held, 0, sizeof m->out_held); memset(m->out_bytes, 0, sizeof m->out_bytes);
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC && !(type == TYPE_VORBIS && format == FORMAT_PCM16)) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 / Vorbis in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->codec = type; m->nout = type == TYPE_VORBIS ? AUDIO_OUTS : VIDEO_OUTS; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (type == TYPE_AVC) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
    else if (type == TYPE_VORBIS) LOG("Vorbis decoder %p on the host (stb_vorbis), output format %d (PCM16)", obj, format);
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
/* Vorbis: csd-0 = identification header, csd-1 = setup header, as Android's MediaCodec takes them. */
static int configure_vorbis(Movie *m, void *format) {
    const char *mime = NULL; G.md_find_string(format, "mime", &mime);
    if (mime && strcmp(mime, "audio/vorbis")) { LOG("【红】configure: mime %s for a Vorbis decoder", mime); return ST_UNSUPPORTED; }
    pthread_mutex_lock(&m->mu);
    release_codec(m);
    for (int k = 0; k < 2 && G.md_find_buffer && G.buf_data && G.buf_size; k++) {
        void *b = NULL; char key[8]; snprintf(key, sizeof key, "csd-%d", k);
        if (!G.md_find_buffer(format, key, &b) || !b) continue;
        const uint8_t *d = G.buf_data(b); size_t n = G.buf_size(b);
        if (!d || !n || n > IN_CAP) continue;
        if (!(m->vhdr[k] = malloc(n))) runtime_fail("movie Vorbis headers");
        memcpy(m->vhdr[k], d, n); m->vhdr_n[k] = (int)n;
    }
    int ch = 0, rate = 0; G.md_find_int32(format, "channel-count", &ch); G.md_find_int32(format, "sample-rate", &rate);
    m->ch = ch > 0 ? ch : 2; m->rate = rate > 0 ? rate : 48000;
    LOG("configure Vorbis: %d channels %d Hz, headers %d + %d bytes", ch, rate, m->vhdr_n[0], m->vhdr_n[1]);
    vorbis_open(m);
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->nout; i++) if (!(m->out[i] = malloc(PCM_CAP))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (AUDIO(m)) return configure_vorbis(m, format);
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    const char *want = m->codec == TYPE_AVC ? "video/avc" : movie_vpx_mime(m->vpx_type);
    if (!mime || strcmp(mime, want) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->codec == TYPE_AVC) {
        m->nsps = m->npps = 0; m->params_new = 0;
        /* The library's MP4 reader keeps the avcC record under "avcc" (the NVIDIA decoder derived csd-0 / csd-1 from it);
           an Android-style extractor gives csd-0 / csd-1. Take whichever is there. */
        static const char *const keys[] = {"csd-0", "csd-1", "avcc", "avcC", "csd"};
        for (int k = 0; k < 5 && G.md_find_buffer && G.buf_data && G.buf_size; k++) {
            void *b = NULL;
            if (!G.md_find_buffer(format, keys[k], &b) || !b) continue;
            const uint8_t *d = G.buf_data(b); size_t n = G.buf_size(b);
            LOG("H.264 format buffer \"%s\": %zu bytes%s", keys[k], n, d && n ? (d[0] == 1 ? " (avcC record)" : "") : " (empty)");
            if (d && n && n < 4096) avc_csd(m, d, n);
        }
        m->nsample = 0;   /* csd carries parameter sets only */
        LOG("H.264 csd: SPS %zu bytes, PPS %zu bytes%s", m->nsps, m->npps, m->nsps && m->npps ? "" : " (waiting for in-band parameter sets)");
    } else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < m->nout; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->codec == TYPE_AVC ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, m->nout, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    if (AUDIO(m)) { G.md_set_int32(md, "channel-count", m->ch); G.md_set_int32(md, "sample-rate", m->rate); return; }
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured && AUDIO(m)) {   /* a seek: the overlap starts afresh */
        if (m->vb) stb_vorbis_flush_pushdata(m->vb);
        reset_queues(m);
    } else if (m->configured && m->codec == TYPE_AVC) {   /* parameter sets and session stay; held pictures belong to the old position */
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_drop_held(m); reset_queues(m);
    } else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags, 0};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->nout && m->out_held[index] && m->out[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < m->nout && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; if (m->codec == TYPE_AVC && !m->npending) avc_emit(m, &s, AVC_REORDER); drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= m->nout || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#else
#if defined(GAME_ODYSSEY)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   Odyssey (2026-10-22): its 44 movies (the .mp4 files in MovieData, 41 with an AAC track: the PlayGuide clips Cappy shows, the world postcards) are H.264
   (Baseline / Main / High, 480x272 to 640x360, 4-byte NAL lengths, most with B-frames). The game asks for decoder
   type 1 ("video/avc"), which aborted in NvMMLiteOpenBlock -> NvRmChannelOpen -> NvOsDrvOpen right after the skipped
   intro. Type 1 in buffer mode runs here on VideoToolbox: SPS / PPS come from the format's csd-0 / csd-1 or from the
   stream, samples may be Annex B or length-prefixed, and decoded pictures wait in `held` until they can leave in
   presentation order (AVC_REORDER pictures behind, all at end of stream). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { TYPE_AVC = 1, MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_HELD = 24, AVC_REORDER = 4, AVC_PARAM = 512 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; int decoded; } Pending;   /* decoded: AVC input already sent to VideoToolbox */
typedef struct { CVPixelBufferRef px; int64_t time; } Held;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int codec;                           /* TYPE_AVC, or a type of movie_vpx.h */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vfmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; size_t nsps, npps; int params_new;
    uint8_t *sample; size_t nsample, sample_cap;
    Held held[AVC_HELD]; int nheld;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        G.md_find_buffer = runtime_symbol("_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
        G.buf_data = runtime_symbol("_ZNK5movie6Buffer4DataEv"); G.buf_size = runtime_symbol("_ZNK5movie6Buffer4SizeEv");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 on VideoToolbox (Odyssey) ---- */
static void avc_drop_held(Movie *m) { for (int i = 0; i < m->nheld; i++) CVPixelBufferRelease(m->held[i].px); m->nheld = 0; }
static void avc_release(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    avc_drop_held(m); free(m->sample); m->sample = NULL; m->nsample = m->sample_cap = 0;
}
static void avc_param(uint8_t *dst, size_t *n, const uint8_t *nal, size_t len, int *changed) {
    if (len > AVC_PARAM || (len == *n && !memcmp(dst, nal, len))) return;
    memcpy(dst, nal, len); *n = len; *changed = 1;
}
/* One NAL unit: parameter sets are kept for the format description, delimiters dropped, the rest appended to the sample
   as a 4-byte big-endian length and the unit (the layout VideoToolbox's AVC format description expects). */
static void avc_nal(Movie *m, const uint8_t *nal, size_t len) {
    if (!len) return;
    int type = nal[0] & 0x1f;
    if (type == 7) { avc_param(m->sps, &m->nsps, nal, len, &m->params_new); return; }
    if (type == 8) { avc_param(m->pps, &m->npps, nal, len, &m->params_new); return; }
    if (type == 9) return;
    if (m->nsample + 4 + len > m->sample_cap) {
        size_t cap = (m->nsample + 4 + len) * 2; uint8_t *s = realloc(m->sample, cap);
        if (!s) runtime_fail("movie H.264 sample buffer"); m->sample = s; m->sample_cap = cap;
    }
    uint8_t *o = m->sample + m->nsample;
    o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
    memcpy(o + 4, nal, len); m->nsample += 4 + len;
}
/* Length-prefixed when 4-byte lengths chain exactly to the end, otherwise Annex B (start codes). */
static void avc_parse(Movie *m, const uint8_t *d, size_t n) {
    size_t off = 0;
    while (off + 4 <= n) {
        size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3];
        if (!len || len > n - off - 4 || d[off + 4] & 0x80) break;
        off += 4 + len;
    }
    if (off == n && n) {
        for (off = 0; off < n;) { size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3]; avc_nal(m, d + off + 4, len); off += 4 + len; }
        return;
    }
    size_t start = SIZE_MAX;
    for (size_t i = 0; i + 3 <= n; i++) {
        if (d[i] || d[i + 1] || d[i + 2] != 1) continue;
        if (start != SIZE_MAX) { size_t end = i; while (end > start && !d[end - 1]) end--; avc_nal(m, d + start, end - start); }
        start = i + 3; i += 2;
    }
    if (start != SIZE_MAX && start < n) avc_nal(m, d + start, n - start);
}
/* csd-0 / csd-1 as an Android extractor gives them (Annex B parameter sets), or an avcC record. */
static void avc_csd(Movie *m, const uint8_t *d, size_t n) {
    if (n > 7 && d[0] == 1) {
        size_t off = 6; int nsps = d[5] & 0x1f;
        for (int k = 0; k < 2; k++) {
            int count = k ? (off < n ? d[off++] : 0) : nsps;
            for (int i = 0; i < count && off + 2 <= n; i++) {
                size_t len = (size_t)d[off] << 8 | d[off + 1]; off += 2;
                if (len > n - off) return;
                avc_nal(m, d + off, len); off += len;
            }
        }
        return;
    }
    avc_parse(m, d, n);
}
static void avc_output(void *refcon, void *frame, OSStatus st, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime pts, CMTime dur) {
    (void)frame; (void)flags; (void)dur;
    Movie *m = refcon;
    if (st != noErr || !img) { if (++m->errors <= 4) LOG("【红】H.264 picture not decoded (VideoToolbox %d)", (int)st); return; }
    if (m->nheld == AVC_HELD) { if (++m->errors <= 4) LOG("【红】H.264 reorder queue full: picture dropped"); return; }
    m->held[m->nheld++] = (Held){CVPixelBufferRetain(img), pts.value};
}
static int avc_session(Movie *m) {
    if (!m->params_new && m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    const uint8_t *sets[2] = {m->sps, m->pps}; const size_t sizes[2] = {m->nsps, m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vfmt);
    if (st != noErr) { LOG("【红】H.264 parameter sets rejected by CoreMedia (%d)", (int)st); return 0; }
    int fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef pf = CFNumberCreate(NULL, kCFNumberIntType, &fmt);
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey}, *vals[] = {pf};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(kCFAllocatorDefault, m->vfmt, NULL, attrs, &cb, &m->vt);
    CFRelease(attrs); CFRelease(pf);
    if (st != noErr) { LOG("【红】VideoToolbox H.264 session not created (%d)", (int)st); m->vt = NULL; return 0; }
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(m->vfmt);
    LOG("VideoToolbox H.264 session %dx%d (configured %dx%d)", dim.width, dim.height, m->w, m->h);
    m->params_new = 0; return 1;
}
/* VideoToolbox NV12 picture -> packed NV12 at the configured size (rows / columns beyond the picture left black). */
static void px_to_nv12(CVPixelBufferRef px, uint8_t *dst, int w, int h) {
    CVPixelBufferLockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
    int pw = (int)CVPixelBufferGetWidthOfPlane(px, 0), ph = (int)CVPixelBufferGetHeightOfPlane(px, 0);
    int cw = pw < w ? pw : w, ch = ph < h ? ph : h;
    if (cw < w || ch < h) { memset(dst, 16, (size_t)w * h); memset(dst + (size_t)w * h, 128, (size_t)w * (h / 2)); }
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(px, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(px, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(px, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(px, 1);
    for (int r = 0; r < ch; r++) memcpy(dst + (size_t)r * w, y + r * ys, (size_t)cw);
    uint8_t *o = dst + (size_t)w * h;
    for (int r = 0; r < ch / 2; r++) memcpy(o + (size_t)r * w, uv + r * uvs, (size_t)(cw & ~1));
    CVPixelBufferUnlockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
}
/* Hand held pictures over in presentation order while more than `keep` are held and output slots are free. */
static void avc_emit(Movie *m, Signals *s, int keep) {
    while (m->nheld > keep) {
        int slot = free_out(m); if (slot < 0) return;
        int first = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[first].time) first = i;
        Held h = m->held[first]; m->held[first] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        px_to_nv12(h.px, m->out[slot], m->w, m->h); CVPixelBufferRelease(h.px);
        push_ready(m, s, slot, 0, h.time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, Pending *p) {
    if (p->size > 0 && !p->decoded) {
        if (m->nheld >= AVC_HELD - 4) return 0;   /* wait until the game takes pictures */
        uint64_t t0 = now_ns();
        m->nsample = 0; avc_parse(m, m->in[p->index] + p->offset, (size_t)p->size);
        if (m->nsample && avc_session(m)) {
            CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
            CMSampleTimingInfo timing = {kCMTimeInvalid, CMTimeMake(p->time, 1000000), kCMTimeInvalid};
            OSStatus st = CMBlockBufferCreateWithMemoryBlock(NULL, m->sample, m->nsample, kCFAllocatorNull, NULL, 0, m->nsample, 0, &block);
            if (st == noErr) st = CMSampleBufferCreateReady(NULL, block, m->vfmt, 1, 1, &timing, 1, &m->nsample, &sample);
            if (st == noErr) st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, NULL);
            if (st != noErr && ++m->errors <= 4) LOG("【红】H.264 decode of a %d-byte sample at %lld us failed (%d)", p->size, (long long)p->time, (int)st);
            if (sample) CFRelease(sample);
            if (block) CFRelease(block);
        } else if (m->nsample && ++m->errors <= 4) LOG("【红】H.264 sample at %lld us before its parameter sets: skipped", (long long)p->time);
        p->decoded = 1; m->decode_ns += now_ns() - t0;
    }
    int eos = p->flags & FLAG_EOS && !m->eos_in;
    if (eos && m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
    avc_emit(m, s, eos ? 0 : AVC_REORDER);
    if (eos) {
        int slot = free_out(m);
        if (m->nheld || slot < 0) return 0;   /* the rest leaves as the game releases output slots */
        m->eos_in = 1; push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, Pending *p) {
    if (m->codec == TYPE_AVC) return avc_decode_one(m, s, p);
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_release(m);
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->codec = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (type == TYPE_AVC) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    const char *want = m->codec == TYPE_AVC ? "video/avc" : movie_vpx_mime(m->vpx_type);
    if (!mime || strcmp(mime, want) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->codec == TYPE_AVC) {
        m->nsps = m->npps = 0; m->params_new = 0;
        /* The library's MP4 reader keeps the avcC record under "avcc" (the NVIDIA decoder derived csd-0 / csd-1 from it);
           an Android-style extractor gives csd-0 / csd-1. Take whichever is there. */
        static const char *const keys[] = {"csd-0", "csd-1", "avcc", "avcC", "csd"};
        for (int k = 0; k < 5 && G.md_find_buffer && G.buf_data && G.buf_size; k++) {
            void *b = NULL;
            if (!G.md_find_buffer(format, keys[k], &b) || !b) continue;
            const uint8_t *d = G.buf_data(b); size_t n = G.buf_size(b);
            LOG("H.264 format buffer \"%s\": %zu bytes%s", keys[k], n, d && n ? (d[0] == 1 ? " (avcC record)" : "") : " (empty)");
            if (d && n && n < 4096) avc_csd(m, d, n);
        }
        m->nsample = 0;   /* csd carries parameter sets only */
        LOG("H.264 csd: SPS %zu bytes, PPS %zu bytes%s", m->nsps, m->npps, m->nsps && m->npps ? "" : " (waiting for in-band parameter sets)");
    } else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->codec == TYPE_AVC ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->codec == TYPE_AVC) {   /* parameter sets and session stay; held pictures belong to the old position */
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_drop_held(m); reset_queues(m);
    } else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags, 0};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; if (m->codec == TYPE_AVC && !m->npending) avc_emit(m, &s, AVC_REORDER); drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#elif defined(GAME_MK8DX)
/* movie::Decoder for VP9 video on the host with libvpx.
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h).
   Odyssey (2026-10-22): its 44 movies (the .mp4 files in MovieData, 41 with an AAC track: the PlayGuide clips Cappy shows, the world postcards) are H.264
   (Baseline / Main / High, 480x272 to 640x360, 4-byte NAL lengths, most with B-frames). The game asks for decoder
   type 1 ("video/avc"), which aborted in NvMMLiteOpenBlock -> NvRmChannelOpen -> NvOsDrvOpen right after the skipped
   intro. Type 1 in buffer mode runs here on VideoToolbox: SPS / PPS come from the format's csd-0 / csd-1 or from the
   stream, samples may be Annex B or length-prefixed, and decoded pictures wait in `held` until they can leave in
   presentation order (AVC_REORDER pictures behind, all at end of stream). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */
#include <VideoToolbox/VideoToolbox.h>

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { TYPE_AVC = 1, MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { AVC_HELD = 24, AVC_REORDER = 4, AVC_PARAM = 512 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; int decoded; } Pending;   /* decoded: AVC input already sent to VideoToolbox */
typedef struct { CVPixelBufferRef px; int64_t time; } Held;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    int codec;                           /* TYPE_AVC, or a type of movie_vpx.h */
    VTDecompressionSessionRef vt; CMVideoFormatDescriptionRef vfmt;
    uint8_t sps[AVC_PARAM], pps[AVC_PARAM]; size_t nsps, npps; int params_new;
    uint8_t *sample; size_t nsample, sample_cap;
    Held held[AVC_HELD]; int nheld;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
/* TOTK_MOVIE_LOG: calls of the output side, in movie_host_tick's line */
static _Atomic unsigned long long g_n_acq, g_n_get, g_n_fmt, g_n_rel, g_n_rel_bad;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = !(e && !strcmp(e, "0")); } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        G.md_find_buffer = runtime_symbol("_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
        G.buf_data = runtime_symbol("_ZNK5movie6Buffer4DataEv"); G.buf_size = runtime_symbol("_ZNK5movie6Buffer4SizeEv");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock());
        /* TOTK_MOVIE_LOG=1: each decoder's queues every 2 s (a menu preview that does not move). */
        static int log_on = -1; static uint64_t ticks; if (log_on < 0) log_on = getenv("TOTK_MOVIE_LOG") != NULL;
        if (log_on && ++ticks % 120 == 0)
            LOG("decoder %p: started %d configured %d, inputs free %d pending %d, held %d decoded %d ready %d, frames %llu, errors %llu; acquired %llu got %llu formats %llu released %llu (refused %llu)",
                m->guest, m->started, m->configured, m->nin_free, m->npending, m->nheld, m->ndecoded, m->nready, (unsigned long long)m->frames, (unsigned long long)m->errors,
                g_n_acq, g_n_get, g_n_fmt, g_n_rel, g_n_rel_bad);
        if (log_on && ticks % 120 == 0 && m->ndecoded)
            LOG("  paced: next pts %lld us, first pts %lld us, %.3f s since the first frame", (long long)m->decoded[0].time, (long long)m->pts0, m->t0 ? (g_clock() - m->t0) / 1e9 : 0.0);
        pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* ---- H.264 on VideoToolbox (Odyssey) ---- */
static void avc_drop_held(Movie *m) { for (int i = 0; i < m->nheld; i++) CVPixelBufferRelease(m->held[i].px); m->nheld = 0; }
static void avc_release(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    avc_drop_held(m); free(m->sample); m->sample = NULL; m->nsample = m->sample_cap = 0;
}
static void avc_param(uint8_t *dst, size_t *n, const uint8_t *nal, size_t len, int *changed) {
    if (len > AVC_PARAM || (len == *n && !memcmp(dst, nal, len))) return;
    memcpy(dst, nal, len); *n = len; *changed = 1;
}
/* One NAL unit: parameter sets are kept for the format description, delimiters dropped, the rest appended to the sample
   as a 4-byte big-endian length and the unit (the layout VideoToolbox's AVC format description expects). */
static void avc_nal(Movie *m, const uint8_t *nal, size_t len) {
    if (!len) return;
    int type = nal[0] & 0x1f;
    if (type == 7) { avc_param(m->sps, &m->nsps, nal, len, &m->params_new); return; }
    if (type == 8) { avc_param(m->pps, &m->npps, nal, len, &m->params_new); return; }
    if (type == 9) return;
    if (m->nsample + 4 + len > m->sample_cap) {
        size_t cap = (m->nsample + 4 + len) * 2; uint8_t *s = realloc(m->sample, cap);
        if (!s) runtime_fail("movie H.264 sample buffer"); m->sample = s; m->sample_cap = cap;
    }
    uint8_t *o = m->sample + m->nsample;
    o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
    memcpy(o + 4, nal, len); m->nsample += 4 + len;
}
/* Length-prefixed when 4-byte lengths chain exactly to the end, otherwise Annex B (start codes). */
static void avc_parse(Movie *m, const uint8_t *d, size_t n) {
    size_t off = 0;
    while (off + 4 <= n) {
        size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3];
        if (!len || len > n - off - 4 || d[off + 4] & 0x80) break;
        off += 4 + len;
    }
    if (off == n && n) {
        for (off = 0; off < n;) { size_t len = (size_t)d[off] << 24 | (size_t)d[off + 1] << 16 | (size_t)d[off + 2] << 8 | d[off + 3]; avc_nal(m, d + off + 4, len); off += 4 + len; }
        return;
    }
    size_t start = SIZE_MAX;
    for (size_t i = 0; i + 3 <= n; i++) {
        if (d[i] || d[i + 1] || d[i + 2] != 1) continue;
        if (start != SIZE_MAX) { size_t end = i; while (end > start && !d[end - 1]) end--; avc_nal(m, d + start, end - start); }
        start = i + 3; i += 2;
    }
    if (start != SIZE_MAX && start < n) avc_nal(m, d + start, n - start);
}
/* csd-0 / csd-1 as an Android extractor gives them (Annex B parameter sets), or an avcC record. */
static void avc_csd(Movie *m, const uint8_t *d, size_t n) {
    if (n > 7 && d[0] == 1) {
        size_t off = 6; int nsps = d[5] & 0x1f;
        for (int k = 0; k < 2; k++) {
            int count = k ? (off < n ? d[off++] : 0) : nsps;
            for (int i = 0; i < count && off + 2 <= n; i++) {
                size_t len = (size_t)d[off] << 8 | d[off + 1]; off += 2;
                if (len > n - off) return;
                avc_nal(m, d + off, len); off += len;
            }
        }
        return;
    }
    avc_parse(m, d, n);
}
static void avc_output(void *refcon, void *frame, OSStatus st, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime pts, CMTime dur) {
    (void)frame; (void)flags; (void)dur;
    Movie *m = refcon;
    if (st != noErr || !img) { if (++m->errors <= 4) LOG("【红】H.264 picture not decoded (VideoToolbox %d)", (int)st); return; }
    if (m->nheld == AVC_HELD) { if (++m->errors <= 4) LOG("【红】H.264 reorder queue full: picture dropped"); return; }
    m->held[m->nheld++] = (Held){CVPixelBufferRetain(img), pts.value};
}
static int avc_session(Movie *m) {
    if (!m->params_new && m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vfmt) { CFRelease(m->vfmt); m->vfmt = NULL; }
    const uint8_t *sets[2] = {m->sps, m->pps}; const size_t sizes[2] = {m->nsps, m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vfmt);
    if (st != noErr) { LOG("【红】H.264 parameter sets rejected by CoreMedia (%d)", (int)st); return 0; }
    int fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef pf = CFNumberCreate(NULL, kCFNumberIntType, &fmt);
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey}, *vals[] = {pf};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(kCFAllocatorDefault, m->vfmt, NULL, attrs, &cb, &m->vt);
    CFRelease(attrs); CFRelease(pf);
    if (st != noErr) { LOG("【红】VideoToolbox H.264 session not created (%d)", (int)st); m->vt = NULL; return 0; }
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(m->vfmt);
    LOG("VideoToolbox H.264 session %dx%d (configured %dx%d)", dim.width, dim.height, m->w, m->h);
    m->params_new = 0; return 1;
}
/* VideoToolbox NV12 picture -> packed NV12 at the configured size (rows / columns beyond the picture left black). */
static void px_to_nv12(CVPixelBufferRef px, uint8_t *dst, int w, int h) {
    CVPixelBufferLockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
    int pw = (int)CVPixelBufferGetWidthOfPlane(px, 0), ph = (int)CVPixelBufferGetHeightOfPlane(px, 0);
    int cw = pw < w ? pw : w, ch = ph < h ? ph : h;
    if (cw < w || ch < h) { memset(dst, 16, (size_t)w * h); memset(dst + (size_t)w * h, 128, (size_t)w * (h / 2)); }
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(px, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(px, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(px, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(px, 1);
    for (int r = 0; r < ch; r++) memcpy(dst + (size_t)r * w, y + r * ys, (size_t)cw);
    uint8_t *o = dst + (size_t)w * h;
    for (int r = 0; r < ch / 2; r++) memcpy(o + (size_t)r * w, uv + r * uvs, (size_t)(cw & ~1));
    CVPixelBufferUnlockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
}
/* Hand held pictures over in presentation order while more than `keep` are held and output slots are free. */
static void avc_emit(Movie *m, Signals *s, int keep) {
    while (m->nheld > keep) {
        int slot = free_out(m); if (slot < 0) return;
        int first = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[first].time) first = i;
        Held h = m->held[first]; m->held[first] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        px_to_nv12(h.px, m->out[slot], m->w, m->h); CVPixelBufferRelease(h.px);
        push_ready(m, s, slot, 0, h.time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, Pending *p) {
    if (p->size > 0 && !p->decoded) {
        if (m->nheld >= AVC_HELD - 4) return 0;   /* wait until the game takes pictures */
        uint64_t t0 = now_ns();
        m->nsample = 0; avc_parse(m, m->in[p->index] + p->offset, (size_t)p->size);
        if (m->nsample && avc_session(m)) {
            CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
            CMSampleTimingInfo timing = {kCMTimeInvalid, CMTimeMake(p->time, 1000000), kCMTimeInvalid};
            OSStatus st = CMBlockBufferCreateWithMemoryBlock(NULL, m->sample, m->nsample, kCFAllocatorNull, NULL, 0, m->nsample, 0, &block);
            if (st == noErr) st = CMSampleBufferCreateReady(NULL, block, m->vfmt, 1, 1, &timing, 1, &m->nsample, &sample);
            if (st == noErr) st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, NULL);
            if (st != noErr && ++m->errors <= 4) LOG("【红】H.264 decode of a %d-byte sample at %lld us failed (%d)", p->size, (long long)p->time, (int)st);
            if (sample) CFRelease(sample);
            if (block) CFRelease(block);
        } else if (m->nsample && ++m->errors <= 4) LOG("【红】H.264 sample at %lld us before its parameter sets: skipped", (long long)p->time);
        p->decoded = 1; m->decode_ns += now_ns() - t0;
    }
    int eos = p->flags & FLAG_EOS && !m->eos_in;
    if (eos && m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
    avc_emit(m, s, eos ? 0 : AVC_REORDER);
    if (eos) {
        int slot = free_out(m);
        if (m->nheld || slot < 0) return 0;   /* the rest leaves as the game releases output slots */
        m->eos_in = 1; push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}

/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, Pending *p) {
    if (m->codec == TYPE_AVC) return avc_decode_one(m, s, p);
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    avc_release(m);
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 in buffer mode run on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; m->codec = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    if (type == TYPE_AVC) LOG("H.264 decoder %p on the host (VideoToolbox), output format %d", obj, format);
    else LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
/* SDK 4.4 (Mario Kart 8 Deluxe's menu previews, H.264): the constructor without the thread priority. Its own code
   passes the library's default on to the four-argument one, which is what the library-path fallback above does too. */
static void h_ctor3(void *obj, int type, int format, int mode) {
    if (!g_ready) guest_init();
    if ((!movie_is_vpx(type) && type != TYPE_AVC) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 / H.264 in buffer mode run on the host)", type, mode, format);
        typedef void (*ctor3_fn)(void *, int, int, int);
        ((ctor3_fn)runtime_symbol("_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE"))(obj, type, format, mode); return;
    }
    h_ctor(obj, type, format, mode, 0);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    const char *want = m->codec == TYPE_AVC ? "video/avc" : movie_vpx_mime(m->vpx_type);
    if (!mime || strcmp(mime, want) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    if (m->codec == TYPE_AVC) {
        m->nsps = m->npps = 0; m->params_new = 0;
        /* The library's MP4 reader keeps the avcC record under "avcc" (the NVIDIA decoder derived csd-0 / csd-1 from it);
           an Android-style extractor gives csd-0 / csd-1. Take whichever is there. */
        static const char *const keys[] = {"csd-0", "csd-1", "avcc", "avcC", "csd"};
        for (int k = 0; k < 5 && G.md_find_buffer && G.buf_data && G.buf_size; k++) {
            void *b = NULL;
            if (!G.md_find_buffer(format, keys[k], &b) || !b) continue;
            const uint8_t *d = G.buf_data(b); size_t n = G.buf_size(b);
            LOG("H.264 format buffer \"%s\": %zu bytes%s", keys[k], n, d && n ? (d[0] == 1 ? " (avcC record)" : "") : " (empty)");
            if (d && n && n < 4096) avc_csd(m, d, n);
        }
        m->nsample = 0;   /* csd carries parameter sets only */
        LOG("H.264 csd: SPS %zu bytes, PPS %zu bytes%s", m->nsps, m->npps, m->nsps && m->npps ? "" : " (waiting for in-band parameter sets)");
    } else {
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
        m->vpx_live = 1;
    }
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, m->codec == TYPE_AVC ? "H.264" : movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured && m->codec == TYPE_AVC) {   /* parameter sets and session stay; held pictures belong to the old position */
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_drop_held(m); reset_queues(m);
    } else if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags, 0};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK; g_n_acq++;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    g_n_get++;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        /* A freed slot takes the next held picture even while inputs wait: inputs wait exactly when the held pictures
           are full (avc_decode_one), and emitting only without pending inputs then deadlocked (Mario Kart 8 Deluxe's menu
           previews, 2026-11-21: 20 held, 4 pending, every slot released; the preview stood still and the menu ignored A).
           AVC_REORDER pictures stay held, so the order is kept. */
        if (!queued) { m->out_held[index] = 0; if (m->codec == TYPE_AVC && (!m->npending || m->nheld >= AVC_HELD - 4)) avc_emit(m, &s, AVC_REORDER); drain_pending(m, &s); st = ST_OK; }
    }
    if (st == ST_OK) g_n_rel++; else g_n_rel_bad++;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    g_n_fmt++;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    if (!strcmp(name, "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE") ||
        !strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE")) return h_ctor3;
    return NULL;
}
#endif   /* libvpx */
#else
/* movie::Decoder for VP9 video on the host with libvpx.
   One file for the ports whose copies were already the same (2026-11-22): totk (and BotW, DKB, PKP from its folder), oot,
   wonder, alc, by3, ot0, pla, tomodachi, unicorn link it as runtime/movie_host.c; its quoted includes ("runtime.h",
   "movie_host.h", "movie_pace.h") resolve from that link's folder, so each port builds it with its own headers. Ports
   with their own codecs or modes keep their own copy with the same pacing (tests/test_movie_pacing.py).
   TOTK's pre-rendered cutscenes (the .webm files in Event/Movie, 28 of them: VP9 profile 0, 1920x1080, 30 fps, video only) play through
   the SDK movie library in subsdk0, which is Android's MediaCodec over NVIDIA's NvMM. Its video decoder opens Tegra's
   NVDEC through nvdrv (NvMMLiteOpenVideo -> NvRmChannelOpen -> NvOsDrvOpen), which this port does not have, so the SDK
   aborted at the first cutscene (the blood moon at midnight).
   main imports the constructor and calls the 17 virtual methods through the vtable for movie::Decoder, whose slots are
   relocated by symbol name: overriding the names replaces the slots. A VP9 buffer-mode decoder (type 3, mode 1) built by
   the constructor is a host object, +0 the library's vtable and +8 a host Movie where the library keeps its DecoderImpl;
   every other decoder goes to the original code. Behaviour follows DecoderImpl (analysis/movie-decoder-impl-named.c):
   - output format 4 is packed NV12 (Y plane, then interleaved UV; stride = width), written into the client's Buffer;
   - input and output buffers are indices handed out FIFO, as MediaCodec does; input flag 4 / output flag 4 = end of stream;
   - client events {input available, output available, format changed, error} (DecoderEvents, 4 EventType pointers) are
     signalled with nn::os::SignalEvent; the game waits on the first three (main+0x240d570).
   Decoding is synchronous in SendInputBufferForDecode. While the game holds every output slot, inputs wait and are decoded
   when it releases one (ReleaseOutputBufferIndex).
   Pacing: the game shows one decoded frame per game frame (main+0x240266c draws the movie texture every frame and puts a
   new frame into it whenever one is queued), which plays a 30 fps movie at 30 fps only at the original 30 fps. At our
   60-100 fps a cutscene ran 3x too fast. So decoded frames are handed to the game when their presentation time is due,
   counted from the first frame (movie_host_tick, called at every present on the game's thread); in between the movie
   texture keeps the last frame. At most one frame is handed over per game frame (the game takes one per frame, so more
   would pile up in its own queue), and when the game falls behind (a loading hitch: ~15 fps for a few seconds under the
   blood moon) a frame more than 1.5 frame periods late is dropped if the next one is due too: the picture stays in time
   with the cutscene's sound instead of lagging and then running fast to catch up. TOTK_MOVIE_PACE=0 hands every frame
   over as soon as it is decoded. A pts that goes backwards or jumps ahead (a seek or loop without Flush: Mario Kart 8
   Deluxe's mode-menu preview at A on Grand Prix) starts the count again from that frame (shared/runtime/movie_pace.h). */
#include "runtime.h"
#include "movie_host.h"
#include "movie_pace.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !__has_include(<vpx/vpx_decoder.h>)
/* No libvpx for this target (the iPhone build has none yet): no override, so the movie library runs its own decoder,
   which still aborts at the first cutscene there. Build libvpx for iOS (or use VideoToolbox's VP9) to enable this file. */
void *runtime_movie_override(const char *name) {
    static int said;
    if (!said && strstr(name, "5movie7Decoder")) { said = 1; fprintf(stderr, "[movie] 本构建没有 libvpx：过场影片走原库（遇到过场会中止）\n"); }
    return NULL;
}
void movie_host_tick(void) {}
#else
#include "movie_vpx.h"   /* libvpx, for VP8 and VP9 */

enum { IN_BUFS = 4, IN_CAP = 2 << 20, OUT_BUFS = 8, MAX_MOVIES = 16 };
enum { MODE_BUFFER = 1, FORMAT_NV12 = 4, FLAG_EOS = 4 };
enum { ST_OK = 0, ST_ERROR = 0x1000, ST_NULL = 0x100b, ST_NOT_READY = 0x100c, ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011,
       ST_UNSUPPORTED = 0x2001, ST_NOT_CONFIGURED = 0x2002 };
enum { EV_INPUT, EV_OUTPUT, EV_FORMAT, EV_ERROR };

typedef struct { int index; unsigned flags; int64_t time; } Ready;
typedef struct { int index, offset, size; int64_t time; unsigned flags; } Pending;
typedef struct {
    void *guest;                         /* the movie::Decoder object */
    int format, configured, started, w, h, eos_in, format_sent, last_error;
    void **events;                       /* DecoderEvents: EventType* per EV_* */
    vpx_codec_ctx_t vpx; int vpx_live, vpx_type;
    uint8_t *in[IN_BUFS]; int in_free[IN_BUFS], nin_free;
    Pending pending[IN_BUFS]; int npending;
    uint8_t *out[OUT_BUFS]; int out_bytes[OUT_BUFS], out_held[OUT_BUFS];
    Ready ready[OUT_BUFS]; int nready;
    Ready decoded[OUT_BUFS]; int ndecoded;   /* paced: decoded, not due yet */
    uint64_t t0; int64_t pts0;               /* paced: host time and presentation time of the first frame handed over */
    int64_t last_pts;                        /* paced: the last frame handed over or dropped (valid while t0 is set) */
    uint64_t frames, decode_ns, errors, dropped, jumps;
    pthread_mutex_t mu;
} Movie;

static MovieGuest G; static int g_ready;
static int g_negative = -1;   /* probe-movie negative controls only: 1 = U and V swapped, 2 = no format-changed event */
static int negative(void) { if (g_negative < 0) { const char *e = getenv("TOTK_PROBE_NEGATIVE"); g_negative = e ? atoi(e) : 0; } return g_negative; }
static uint64_t now_ns(void);
static uint64_t (*g_clock)(void) = now_ns;
void movie_host_set_clock(uint64_t (*clock)(void)) { g_clock = clock ? clock : now_ns; }
/* Breath of the Wild: off by default. The frame pacing holds that game at 30 fps while a movie plays (game_patches_botw.c
   runtime_game_fps_limit), so it takes every frame at the movie's rate as on the console; dropping late frames left the
   first tower's cutscene on a black screen after its last frame, the decoder never stopped (2026-10-20). */
#ifdef GAME_BOTW
#define MOVIE_PACE_DEFAULT 0
#else
#define MOVIE_PACE_DEFAULT 1
#endif
static int pace_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_MOVIE_PACE"); v = e ? strcmp(e, "0") != 0 : MOVIE_PACE_DEFAULT; } return v; }
static Movie *g_movies[MAX_MOVIES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const NAMES[MOVIE_ENTRIES] = {
    "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", "_ZN5movie7DecoderD2Ev",
    "_ZN5movie7DecoderD0Ev", "_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",
    "_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE", "_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE",
    "_ZN5movie7Decoder5StartEv", "_ZN5movie7Decoder4StopEv", "_ZN5movie7Decoder5ResetEv", "_ZN5movie7Decoder5FlushEv",
    "_ZN5movie7Decoder23AcquireInputBufferIndexEPiS1_", "_ZN5movie7Decoder14GetInputBufferEiPNS_6BufferE",
    "_ZN5movie7Decoder24SendInputBufferForDecodeEiiilj", "_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE", "_ZN5movie7Decoder19GetOutputBufferSizeEPiS1_",
    "_ZN5movie7Decoder24ReleaseOutputBufferIndexEi", "_ZN5movie7Decoder12GetLastErrorEv",
    "_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", "_ZN5movie7Decoder21GetOutputBufferFormatEiPNS_9MediaDataE"};

#define LOG(...) do { fprintf(stderr, "[movie] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static void need_symbol(void **slot, const char *name) {
    *slot = runtime_symbol(name);
    if (!*slot) { fprintf(stderr, "[movie] missing guest symbol %s\n", name); runtime_fail("movie decoder: guest symbol missing"); }
}
/* The guest functions are resolved the first time any entry runs (the modules are loaded and relocated by then). */
static void guest_init(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_ready) {
        need_symbol((void **)&G.signal_event, "_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        need_symbol((void **)&G.buf_set_range, "_ZN5movie6Buffer8SetRangeEii");
        need_symbol((void **)&G.buf_set_data, "_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        need_symbol((void **)&G.buf_base, "_ZNK5movie6Buffer4BaseEv");
        need_symbol((void **)&G.buf_capacity, "_ZNK5movie6Buffer8CapacityEv");
        need_symbol((void **)&G.md_find_int32, "_ZNK5movie9MediaData9FindInt32EPKcPi");
        need_symbol((void **)&G.md_find_string, "_ZNK5movie9MediaData10FindStringEPKcPS2_");
        need_symbol((void **)&G.md_set_int32, "_ZN5movie9MediaData8SetInt32EPKci");
        need_symbol((void **)&G.md_set_rect, "_ZN5movie9MediaData7SetRectEPKciiii");
        need_symbol((void **)&G.md_set_string, "_ZN5movie9MediaData9SetStringEPKcS2_");
        void *vt; need_symbol(&vt, "_ZTVN5movie7DecoderE"); G.vptr = (uint8_t *)vt + 0x10;
        for (int i = 0; i < MOVIE_ENTRIES; i++) need_symbol(&G.orig[i], NAMES[i]);
        g_ready = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
void movie_host_set_guest(const MovieGuest *api) { pthread_mutex_lock(&g_lock); G = *api; g_ready = 1; pthread_mutex_unlock(&g_lock); }

static Movie *find(const void *guest) {
    if (!g_ready) guest_init();
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == guest) m = g_movies[i];
    pthread_mutex_unlock(&g_lock);
    return m;
}

/* Events are signalled after the decoder's lock is released: the woken game thread calls straight back in. */
typedef struct { void *ev[8]; int n; } Signals;
static void note(Movie *m, Signals *s, int which) { if (m->events && m->events[which] && s->n < 8) s->ev[s->n++] = m->events[which]; }
static void fire(const Signals *s) { for (int i = 0; i < s->n; i++) G.signal_event(s->ev[i]); }

static int frame_bytes(const Movie *m) { return m->w * m->h + (m->w / 2) * (m->h / 2) * 2; }

/* I420 (libvpx) -> packed NV12: Y rows, then rows of interleaved U, V. */
static void to_nv12(const vpx_image_t *img, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * w, img->planes[VPX_PLANE_Y] + (size_t)y * img->stride[VPX_PLANE_Y], (size_t)w);
    uint8_t *uv = dst + (size_t)w * h;
    for (int y = 0; y < h / 2; y++) {
        const uint8_t *u = img->planes[VPX_PLANE_U] + (size_t)y * img->stride[VPX_PLANE_U];
        const uint8_t *v = img->planes[VPX_PLANE_V] + (size_t)y * img->stride[VPX_PLANE_V];
        uint8_t *o = uv + (size_t)y * w; int x = 0;
        if (negative() == 1) { const uint8_t *t = u; u = v; v = t; }
        for (; x + 16 <= w / 2; x += 16) { uint8x16x2_t p = {{vld1q_u8(u + x), vld1q_u8(v + x)}}; vst2q_u8(o + 2 * x, p); }
        for (; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}
static int free_out(const Movie *m) { for (int i = 0; i < OUT_BUFS; i++) if (!m->out_held[i]) return i; return -1; }
static void push_ready(Movie *m, Signals *s, int slot, unsigned flags, int64_t time, int bytes) {
    m->out_held[slot] = 1; m->out_bytes[slot] = bytes;
    if (pace_on()) { m->decoded[m->ndecoded++] = (Ready){slot, flags, time}; return; }
    m->ready[m->nready++] = (Ready){slot, flags, time};
    note(m, s, EV_OUTPUT);
}
/* Host time a decoded frame is due (ns); end of stream is due as soon as it is first in line. */
static uint64_t due_at(Movie *m, const Ready *d) {
    int64_t ahead = d->time - m->pts0; if (ahead < 0) ahead = 0;
    return m->t0 + (uint64_t)ahead * 1000;
}
/* One game frame (a present): start the clock again at a seek or loop the game made without Flush (movie_pace.h), drop
   leading frames that are more than 1.5 frame periods late while the next one of the same run is due too, then hand
   over at most one due frame (end of stream right after the last frame). */
static void release_due(Movie *m, Signals *s, uint64_t now) {
    if (m->ndecoded && m->t0 && !(m->decoded[0].flags & FLAG_EOS) && movie_pace_jump(m->last_pts, m->decoded[0].time)) {
        if (++m->jumps <= 8) LOG("pts %lld us after %lld us: a seek or loop without Flush, pacing starts again there", (long long)m->decoded[0].time, (long long)m->last_pts);
        m->t0 = now; m->pts0 = m->decoded[0].time;
    }
    while (m->ndecoded > 1 && !(m->decoded[0].flags & FLAG_EOS) && !(m->decoded[1].flags & FLAG_EOS) && m->t0 &&
           !movie_pace_jump(m->decoded[0].time, m->decoded[1].time)) {
        uint64_t due = due_at(m, &m->decoded[0]), next = due_at(m, &m->decoded[1]);
        if (now < next || now - due <= (next - due) * 3 / 2) break;
        m->out_held[m->decoded[0].index] = 0; m->dropped++; m->last_pts = m->decoded[0].time;
        memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    }
    if (!m->ndecoded) return;
    Ready d = m->decoded[0];
    if (!(d.flags & FLAG_EOS)) {
        if (!m->t0) { m->t0 = now; m->pts0 = d.time; }
        if (now < due_at(m, &d)) return;
        m->last_pts = d.time;
    }
    memmove(m->decoded, m->decoded + 1, (size_t)--m->ndecoded * sizeof m->decoded[0]);
    m->ready[m->nready++] = d; note(m, s, EV_OUTPUT);
}
void movie_host_tick(void) {   /* lock order g_lock -> Movie.mu, as in destroy; events fire after both are released */
    Signals s = {0};
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_MOVIES; i++) {
        Movie *m = g_movies[i]; if (!m) continue;
        pthread_mutex_lock(&m->mu); if (m->started) release_due(m, &s, g_clock()); pthread_mutex_unlock(&m->mu);
    }
    pthread_mutex_unlock(&g_lock);
    fire(&s);
}
/* Decode one input into output slots; returns 0 when it had to wait for a free output slot. */
static int decode_one(Movie *m, Signals *s, const Pending *p) {
    int need = p->size > 0 ? 1 : 0;
    if (p->flags & FLAG_EOS && !m->eos_in) need++;
    int freeslots = 0; for (int i = 0; i < OUT_BUFS; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns();
        vpx_codec_err_t e = vpx_codec_decode(&m->vpx, m->in[p->index] + p->offset, (unsigned)p->size, NULL, 0);
        if (e != VPX_CODEC_OK) {
            m->errors++; m->last_error = ST_ERROR; note(m, s, EV_ERROR);
            if (m->errors <= 4) LOG("【红】%s decode error on a %d-byte frame at %lld us: %s", movie_vpx_name(m->vpx_type), p->size, (long long)p->time, vpx_codec_error_detail(&m->vpx) ? vpx_codec_error_detail(&m->vpx) : vpx_codec_err_to_string(e));
        } else {
            vpx_codec_iter_t it = NULL; const vpx_image_t *img;
            while ((img = vpx_codec_get_frame(&m->vpx, &it)) != NULL) {
                if (img->fmt != VPX_IMG_FMT_I420 || (int)img->d_w != m->w || (int)img->d_h != m->h) {
                    LOG("【红】%s frame %ux%u format %d differs from the configured %dx%d I420", movie_vpx_name(m->vpx_type), img->d_w, img->d_h, img->fmt, m->w, m->h);
                    runtime_fail("movie decoder: unexpected frame layout");
                }
                int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: output slots counted wrong");
                if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
                to_nv12(img, m->out[slot], m->w, m->h);
                push_ready(m, s, slot, 0, p->time, frame_bytes(m));
                m->frames++;
            }
        }
        m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    if (p->flags & FLAG_EOS && !m->eos_in) {
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("end of stream after %llu frames (%.2f ms per frame, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
static void drain_pending(Movie *m, Signals *s) {
    while (m->npending && decode_one(m, s, &m->pending[0])) { memmove(m->pending, m->pending + 1, (size_t)--m->npending * sizeof m->pending[0]); }
}
static void release_codec(Movie *m) {
    if (m->vpx_live) { vpx_codec_destroy(&m->vpx); m->vpx_live = 0; }
    for (int i = 0; i < IN_BUFS; i++) { free(m->in[i]); m->in[i] = NULL; }
    for (int i = 0; i < OUT_BUFS; i++) { free(m->out[i]); m->out[i] = NULL; }
    m->configured = m->started = 0; m->nin_free = m->npending = m->nready = m->ndecoded = 0; m->t0 = 0;
}
static void reset_queues(Movie *m) {
    m->nin_free = 0; for (int i = 0; i < IN_BUFS; i++) m->in_free[m->nin_free++] = i;
    memset(m->out_held, 0, sizeof m->out_held); m->npending = m->nready = m->ndecoded = 0; m->eos_in = 0; m->t0 = 0;
}

/* ---- entries ---- */
typedef void (*ctor_fn)(void *, int, int, int, int);
static void h_ctor(void *obj, int type, int format, int mode, int priority) {
    if (!g_ready) guest_init();
    if (!movie_is_vpx(type) || mode != MODE_BUFFER) {
        LOG("decoder type %d mode %d format %d: left to the library (only VP8 / VP9 in buffer mode runs on the host)", type, mode, format);
        ((ctor_fn)G.orig[MOVIE_CTOR])(obj, type, format, mode, priority); return;
    }
    Movie *m = calloc(1, sizeof *m); if (!m) runtime_fail("movie decoder allocation");
    m->guest = obj; m->format = format; m->vpx_type = type; pthread_mutex_init(&m->mu, NULL);
    pthread_mutex_lock(&g_lock); int i = 0;
    while (i < MAX_MOVIES && g_movies[i] && g_movies[i]->guest != obj) i++;
    if (i == MAX_MOVIES) runtime_fail("movie decoder table full");
    if (g_movies[i]) { LOG("【红】decoder object %p reused without destruction", obj); release_codec(g_movies[i]); free(g_movies[i]); }
    g_movies[i] = m; pthread_mutex_unlock(&g_lock);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = m;
    LOG("%s decoder %p on the host (libvpx %s), output format %d", movie_vpx_name(type), obj, vpx_codec_version_str(), format);
}
static void destroy(void *obj) {
    pthread_mutex_lock(&g_lock); Movie *m = NULL;
    for (int i = 0; i < MAX_MOVIES; i++) if (g_movies[i] && g_movies[i]->guest == obj) { m = g_movies[i]; g_movies[i] = NULL; }
    if (m) { pthread_mutex_lock(&m->mu); pthread_mutex_unlock(&m->mu); }   /* wait for an operation in progress (movie_host_tick) */
    pthread_mutex_unlock(&g_lock);
    if (!m) return;
    LOG("decoder %p destroyed after %llu frames", obj, (unsigned long long)m->frames);
    release_codec(m); pthread_mutex_destroy(&m->mu); free(m);
    ((void **)obj)[0] = G.vptr; ((void **)obj)[1] = NULL;   /* what the library's destructor leaves (no DecoderImpl) */
}
typedef void (*obj_fn)(void *);
static void h_d2(void *obj) { if (!find(obj)) { ((obj_fn)G.orig[MOVIE_D2])(obj); return; } destroy(obj); }
/* Deleting destructor: free the host state, then the library's own deleting destructor frees the object (impl now 0). */
static void h_d0(void *obj) { if (find(obj)) destroy(obj); ((obj_fn)G.orig[MOVIE_D0])(obj); }

typedef int (*md_fn)(void *, void *);
static int h_configure(void *obj, void *format) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_CONFIGURE])(obj, format);
    if (!format) return ST_NULL;
    if (m->format != FORMAT_NV12) { LOG("【红】output format %d not implemented on the host (NV12 = 4 only)", m->format); return ST_UNSUPPORTED; }
    const char *mime = NULL; int w = 0, h = 0;
    G.md_find_string(format, "mime", &mime); G.md_find_int32(format, "width", &w); G.md_find_int32(format, "height", &h);
    if (!mime || strcmp(mime, movie_vpx_mime(m->vpx_type)) || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (w | h) & 1) {
        LOG("【红】configure: mime %s %dx%d not supported", mime ? mime : "(none)", w, h); return ST_UNSUPPORTED;
    }
    pthread_mutex_lock(&m->mu);
    release_codec(m); m->w = w; m->h = h;
    vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)w, .h = (unsigned)h};
    if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder initialisation");
    m->vpx_live = 1;
    for (int i = 0; i < IN_BUFS; i++) if (!(m->in[i] = malloc(IN_CAP))) runtime_fail("movie input buffers");
    for (int i = 0; i < OUT_BUFS; i++) if (!(m->out[i] = malloc((size_t)frame_bytes(m)))) runtime_fail("movie output buffers");
    reset_queues(m); m->format_sent = 0; m->configured = 1; m->last_error = 0;
    pthread_mutex_unlock(&m->mu);
    LOG("configured %dx%d %s, %d input buffers of %d KiB, %d output frames of %d bytes", w, h, movie_vpx_name(m->vpx_type), IN_BUFS, IN_CAP >> 10, OUT_BUFS, frame_bytes(m));
    return ST_OK;
}
static int h_register_events(void *obj, void *events) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_REGISTER_EVENTS])(obj, events);
    m->events = events; return ST_OK;
}
static void set_format(Movie *m, void *md) {
    G.md_set_string(md, "mime", "video/raw");
    G.md_set_int32(md, "width", m->w); G.md_set_int32(md, "height", m->h);
    G.md_set_int32(md, "stride", m->w); G.md_set_int32(md, "slice-height", m->h);
    G.md_set_int32(md, "color-format", 21);   /* COLOR_FormatYUV420SemiPlanar */
    G.md_set_rect(md, "crop", 0, 0, m->w - 1, m->h - 1);
    G.md_set_int32(md, "crop-width", m->w); G.md_set_int32(md, "crop-height", m->h);
    G.md_set_int32(md, "nv12-y-stride", m->w); G.md_set_int32(md, "nv12-uv-stride", m->w);
    G.md_set_int32(md, "nv12-y-offset", 0); G.md_set_int32(md, "nv12-uv-offset", m->w * m->h);
}
static int h_get_output_format(void *obj, void *md) {
    Movie *m = find(obj); if (!m) return ((md_fn)G.orig[MOVIE_GET_OUTPUT_FORMAT])(obj, md);
    if (!md) return ST_NULL;
    if (!m->configured) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
typedef int (*int_fn)(void *);
static int h_start(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_START])(obj);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->configured) { pthread_mutex_unlock(&m->mu); return ST_NOT_CONFIGURED; }
    m->started = 1; note(m, &s, EV_INPUT);
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
static int h_stop(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_STOP])(obj);
    pthread_mutex_lock(&m->mu); LOG("stop after %llu frames (%llu dropped to keep time)", (unsigned long long)m->frames, (unsigned long long)m->dropped); release_codec(m); pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_reset(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_RESET])(obj);
    pthread_mutex_lock(&m->mu); release_codec(m); m->last_error = 0; pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
static int h_flush(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_FLUSH])(obj);
    pthread_mutex_lock(&m->mu);
    if (m->configured) {   /* drop queued work; the next input starts a new decode (after a seek: a key frame) */
        vpx_codec_destroy(&m->vpx); m->vpx_live = 0;
        vpx_codec_dec_cfg_t cfg = {.threads = 4, .w = (unsigned)m->w, .h = (unsigned)m->h};
        if (vpx_codec_dec_init(&m->vpx, movie_vpx_decoder(m->vpx_type), &cfg, 0) != VPX_CODEC_OK) runtime_fail("libvpx decoder re-initialisation");
        m->vpx_live = 1; reset_queues(m);
    }
    pthread_mutex_unlock(&m->mu);
    return ST_OK;
}
typedef int (*pp_fn)(void *, int *, int *);
static int h_acquire_input(void *obj, int *index, int *remaining) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_ACQUIRE_INPUT])(obj, index, remaining);
    if (!index || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);
    *index = -1; *remaining = 0; int st = ST_NO_INPUT;
    if (m->started && m->nin_free > 0) {
        *index = m->in_free[0]; memmove(m->in_free, m->in_free + 1, (size_t)--m->nin_free * sizeof m->in_free[0]);
        *remaining = m->nin_free; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu); return st;
}
typedef int (*ib_fn)(void *, int, void *);
static int h_get_input(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_INPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    if (index < 0 || index >= IN_BUFS || !m->in[index]) { G.buf_set_range(buf, 0, 0); G.buf_set_data(buf, NULL, 0); return ST_ERROR; }
    G.buf_set_range(buf, 0, IN_CAP); G.buf_set_data(buf, m->in[index], IN_CAP);
    return ST_OK;
}
typedef int (*send_fn)(void *, int, int, int, int64_t, unsigned);
static int h_send_input(void *obj, int index, int offset, int size, int64_t time, unsigned flags) {
    Movie *m = find(obj); if (!m) return ((send_fn)G.orig[MOVIE_SEND_INPUT])(obj, index, offset, size, time, flags);
    if (index < 0 || index >= IN_BUFS || offset < 0 || size < 0 || (int64_t)offset + size > IN_CAP) return ST_ERROR;
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    if (!m->started) { pthread_mutex_unlock(&m->mu); return ST_ERROR; }
    Pending p = {index, offset, size, time, flags};
    if (m->eos_in) { m->in_free[m->nin_free++] = index; note(m, &s, EV_INPUT); }   /* after end of stream: hand the buffer back */
    else if (m->npending || !decode_one(m, &s, &p)) m->pending[m->npending++] = p;
    pthread_mutex_unlock(&m->mu); fire(&s);
    return ST_OK;
}
typedef int (*acq_fn)(void *, int *, int64_t *, unsigned *, int *);
static int h_acquire_output(void *obj, int *index, int64_t *time, unsigned *flags, int *remaining) {
    Movie *m = find(obj); if (!m) return ((acq_fn)G.orig[MOVIE_ACQUIRE_OUTPUT])(obj, index, time, flags, remaining);
    if (!index || !time || !flags || !remaining) return ST_NULL;
    pthread_mutex_lock(&m->mu);   /* paced frames become ready only at presents (movie_host_tick): one per game frame */
    *index = -1; *time = 0; *flags = 0; *remaining = 0; int st = ST_NO_OUTPUT;
    if (m->nready > 0) {
        Ready r = m->ready[0]; memmove(m->ready, m->ready + 1, (size_t)--m->nready * sizeof m->ready[0]);
        *index = r.index; *time = r.time; *flags = r.flags; *remaining = m->nready; st = ST_OK;
    }
    pthread_mutex_unlock(&m->mu);
    return st;
}
static int h_get_output(void *obj, int index, void *buf) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT])(obj, index, buf);
    if (!buf) return ST_NULL;
    G.buf_set_range(buf, 0, 0);
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int bytes = m->out_bytes[index]; uint8_t *dst = G.buf_base(buf);
        if (!bytes) st = ST_OK;
        else if (dst && G.buf_capacity(buf) >= (size_t)bytes) { memcpy(dst, m->out[index], (size_t)bytes); G.buf_set_range(buf, 0, bytes); st = ST_OK; }
        else LOG("【红】output buffer of %zu bytes for a %d-byte frame", G.buf_capacity(buf), bytes);
    }
    pthread_mutex_unlock(&m->mu); return st;
}
static int h_get_output_size(void *obj, int *size, int *count) {
    Movie *m = find(obj); if (!m) return ((pp_fn)G.orig[MOVIE_GET_OUTPUT_SIZE])(obj, size, count);
    if (!size || !count) return ST_NULL;
    *count = 1; *size = m->configured ? frame_bytes(m) : 0;
    return ST_OK;
}
typedef int (*i_fn)(void *, int);
static int h_release_output(void *obj, int index) {
    Movie *m = find(obj); if (!m) return ((i_fn)G.orig[MOVIE_RELEASE_OUTPUT])(obj, index);
    Signals s = {0};
    pthread_mutex_lock(&m->mu);
    int st = ST_ERROR;
    if (index >= 0 && index < OUT_BUFS && m->out_held[index]) {
        int queued = 0; for (int i = 0; i < m->nready; i++) queued |= m->ready[i].index == index;
        for (int i = 0; i < m->ndecoded; i++) queued |= m->decoded[i].index == index;
        if (!queued) { m->out_held[index] = 0; drain_pending(m, &s); st = ST_OK; }
    }
    pthread_mutex_unlock(&m->mu); fire(&s);
    return st;
}
static int h_get_last_error(void *obj) {
    Movie *m = find(obj); if (!m) return ((int_fn)G.orig[MOVIE_GET_LAST_ERROR])(obj);
    return m->last_error;
}
typedef int (*ibm_fn)(void *, int, void *, void *);
static int h_get_output_buffer_format(void *obj, int index, void *md) {
    Movie *m = find(obj); if (!m) return ((ib_fn)G.orig[MOVIE_GET_OUTPUT_BUFFER_FORMAT])(obj, index, md);
    if (!md) return ST_NULL;
    if (index < 0 || index >= OUT_BUFS || !m->out_held[index]) return ST_ERROR;
    set_format(m, md); return ST_OK;
}
static int h_get_output_md(void *obj, int index, void *buf, void *md) {
    Movie *m = find(obj); if (!m) return ((ibm_fn)G.orig[MOVIE_GET_OUTPUT_MD])(obj, index, buf, md);
    if (!buf && !md) return ST_NULL;
    int st = md ? h_get_output_buffer_format(obj, index, md) : ST_OK;
    return st == ST_OK && buf ? h_get_output(obj, index, buf) : st;
}

static void *const ENTRIES[MOVIE_ENTRIES] = {
    h_ctor, h_d2, h_d0, h_configure, h_register_events, h_get_output_format, h_start, h_stop, h_reset, h_flush,
    h_acquire_input, h_get_input, h_send_input, h_acquire_output, h_get_output, h_get_output_size, h_release_output,
    h_get_last_error, h_get_output_md, h_get_output_buffer_format};
void *movie_host_entry(int which) { return which >= 0 && which < MOVIE_ENTRIES ? ENTRIES[which] : NULL; }

void *runtime_movie_override(const char *name) {
    static int off = -1;
    if (off < 0) { const char *e = getenv("TOTK_MOVIE_HOST"); off = e && !strcmp(e, "0"); }
    if (off || strncmp(name, "_ZN5movie7Decoder", 17)) return NULL;
    for (int i = 0; i < MOVIE_ENTRIES; i++) if (!strcmp(name, NAMES[i])) return ENTRIES[i];
    /* aliases: the base-object constructor and the complete-object destructor share code with the entries above */
    if (!strcmp(name, "_ZN5movie7DecoderC2ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")) return h_ctor;
    if (!strcmp(name, "_ZN5movie7DecoderD1Ev")) return h_d2;
    return NULL;
}
#endif   /* libvpx */
#endif
#endif
#endif
#endif
#endif
#endif
