/* Exercise real PCM -> submix -> splitter -> submix -> stereo output, without a device or game data. */
#define AUDIO_MIXER_TEST_HOOKS 1
#include "../../runtime/audio_mixer.c"
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

_Noreturn void runtime_fail(const char *s) { fprintf(stderr, "probe failure: %s\n", s); exit(2); }
void *ipc_guest(uint64_t at, uint64_t n) { (void)n; return (void *)(uintptr_t)at; }
void dm_guest_write_prepare(void *p, size_t n) { (void)p; (void)n; }
int audio_buffer_empty(const AudrenWaveBuffer *b) { return !b->address || !b->size || b->end <= b->start; }
const void *ipc_arg(const IpcRequest *r, uint32_t a, uint32_t n) { (void)r; (void)a; (void)n; runtime_fail("unexpected IPC"); }
void ipc_out(IpcResponse *r, const void *p, uint32_t n) { (void)r; (void)p; (void)n; runtime_fail("unexpected IPC"); }
_Noreturn void ipc_unimplemented(const IpcSession *s, const IpcRequest *r) { (void)s; (void)r; runtime_fail("unexpected IPC"); }
uint32_t runtime_event_new(void) { return 1; }
uint32_t runtime_event_readable(uint32_t h) { return h; }
#if AUDIO_HAS_SPATIAL
/* Stand-in system spatial handle for deterministic route-teardown and 20-failure fallback checks without audio hardware. */
typedef struct {
    AudioSpatialRead read;
    AudioSpatialFailed on_fail;
    void *ctx;
    unsigned block;
    pthread_t thread;
    int threaded;
    _Atomic int stop, started;
} FakeSystemSpatial;
static int g_fake_spatial_avail;
static int g_fake_spatial_threaded;
static int g_fake_spatial_opens, g_fake_spatial_closes, g_fake_spatial_device_changes;
static int g_fake_close_consumer_violation;
static FakeSystemSpatial *g_last_fake_spatial;
static void *fake_spatial_feeder(void *p) {
    FakeSystemSpatial *fs = p;
    float buf[240 * 6];
    atomic_store_explicit(&fs->started, 1, memory_order_release);
    while (!atomic_load_explicit(&fs->stop, memory_order_acquire)) {
        Mixer *m = fs->ctx;
        if (!atomic_load_explicit(&m->consumer, memory_order_acquire))
            g_fake_close_consumer_violation = 1;
        fs->read(fs->ctx, buf, fs->block);
        struct timespec ts = {0, 500000};
        nanosleep(&ts, NULL);
    }
    /* Final read before thread exit: m->consumer must still be 1 until join completes. */
    Mixer *m = fs->ctx;
    if (!atomic_load_explicit(&m->consumer, memory_order_acquire))
        g_fake_close_consumer_violation = 1;
    fs->read(fs->ctx, buf, fs->block);
    return NULL;
}
void *audio_system_spatial_open(int rate, int channels, unsigned block, int lead_ms, float gain,
                                AudioSpatialRead read, AudioSpatialFailed on_fail, void *ctx) {
    (void)rate; (void)channels; (void)lead_ms; (void)gain;
    if (!g_fake_spatial_avail) return NULL;
    Mixer *m = ctx;
    if (!atomic_load_explicit(&m->consumer, memory_order_acquire) || !m->spatial_routing || m->out_ch != 6)
        g_fake_close_consumer_violation = 1;   /* consumer, spatial_routing and out_ch must be set before feeder starts */
    FakeSystemSpatial *fs = calloc(1, sizeof *fs);
    fs->read = read; fs->on_fail = on_fail; fs->ctx = ctx; fs->block = block;
    g_fake_spatial_opens++;
    g_last_fake_spatial = fs;
    if (g_fake_spatial_threaded) {
        if (pthread_create(&fs->thread, NULL, fake_spatial_feeder, fs) != 0) runtime_fail("fake feeder pthread");
        fs->threaded = 1;
        while (!atomic_load_explicit(&fs->started, memory_order_acquire)) {
            struct timespec ts = {0, 200000};
            nanosleep(&ts, NULL);
        }
    }
    return fs;
}
void audio_system_spatial_device_changed(void *handle) {
    if (handle) g_fake_spatial_device_changes++;
}
void audio_system_spatial_close(void *handle) {
    FakeSystemSpatial *fs = handle;
    if (!fs) return;
    Mixer *m = fs->ctx;
    if (!atomic_load_explicit(&m->consumer, memory_order_acquire))
        g_fake_close_consumer_violation = 1;
    atomic_store_explicit(&fs->stop, 1, memory_order_release);
    if (fs->threaded) pthread_join(fs->thread, NULL);
    if (!atomic_load_explicit(&m->consumer, memory_order_acquire))
        g_fake_close_consumer_violation = 1;
    g_fake_spatial_closes++;
    if (g_last_fake_spatial == fs) g_last_fake_spatial = NULL;
    free(fs);
}
int audio_system_spatial_available(void) { return g_fake_spatial_avail; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
#endif

static void splitter(Mixer *m, int id, int destination_id, int mix, float volume) {
    m->split[id].ndest = 1;
    m->split[id].ids = calloc(1, sizeof(int));
    m->split[id].ids[0] = destination_id;
    m->dest[destination_id].used = 1;
    m->dest[destination_id].dest = mix;
    m->dest[destination_id].vol[0] = volume;
}

static int run_case(int scenario) {
    int16_t pcm[16];
    for (int k = 0; k < 16; ++k) pcm[k] = (int16_t)((k - 8) * 512);
    AudioRenderer r = {.param = {.sample_rate=48000, .sample_count=16, .mix_buffer_count=8,
        .voice_count=1, .sink_count=1, .submix_count=3, .splitter_count=2, .splitter_destination_count=3},
        .revision=0x3f564552u};
    r.voices = calloc(1, sizeof *r.voices); r.channels = calloc(6, sizeof *r.channels);
    r.effects = calloc(1, sizeof *r.effects); r.mixes = calloc(4, sizeof *r.mixes);
    r.sinks = calloc(1, sizeof *r.sinks);
    for (int i = 0; i < 4; ++i) r.mixes[i] = (AudrenMixIn){.volume=1, .buffer_count=i?1:2,
        .in_use=1, .dest_mix_id=0, .dest_splitter_id=SPLITTER_UNUSED};
    r.mixes[1].mix[0][0] = 1; r.mixes[1].mix[0][1] = .5f;
    r.mixes[2].dest_mix_id = 1; r.mixes[2].mix[0][0] = 1;
    r.mixes[3].dest_mix_id = 2; r.mixes[3].mix[0][0] = 1;
    r.channels[0].mix[0] = 1;
    r.sinks[0] = (AudrenSinkIn){.type=SINK_DEVICE, .in_use=1, .input_count=2, .inputs={0,1}};
    *r.voices = (ServerVoice){.in={.in_use=1, .sample_rate=48000, .sample_format=FMT_PCM16,
        .channel_count=1, .pitch=1, .volume=1, .mix_id=scenario>=2?3:2,
        .splitter_id=SPLITTER_UNUSED}, .state=SV_STARTED, .valid={1}};
    r.voices[0].buffers[0] = (AudrenWaveBuffer){.address=(uintptr_t)pcm, .size=sizeof pcm, .end=16};
    audio_mixer_open(&r);
    Mixer *m = r.mixer;
    float gain = 1;
    if (scenario >= 1) {
        r.mixes[2].dest_mix_id = -1; r.mixes[2].dest_splitter_id = 0;
        splitter(m, 0, 0, 1, 1);
    }
    if (scenario >= 2) {
        r.mixes[3].dest_mix_id = -1; r.mixes[3].dest_splitter_id = 1;
        splitter(m, 1, 1, 2, 1);
    }
    if (scenario == 3) {
        m->split[1].ndest = 2;
        m->split[1].ids = realloc(m->split[1].ids, 2*sizeof(int));
        m->split[1].ids[1] = 2;
        m->dest[2].used = 1; m->dest[2].dest = 1; m->dest[2].vol[0] = .5f;
        gain = 1.5f;
    }
    audio_mixer_render(&r, 16.0/48000);
    float output[32];
    if (audio_mixer_read(&r, output, 16) != 16) runtime_fail("no output frames");
    int failed = 0;
    for (int k = 0; k < 16; ++k) for (int c = 0; c < 2; ++c) {
        float want = pcm[k]/32768.f * gain * (c?.5f:1.f);
        if (!isfinite(output[k*2+c]) || fabsf(output[k*2+c]-want)>1e-6f) {
            if (!failed) fprintf(stderr, "route %d frame %d channel %d: got %.7f expected %.7f\n", scenario,k,c,output[k*2+c],want);
            failed = 1;
        }
    }
    audio_mixer_close(&r);
    free(r.voices); free(r.channels); free(r.effects); free(r.mixes); free(r.sinks);
    return failed;
}

/* Exercise the production decoder too: the metadata cursor and decoded samples must agree at EOS. Independent PCM
   buffers make an accidental read into the next stream visible, even when the renderer's consumed count looks right. */
static int eos_samples(void) {
    int16_t first[100], second[480];
    for (int i = 0; i < 100; i++) first[i] = 8192;
    for (int i = 0; i < 480; i++) second[i] = -16384;
    AudioRenderer r = {.param = {.sample_rate = 48000}};
    ServerVoice v = {.in = {.sample_format = FMT_PCM16, .sample_rate = 48000, .channel_count = 1, .pitch = 1},
        .valid = {1, 1}, .adpcm = {.buffer = -1}};
    v.buffers[0] = (AudrenWaveBuffer){.address = (uintptr_t)first, .size = sizeof first, .end = 100, .end_of_stream = 1};
    v.buffers[1] = (AudrenWaveBuffer){.address = (uintptr_t)second, .size = sizeof second, .end = 480};
    float out[6][MAX_FRAME] = {{0}};
    int failed = 0;
    for (int scenario = 0; scenario < 3; scenario++) {
        v.buffers[0].end_of_stream = scenario != 1;
        v.buffers[0].loop = scenario == 2; v.buffers[0].loop_count = -1;
        voice_render(&r, &v, out, 240);
        for (int i = 0; i < 240; i++) {
            float want = i < 100 || scenario == 2 ? .25f : scenario == 1 || AUDIO_EOS_PLAYS_ON ? -.5f : 0;
            if (fabsf(out[0][i] - want) > 1e-6f) {
                fprintf(stderr, "EOS samples scenario %d sample %d: %g != %g\n", scenario, i, out[0][i], want);
                failed = 1; break;
            }
        }
    }
    /* An empty EOS encountered after a partial buffer has the same boundary as a non-empty EOS. */
    v.buffers[0].loop = 0; v.buffers[0].end_of_stream = 0;
    v.buffers[2] = v.buffers[1]; v.buffers[1] = (AudrenWaveBuffer){.end_of_stream = 1}; v.valid[2] = 1;
    voice_render(&r, &v, out, 240);
    for (int i = 0; i < 240; i++) {
        float want = i < 100 ? .25f : AUDIO_EOS_PLAYS_ON ? -.5f : 0;
        if (fabsf(out[0][i] - want) > 1e-6f) { failed = 1; fprintf(stderr, "empty EOS sample %d\n", i); break; }
    }
    puts("4 EOS sample paths checked (stream boundary, continuous, loop, empty EOS)");
    return failed;
}

static int run_case_51(void) {
    setenv("TOTK_AUDIO_CHANNELS", "6", 1);
    int16_t pcm[16];
    for (int k = 0; k < 16; ++k) pcm[k] = (int16_t)((k - 8) * 512);
    AudioRenderer r = {.param = {.sample_rate = 48000, .sample_count = 16, .mix_buffer_count = 8,
        .voice_count = 1, .sink_count = 1, .submix_count = 1, .splitter_count = 0, .splitter_destination_count = 0},
        .revision = 0x3f564552u};
    r.voices = calloc(1, sizeof *r.voices); r.channels = calloc(6, sizeof *r.channels);
    r.effects = calloc(1, sizeof *r.effects); r.mixes = calloc(1, sizeof *r.mixes);
    r.sinks = calloc(1, sizeof *r.sinks);
    r.mixes[0] = (AudrenMixIn){.volume = 1, .buffer_count = 6, .in_use = 1, .dest_mix_id = -1, .dest_splitter_id = SPLITTER_UNUSED};
    r.sinks[0] = (AudrenSinkIn){.type = SINK_DEVICE, .in_use = 1, .input_count = 6, .inputs = {0, 1, 2, 3, 4, 5}};
    *r.voices = (ServerVoice){.in = {.in_use = 1, .sample_rate = 48000, .sample_format = FMT_PCM16,
        .channel_count = 1, .pitch = 1, .volume = 1, .mix_id = 0,
        .splitter_id = SPLITTER_UNUSED}, .state = SV_STARTED, .valid = {1}};
    r.voices[0].buffers[0] = (AudrenWaveBuffer){.address = (uintptr_t)pcm, .size = sizeof pcm, .end = 16};
    /* Route discrete channels: Center (2) at 0.5, LFE (3) at 0.25, Surround Left (4) at 0.75 */
    r.channels[0].mix[2] = 0.5f;
    r.channels[0].mix[3] = 0.25f;
    r.channels[0].mix[4] = 0.75f;
    audio_mixer_open(&r);
    audio_mixer_render(&r, 16.0 / 48000);
    float output[16 * 6];
    if (audio_mixer_read(&r, output, 16) != 16) runtime_fail("no 5.1 output frames");
    int failed = 0;
    for (int k = 0; k < 16; ++k) {
        float base = pcm[k] / 32768.f;
        float want_c = base * 0.5f;
        float want_lfe = base * 0.25f;
        float want_sl = base * 0.75f;
        if (fabsf(output[k * 6 + 0] - 0.0f) > 1e-6f || fabsf(output[k * 6 + 1] - 0.0f) > 1e-6f ||
            fabsf(output[k * 6 + 2] - want_c) > 1e-6f || fabsf(output[k * 6 + 3] - want_lfe) > 1e-6f ||
            fabsf(output[k * 6 + 4] - want_sl) > 1e-6f || fabsf(output[k * 6 + 5] - 0.0f) > 1e-6f) {
            if (!failed) fprintf(stderr, "5.1 route frame %d: got C=%.7f LFE=%.7f SL=%.7f, want %.7f %.7f %.7f\n",
                                 k, output[k * 6 + 2], output[k * 6 + 3], output[k * 6 + 4], want_c, want_lfe, want_sl);
            failed = 1;
        }
    }
    audio_mixer_close(&r);
    free(r.voices); free(r.channels); free(r.effects); free(r.mixes); free(r.sinks);
    unsetenv("TOTK_AUDIO_CHANNELS");
    return failed;
}

/* Deterministic VR tap probe state. */
static int g_tap_calls, g_tap_mute, g_tap_rate;
static unsigned g_tap_frames;
static float g_tap_first[2];
static void probe_vr_tap(float *out, unsigned frames, int rate) {
    g_tap_calls++;
    g_tap_frames = frames;
    g_tap_rate = rate;
    if (frames > 0) { g_tap_first[0] = out[0]; g_tap_first[1] = out[1]; }
    if (g_tap_mute) memset(out, 0, (size_t)frames * 2 * sizeof(float));
}

/* Handoff race fault-injection state (Finding 2): pauses output_push right after it observed consumer==0 and updated wr,
   so another thread can activate a new consumer and reset rd while output_push is mid-flight. */
static _Atomic int g_handoff_hook_armed, g_handoff_hook_entered;
static void handoff_race_hook(Mixer *m) {
    (void)m;
    if (atomic_exchange_explicit(&g_handoff_hook_armed, 0, memory_order_seq_cst)) {
        atomic_store_explicit(&g_handoff_hook_entered, 1, memory_order_seq_cst);
        struct timespec ts = {0, 10000000};   /* 10 ms: let consumer_activate run concurrently */
        nanosleep(&ts, NULL);
    }
}
typedef struct { Mixer *m; const float *src; } PushThreadArg;
static void *single_push_thread(void *p) {
    PushThreadArg *a = p;
    output_push(a->m, a->src, 240);
    return NULL;
}

/* Legacy VR tap (2ch and 6ch retention + muting across all active channels) and consumer_activate handoff serialization,
   exercised in both spatial and non-spatial builds. */
static int legacy_vr_and_handoff(void) {
    int failed = 0;
    runtime_audio_hold(0);
    Mixer *m = calloc(1, sizeof *m);
    m->frame = 240; m->rate = 48000;
    atomic_store(&m->playing, 1);
    atomic_store(&m->fold[0], 0.5f); atomic_store(&m->fold[1], 0.25f); atomic_store(&m->fold[2], 0.125f);
    float two[240 * 2], six[240 * 6], lfe_only[240 * 6], out[512 * 6];
    for (int k = 0; k < 240; k++) {
        two[2 * k] = 0.3f; two[2 * k + 1] = -0.4f;
        const float f[6] = {0.1f, 0.2f, 0.4f, 0.9f, 0.8f, -0.8f};
        memcpy(&six[6 * k], f, sizeof f);
        const float lf[6] = {0.0f, 0.0f, 0.0f, 0.9f, 0.0f, 0.0f};
        memcpy(&lfe_only[6 * k], lf, sizeof lf);
    }
    float fold_l = 0.5f * 0.1f + 0.25f * 0.4f + 0.125f * 0.8f;
    float fold_r = 0.5f * 0.2f + 0.25f * 0.4f - 0.125f * 0.8f;

    atomic_store_explicit(&runtime_audio_tap, probe_vr_tap, memory_order_release);
    /* 1. Legacy 2ch retain & mute. */
    m->channels = 2; m->out_ch = 2; consumer_activate(m);
    AudioBufferList io2 = {1, {{2, sizeof out, out}}};
    for (int n = 0; n < 8; n++) output_push(m, two, 240);
    g_tap_calls = 0; g_tap_mute = 0;
    pull(m, NULL, NULL, 0, 240, &io2);
    if (g_tap_calls != 1 || fabsf(out[0] - 0.3f) > 1e-6f || fabsf(out[1] + 0.4f) > 1e-6f) {
        fprintf(stderr, "VR tap legacy 2ch retain failed\n"); failed = 1;
    }
    g_tap_calls = 0; g_tap_mute = 1;
    pull(m, NULL, NULL, 0, 240, &io2);
    for (int k = 0; k < 240 * 2; k++) if (out[k] != 0.0f) {
        fprintf(stderr, "VR tap legacy 2ch mute left sample %d nonzero\n", k); failed = 1; break;
    }

    /* 2. Legacy 6ch retain (including LFE-only frames) & mute (all 6/6 channels zeroed, not 2/6). */
    consumer_deactivate(m);
    m->channels = 6; m->out_ch = 6; consumer_activate(m);
    AudioBufferList io6 = {1, {{6, sizeof out, out}}};
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 0;
    pull(m, NULL, NULL, 0, 240, &io6);
    if (g_tap_calls != 1 || g_tap_frames != 240 || g_tap_rate != 48000 ||
        fabsf(g_tap_first[0] - fold_l) > 1e-6f || fabsf(g_tap_first[1] - fold_r) > 1e-6f) {
        fprintf(stderr, "VR tap legacy 6ch fold failed (calls=%d first=%g,%g want=%g,%g)\n",
                g_tap_calls, g_tap_first[0], g_tap_first[1], fold_l, fold_r);
        failed = 1;
    }
    for (int k = 0; k < 240 * 6; k++) if (fabsf(out[k] - six[k]) > 1e-6f) {
        fprintf(stderr, "VR tap legacy 6ch retain altered channel sample %d (%g != %g)\n", k, out[k], six[k]);
        failed = 1; break;
    }
    g_tap_calls = 0; g_tap_mute = 1;
    pull(m, NULL, NULL, 0, 240, &io6);
    for (int k = 0; k < 240 * 6; k++) if (out[k] != 0.0f) {
        fprintf(stderr, "VR tap legacy 6ch mute left sample %d (%g) unmuted\n", k, out[k]);
        failed = 1; break;
    }
    /* LFE-only 6ch frame: folded stereo is 0.0f, but retain (g_tap_mute=0) must still preserve LFE=0.9f! */
    consumer_activate(m);
    for (int n = 0; n < 8; n++) output_push(m, lfe_only, 240);
    g_tap_calls = 0; g_tap_mute = 0;
    pull(m, NULL, NULL, 0, 240, &io6);
    if (g_tap_calls != 1 || fabsf(g_tap_first[0]) > 1e-6f || fabsf(g_tap_first[1]) > 1e-6f ||
        fabsf(out[3] - 0.9f) > 1e-6f || fabsf(out[6 * 239 + 3] - 0.9f) > 1e-6f) {
        fprintf(stderr, "VR tap legacy 6ch LFE-only retain failed (LFE=%g)\n", out[3]);
        failed = 1;
    }
    atomic_store_explicit(&runtime_audio_tap, NULL, memory_order_release);

    /* 3. Deterministic barrier-injected output_push(!consumer) vs consumer_activate() reopen race. */
    consumer_deactivate(m);
    atomic_store(&m->wr, 2400); atomic_store(&m->rd, 2400);
    g_test_push_noconsumer_hook = handoff_race_hook;
    atomic_store(&g_handoff_hook_entered, 0);
    atomic_store(&g_handoff_hook_armed, 1);
    PushThreadArg parg = {m, six};
    pthread_t pt;
    if (pthread_create(&pt, NULL, single_push_thread, &parg) != 0) runtime_fail("pthread");
    while (!atomic_load_explicit(&g_handoff_hook_entered, memory_order_seq_cst)) sched_yield();
    /* output_push has already observed consumer==0 and written wr=2640, and is sleeping before its rd write.
       Activating a new consumer must serialize cleanly so rd is never clobbered after activation. */
    consumer_activate(m);
    pthread_join(pt, NULL);
    g_test_push_noconsumer_hook = NULL;
    if (atomic_load(&m->wr) != 2640 || atomic_load(&m->rd) != 2640 || atomic_load(&m->consumer) != 1) {
        fprintf(stderr, "handoff barrier race: wr=%llu rd=%llu consumer=%d\n",
                (unsigned long long)atomic_load(&m->wr), (unsigned long long)atomic_load(&m->rd), atomic_load(&m->consumer));
        failed = 1;
    }
    for (int n = 0; n < 4; n++) output_push(m, six, 240);   /* 960 frames for prefill */
    pull(m, NULL, NULL, 0, 240, &io6);
    if (!m->ready || atomic_load(&m->rd) != 2880) {
        fprintf(stderr, "post-handoff pull failed: ready=%d rd=%llu\n", m->ready, (unsigned long long)atomic_load(&m->rd));
        failed = 1;
    }
    free(m);
    if (!failed) puts("legacy VR tap (2ch/6ch retain+mute) and consumer handoff serialization passed");
    return failed;
}

#if AUDIO_HAS_SPATIAL
static _Atomic int g_stress_stop, g_stress_bad;
static void *stress_push_thread(void *p) {
    PushThreadArg *a = p;
    while (!atomic_load_explicit(&g_stress_stop, memory_order_acquire)) {
        output_push(a->m, a->src, 240);
        uint64_t rd = atomic_load_explicit(&a->m->rd, memory_order_seq_cst);
        uint64_t wr = atomic_load_explicit(&a->m->wr, memory_order_seq_cst);
        if (rd > wr) atomic_store(&g_stress_bad, 1);
    }
    return NULL;
}
/* Mock HAL query and direct AudioUnit open for route teardown, 20-failure fallback and device-switch tests. */
static AudioObjectID g_mock_dev_id;
static AudioDeviceInfo g_mock_dev_info;
static int g_mock_direct_ok;
static int mock_query_output(AudioObjectID *id, char *name, size_t name_size, AudioDeviceInfo *out) {
    *id = g_mock_dev_id;
    snprintf(name, name_size, "MockDevice-%u", (unsigned)g_mock_dev_id);
    *out = g_mock_dev_info;
    return 1;
}
static int mock_open_direct(Mixer *m, int out_ch) {
    if (!g_mock_direct_ok) return 0;
    if (!m->spatial_routing) g_fake_close_consumer_violation = 1;   /* spatial_routing must be set before consumer starts */
    m->out_ch = out_ch;
    consumer_activate(m);
    return 1;
}

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Spatial audio's output side without a device: default-off mode, the 5.1 ring folded to stereo in the device callback,
   the 5.1 ring copied as is, semaphore non-accumulation across hold/pause/prefill, route close ordering while a feeder
   thread runs, fallback to stereo after spatial renderer failure + fresh try on device switch, and VR audio tap across
   legacy and all spatial routes. */
static int spatial_output(void) {
    int failed = 0;
    /* 0. Default off: AUDIO_SPATIAL_DEFAULT is AUDIO_SPATIAL_OFF; without env or file spatial_on() stays off. */
    if (AUDIO_SPATIAL_DEFAULT != AUDIO_SPATIAL_OFF) {
        fprintf(stderr, "default off: AUDIO_SPATIAL_DEFAULT is %d, want %d\n", AUDIO_SPATIAL_DEFAULT, AUDIO_SPATIAL_OFF);
        failed = 1;
    }
    unsetenv("TOTK_SPATIAL_AUDIO"); unsetenv("TOTK_AUDIO_OFF");
    if (spatial_on() != AUDIO_SPATIAL_OFF) {
        fprintf(stderr, "default off: spatial_on() returned %d without env or file\n", spatial_on());
        failed = 1;
    }
    setenv("TOTK_AUDIO_OFF", "1", 1);

    runtime_audio_hold(0);   /* the shader warm-up's hold (silent until it ends) does not apply here */
    Mixer *m = calloc(1, sizeof *m);
    m->frame = 240; m->channels = 6; m->out_ch = 2; m->rate = 48000;
    m->route = AUDIO_ROUTE_STEREO;
    atomic_store(&m->consumer, 1); atomic_store(&m->playing, 1);
    atomic_store(&m->fold[0], 0.5f); atomic_store(&m->fold[1], 0.25f); atomic_store(&m->fold[2], 0.125f);
    float six[240 * 6], out[512 * 6];
    for (int k = 0; k < 240; k++) { const float f[6] = {0.1f, 0.2f, 0.4f, 0.9f, 0.8f, -0.8f}; memcpy(&six[6 * k], f, sizeof f); }
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    AudioBufferList io = {1, {{2, sizeof out, out}}};
    pull(m, NULL, NULL, 0, 240, &io);
    float l = 0.5f * 0.1f + 0.25f * 0.4f + 0.125f * 0.8f, rr = 0.5f * 0.2f + 0.25f * 0.4f - 0.125f * 0.8f;
    for (int k = 0; k < 240; k++) if (fabsf(out[2 * k] - l) > 1e-6f || fabsf(out[2 * k + 1] - rr) > 1e-6f) {
        fprintf(stderr, "stereo fold frame %d: %g %g, want %g %g\n", k, out[2 * k], out[2 * k + 1], l, rr); failed = 1; break;
    }
    m->route = AUDIO_ROUTE_SURROUND; m->out_ch = 6; io.mBuffers[0].mNumberChannels = 6;
    pull(m, NULL, NULL, 0, 240, &io);
    for (int k = 0; k < 240 * 6; k++) if (out[k] != six[k]) { fprintf(stderr, "5.1 copy sample %d\n", k); failed = 1; break; }

    /* 3. Pacing & semaphore non-accumulation: warm-up hold, pause and prefill must never accumulate semaphore tokens. */
    if (semaphore_create(mach_task_self(), &m->pace_sem, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) runtime_fail("semaphore");
    m->pace_sem_ok = m->paced = 1; atomic_store(&m->period, 240u);
    AudioRenderer r = {.mixer = m};
    mach_timespec_t zero_wait = {0, 0};

    runtime_audio_hold(1);
    for (int i = 0; i < 500; i++) pull(m, NULL, NULL, 0, 240, &io);
    if (semaphore_timedwait(m->pace_sem, zero_wait) == KERN_SUCCESS) {
        fprintf(stderr, "pacing: semaphore accumulated tokens during warm-up hold\n"); failed = 1;
    }
    runtime_audio_hold(0);

    atomic_store(&m->playing, 0);
    for (int i = 0; i < 500; i++) pull(m, NULL, NULL, 0, 240, &io);
    if (semaphore_timedwait(m->pace_sem, zero_wait) == KERN_SUCCESS) {
        fprintf(stderr, "pacing: semaphore accumulated tokens while paused\n"); failed = 1;
    }
    atomic_store(&m->playing, 1);

    /* Prefill path (have < prefill, !m->ready): must not signal semaphore either. */
    m->ready = 0; atomic_store(&m->rd, atomic_load(&m->wr));
    for (int i = 0; i < 500; i++) pull(m, NULL, NULL, 0, 240, &io);
    if (semaphore_timedwait(m->pace_sem, zero_wait) == KERN_SUCCESS) {
        fprintf(stderr, "pacing: semaphore accumulated tokens during prefill wait\n"); failed = 1;
    }

    if (audio_mixer_pace(&r) != 1) { fprintf(stderr, "pacing: an empty ring should render now\n"); failed = 1; }
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    /* After 1,500 non-waiting callbacks above, a stalled full ring must genuinely block for (AUDIO_PACE_STALL + 1)
       timeouts (~40 ms at 10 ms/timeout), not spin through accumulated semaphore tokens instantly. */
    uint64_t t0 = monotonic_ns();
    if (audio_mixer_pace(&r) != 0 || !m->pace.stalled) {
        fprintf(stderr, "pacing: a stalled consumer should fall back to the wall clock\n"); failed = 1;
    }
    uint64_t elapsed_ms = (monotonic_ns() - t0) / 1000000ull;
    if (elapsed_ms < 25) {
        fprintf(stderr, "pacing: stalled wait returned in %llu ms (spurious semaphore tokens?)\n",
                (unsigned long long)elapsed_ms);
        failed = 1;
    }
    pull(m, NULL, NULL, 0, 240, &io);   /* the consumer moves: paced again once there is room */
    while (atomic_load(&m->wr) - atomic_load(&m->rd) > 960) pull(m, NULL, NULL, 0, 240, &io);
    if (audio_mixer_pace(&r) != 1 || m->pace.stalled) { fprintf(stderr, "pacing: the consumer moved, room in the ring: render\n"); failed = 1; }

    /* 3b. Zero prefill (TOTK_AUDIO_PREFILL_MS=0) with 240-sample guest frames and 512-sample device buffer:
       must render 3 frames (720 >= 512) immediately with 0 timeouts/stalls and start playback on the first 512 pull. */
    g_test_prefill_blocks = 0;
    atomic_store(&m->period, 512u);
    m->ready = 0;
    atomic_store(&m->rd, atomic_load(&m->wr));
    m->pace = (AudioPace){.last_rd = atomic_load(&m->rd)};
    uint64_t underruns_before = atomic_load(&m->underruns);
    uint64_t zp_t0 = monotonic_ns();
    for (int f = 0; f < 3; f++) {
        if (audio_mixer_pace(&r) != 1 || m->pace.timeouts != 0 || m->pace.stalled != 0) {
            fprintf(stderr, "zero-prefill 240/512 stalled early at frame %d (timeouts=%d stalled=%d)\n",
                    f, m->pace.timeouts, m->pace.stalled);
            failed = 1;
        }
        output_push(m, six, 240);
    }
    uint64_t zp_ms = (monotonic_ns() - zp_t0) / 1000000ull;
    if (zp_ms >= 20 || atomic_load(&m->wr) - atomic_load(&m->rd) != 720) {
        fprintf(stderr, "zero-prefill 240/512 initial fill took %llu ms or wrong backlog %llu\n",
                (unsigned long long)zp_ms, (unsigned long long)(atomic_load(&m->wr) - atomic_load(&m->rd)));
        failed = 1;
    }
    pull(m, NULL, NULL, 0, 512, &io);
    if (!m->ready || atomic_load(&m->underruns) != underruns_before ||
        atomic_load(&m->wr) - atomic_load(&m->rd) != 208) {
        fprintf(stderr, "zero-prefill 240/512 first 512 pull failed: ready=%d underruns=%llu->%llu backlog=%llu\n",
                m->ready, (unsigned long long)underruns_before, (unsigned long long)atomic_load(&m->underruns),
                (unsigned long long)(atomic_load(&m->wr) - atomic_load(&m->rd)));
        failed = 1;
    }
    g_test_prefill_blocks = -1;
    atomic_store(&m->period, 240u);

    /* 4. VR audio tap compatibility: legacy 6-ch retain & mute + spatial fold across stereo, surround, speaker-spatial and system-spatial. */
    atomic_store_explicit(&runtime_audio_tap, probe_vr_tap, memory_order_release);
    /* Legacy 6-ch: folds 5.1 -> stereo for the tap; retain preserves all 6 channels, mute zeroes all 6/6 channels,
       and !spatial_routing does not schedule a spatial route rebuild. */
    m->spatial_routing = 0; m->route = AUDIO_ROUTE_LEGACY; m->channels = 6; m->out_ch = 6; io.mBuffers[0].mNumberChannels = 6;
    atomic_store(&m->tap_rebuilt, 0);
    m->ready = 0; atomic_store(&m->rd, atomic_load(&m->wr));
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 0;
    pull(m, NULL, NULL, 0, 240, &io);
    if (g_tap_calls != 1 || g_tap_frames != 240 || g_tap_rate != 48000 ||
        fabsf(g_tap_first[0] - l) > 1e-6f || fabsf(g_tap_first[1] - rr) > 1e-6f ||
        atomic_load(&m->tap_rebuilt)) {
        fprintf(stderr, "VR tap legacy 6ch fold failed (calls=%d first=%g,%g rebuilt=%d)\n",
                g_tap_calls, g_tap_first[0], g_tap_first[1], atomic_load(&m->tap_rebuilt));
        failed = 1;
    }
    for (int k = 0; k < 240 * 6; k++) if (fabsf(out[k] - six[k]) > 1e-6f) {
        fprintf(stderr, "VR tap legacy 6ch retain failed at %d\n", k); failed = 1; break;
    }
    g_tap_calls = 0; g_tap_mute = 1;
    pull(m, NULL, NULL, 0, 240, &io);
    for (int k = 0; k < 240 * 6; k++) if (out[k] != 0.0f) {
        fprintf(stderr, "VR tap legacy 6ch mute left sample %d nonzero\n", k); failed = 1; break;
    }
    /* Spatial stereo route: folded stereo passed to tap, mute zeroes output. */
    m->spatial_routing = 1; m->route = AUDIO_ROUTE_STEREO; m->out_ch = 2; io.mBuffers[0].mNumberChannels = 2;
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 1;
    pull(m, NULL, NULL, 0, 240, &io);
    if (g_tap_calls != 1 || fabsf(g_tap_first[0] - l) > 1e-6f || fabsf(g_tap_first[1] - rr) > 1e-6f ||
        out[0] != 0.0f || out[1] != 0.0f) {
        fprintf(stderr, "VR tap spatial stereo failed\n"); failed = 1;
    }
    /* Spatial surround route (tap installed after route opened): retain keeps all 6 channels; mute zeroes all 6 channels incl. LFE. */
    m->route = AUDIO_ROUTE_SURROUND; m->out_ch = 6; io.mBuffers[0].mNumberChannels = 6;
    atomic_store(&m->tap_rebuilt, 0);
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 0;
    pull(m, NULL, NULL, 0, 240, &io);
    for (int k = 0; k < 240 * 6; k++) if (fabsf(out[k] - six[k]) > 1e-6f) {
        fprintf(stderr, "VR tap surround retain altered sample %d\n", k); failed = 1; break;
    }
    g_tap_calls = 0; g_tap_mute = 1;
    pull(m, NULL, NULL, 0, 240, &io);
    if (g_tap_calls != 1 || fabsf(g_tap_first[0] - l) > 1e-6f || fabsf(g_tap_first[1] - rr) > 1e-6f ||
        !atomic_load(&m->tap_rebuilt)) {
        fprintf(stderr, "VR tap spatial surround fold failed\n"); failed = 1;
    }
    for (int k = 0; k < 240 * 6; k++) if (out[k] != 0.0f) { fprintf(stderr, "VR tap surround did not mute sample %d\n", k); failed = 1; break; }
    /* Spatial speaker-spatial route (spatial_in_pull): folds 5.1 -> stereo for tap; mute zeroes all 6 buses. */
    float bus_buf[6][240];
    struct { UInt32 mNumberBuffers; AudioBuffer mBuffers[6]; } spk_io = {.mNumberBuffers = 6};
    for (int c = 0; c < 6; c++) spk_io.mBuffers[c] = (AudioBuffer){1, sizeof bus_buf[c], bus_buf[c]};
    m->route = AUDIO_ROUTE_SPEAKER_SPATIAL; m->out_ch = 6;
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 1;
    spatial_in_pull(m, NULL, NULL, 0, 240, (AudioBufferList *)&spk_io);
    if (g_tap_calls != 1 || fabsf(g_tap_first[0] - l) > 1e-6f || fabsf(g_tap_first[1] - rr) > 1e-6f) {
        fprintf(stderr, "VR tap speaker-spatial fold failed\n"); failed = 1;
    }
    for (int c = 0; c < 6; c++) for (int k = 0; k < 240; k++) if (bus_buf[c][k] != 0.0f) {
        fprintf(stderr, "VR tap speaker-spatial did not mute bus %d sample %d\n", c, k); failed = 1; c = 6; break;
    }
    /* Spatial system-spatial route (system_spatial_read): folds 5.1 -> stereo for tap and mutes feeder output when tap mutes. */
    m->route = AUDIO_ROUTE_SYSTEM_SPATIAL; m->out_ch = 6;
    for (int n = 0; n < 8; n++) output_push(m, six, 240);
    g_tap_calls = 0; g_tap_mute = 1;
    system_spatial_read(m, out, 240);
    if (g_tap_calls != 1 || fabsf(g_tap_first[0] - l) > 1e-6f || fabsf(g_tap_first[1] - rr) > 1e-6f) {
        fprintf(stderr, "VR tap system-spatial fold failed\n"); failed = 1;
    }
    for (int k = 0; k < 240 * 6; k++) if (out[k] != 0.0f) { fprintf(stderr, "VR tap system-spatial did not mute sample %d\n", k); failed = 1; break; }
    atomic_store_explicit(&runtime_audio_tap, NULL, memory_order_release);

    /* 1 & 2. Route teardown concurrency invariant (join feeder BEFORE clearing consumer) + 20-failure feeder fallback & device switch. */
    g_test_query_output = mock_query_output;
    g_test_open_direct = mock_open_direct;
    g_fake_spatial_avail = 1;
    g_fake_spatial_threaded = 1;
    g_fake_spatial_opens = g_fake_spatial_closes = g_fake_close_consumer_violation = 0;
    g_mock_dev_id = 101;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_TRANSPORT_BLUETOOTH, .channels = 2};
    g_mock_direct_ok = 1;
    atomic_store(&m->consumer, 0);
    pthread_mutex_lock(&g_out_mu);
    g_out[0] = m;
    output_open_route(m, "probe airpods");
    pthread_mutex_unlock(&g_out_mu);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || atomic_load(&m->consumer) != 1 || !m->system_spatial) {
        fprintf(stderr, "route open: expected system-spatial with consumer=1\n"); failed = 1;
    }
    /* Push frames concurrently while the live feeder thread reads from the ring, then close route. */
    for (int n = 0; n < 16; n++) {
        output_push(m, six, 240);
        struct timespec ts = {0, 300000};
        nanosleep(&ts, NULL);
    }
    pthread_mutex_lock(&g_out_mu);
    output_close_route(m);
    pthread_mutex_unlock(&g_out_mu);
    if (g_fake_close_consumer_violation || atomic_load(&m->consumer) != 0 || m->system_spatial != NULL) {
        fprintf(stderr, "output_close_route race: violation=%d consumer=%d\n",
                g_fake_close_consumer_violation, atomic_load(&m->consumer));
        failed = 1;
    }

    /* Re-open system-spatial on device 101, then simulate the feeder giving up after 20 consecutive failures:
       must downgrade to stereo (consumer=1, not silent), and if stereo also fails must clear consumer=0; switching
       to another Bluetooth device (202) must clear spatial_blocked and open a fresh system-spatial route. */
    g_fake_spatial_threaded = 0;
    pthread_mutex_lock(&g_out_mu);
    output_open_route(m, "probe airpods 2");
    pthread_mutex_unlock(&g_out_mu);
    if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || !g_last_fake_spatial) {
        fprintf(stderr, "route reopen: expected system-spatial\n"); failed = 1;
    } else {
        g_last_fake_spatial->on_fail(g_last_fake_spatial->ctx);   /* feeder gave up */
        output_route_changed(NULL);
        if (m->route != AUDIO_ROUTE_STEREO || m->out_ch != 2 || atomic_load(&m->consumer) != 1 ||
            m->system_spatial != NULL || !m->spatial_blocked) {
            fprintf(stderr, "feeder failure fallback: got route=%s out_ch=%d consumer=%d blocked=%d\n",
                    audio_route_name(m->route), m->out_ch, atomic_load(&m->consumer), m->spatial_blocked);
            failed = 1;
        }
        /* Switch to a second Bluetooth device (202): must NOT keep a dead route; must open a fresh system-spatial. */
        int opens_before = g_fake_spatial_opens;
        g_mock_dev_id = 202;
        output_route_changed(NULL);
        if (m->route != AUDIO_ROUTE_SYSTEM_SPATIAL || m->device != 202 || m->spatial_blocked ||
            g_fake_spatial_opens != opens_before + 1 || atomic_load(&m->consumer) != 1) {
            fprintf(stderr, "device switch after failure: got route=%s dev=%u blocked=%d opens=%d->%d\n",
                    audio_route_name(m->route), (unsigned)m->device, m->spatial_blocked, opens_before, g_fake_spatial_opens);
            failed = 1;
        }
        /* If both system-spatial and stereo open_direct fail on device 202, consumer must be cleared to 0 (no ring stall). */
        g_mock_direct_ok = 0;
        g_last_fake_spatial->on_fail(g_last_fake_spatial->ctx);
        output_route_changed(NULL);
        if (m->route != AUDIO_ROUTE_NONE || atomic_load(&m->consumer) != 0) {
            fprintf(stderr, "total fallback must clear consumer: route=%s consumer=%d\n",
                    audio_route_name(m->route), atomic_load(&m->consumer));
            failed = 1;
        }
    }
    pthread_mutex_lock(&g_out_mu);
    output_close_route(m);
    g_out[0] = NULL;
    pthread_mutex_unlock(&g_out_mu);
    /* Concurrent route close + reopen racing a continuous output_push thread. */
    g_mock_direct_ok = 1;
    g_mock_dev_id = 303;
    g_mock_dev_info = (AudioDeviceInfo){.present = 1, .transport = AUDIO_FOURCC('u', 's', 'b', ' '), .channels = 2};
    atomic_store(&g_stress_stop, 0);
    atomic_store(&g_stress_bad, 0);
    PushThreadArg sarg = {m, six};
    pthread_t st;
    if (pthread_create(&st, NULL, stress_push_thread, &sarg) != 0) runtime_fail("stress pthread");
    io.mBuffers[0].mNumberChannels = 2;
    for (int iter = 0; iter < 60; iter++) {
        pthread_mutex_lock(&g_out_mu);
        output_close_route(m);
        output_open_route(m, "stress reopen");
        pthread_mutex_unlock(&g_out_mu);
        uint64_t expected_rd = atomic_load_explicit(&m->rd, memory_order_seq_cst);
        struct timespec pause_ts = {0, 200000};   /* 0.2 ms: let stress_push_thread push frames while consumer==1 */
        nanosleep(&pause_ts, NULL);
        if (atomic_load_explicit(&m->rd, memory_order_seq_cst) != expected_rd)
            atomic_store(&g_stress_bad, 1);   /* output_push clobbered consumer-owned rd after reopen! */
        pull(m, NULL, NULL, 0, 240, &io);
        if (atomic_load_explicit(&m->rd, memory_order_seq_cst) < expected_rd)
            atomic_store(&g_stress_bad, 1);
    }
    atomic_store_explicit(&g_stress_stop, 1, memory_order_release);
    pthread_join(st, NULL);
    pthread_mutex_lock(&g_out_mu);
    output_close_route(m);
    pthread_mutex_unlock(&g_out_mu);
    if (atomic_load(&g_stress_bad)) {
        fprintf(stderr, "concurrent route reopen stress saw invalid rd > wr\n");
        failed = 1;
    }

    g_test_query_output = NULL;
    g_test_open_direct = NULL;
    g_fake_spatial_avail = 0;

    /* 5. Route open & spatial flush/rebuild transition smoothness:
       (a) newly activated route smoothly drops spin-up backlog down to prefill on first read with 0 trims/overruns
           and holds device pacing on wall-clock until the first real read;
       (b) mid-playback stall after ready==1 still counts backlog trims;
       (c) spatial priming / flush-rebuild transition drain (frames==0) prevents overruns across >2x RING_FRAMES of
           spin-up / debounce and resumes on fresh audio with 0 overruns, 0 trims, and 0 underruns. */
    float stale6[240 * 6], fresh6[240 * 6], fresh6_b[240 * 6];
    for (int k = 0; k < 240 * 6; k++) { stale6[k] = 0.25f; fresh6[k] = 0.75f; fresh6_b[k] = 0.875f; }
    m->channels = 6; m->out_ch = 6; m->route = AUDIO_ROUTE_SPEAKER_SPATIAL;
    atomic_store(&m->playing, 1);
    atomic_store(&m->period, 240u);
    consumer_activate(m);
    if (!atomic_load(&m->transition) || audio_mixer_pace(&r) != 0) {
        fprintf(stderr, "route transition: expected transition=1 and wall-clock pacing before first read\n");
        failed = 1;
    }
    uint64_t trims0 = atomic_load(&m->trims), trimmed0 = atomic_load(&m->trimmed_frames);
    uint64_t over0 = atomic_load(&m->overruns), under0 = atomic_load(&m->underruns);
    for (int n = 0; n < 20; n++) output_push(m, stale6, 240);   /* 100 ms stale spin-up backlog */
    for (int n = 0; n < 4; n++) output_push(m, fresh6, 240);    /* 20 ms fresh prefill */
    io.mBuffers[0].mNumberChannels = 6;
    pull(m, NULL, NULL, 0, 240, &io);
    if (!m->ready || atomic_load(&m->transition) != 0 || fabsf(out[0] - 0.75f) > 1e-6f ||
        atomic_load(&m->wr) - atomic_load(&m->rd) != 720 ||
        atomic_load(&m->trims) != trims0 || atomic_load(&m->trimmed_frames) != trimmed0 ||
        atomic_load(&m->overruns) != over0 || atomic_load(&m->underruns) != under0) {
        fprintf(stderr, "route open transition smooth reset failed: ready=%d trans=%d out0=%g backlog=%llu trims=%llu->%llu over=%llu->%llu\n",
                m->ready, atomic_load(&m->transition), out[0],
                (unsigned long long)(atomic_load(&m->wr) - atomic_load(&m->rd)),
                (unsigned long long)trims0, (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)over0, (unsigned long long)atomic_load(&m->overruns));
        failed = 1;
    }
    /* Real mid-playback stall while ready==1 and transition==0 must still count backlog trims. */
    for (int n = 0; n < 24; n++) output_push(m, stale6, 240);
    pull(m, NULL, NULL, 0, 240, &io);
    if (atomic_load(&m->trims) != trims0 + 1 || atomic_load(&m->trimmed_frames) <= trimmed0) {
        fprintf(stderr, "mid-playback stall failed to record trim: trims=%llu->%llu\n",
                (unsigned long long)trims0, (unsigned long long)atomic_load(&m->trims));
        failed = 1;
    }
    /* Spatial spin-up & flush-rebuild transition drain across >2x RING_FRAMES (160 x 240 = 38400 frames). */
    m->route = AUDIO_ROUTE_SYSTEM_SPATIAL;
    consumer_activate(m);
    trims0 = atomic_load(&m->trims); trimmed0 = atomic_load(&m->trimmed_frames);
    over0 = atomic_load(&m->overruns); under0 = atomic_load(&m->underruns);
    for (int n = 0; n < 160; n++) {
        output_push(m, stale6, 240);
        if (system_spatial_read(m, out, 0) != 0) failed = 1;
        if (audio_mixer_pace(&r) != 0) {
            fprintf(stderr, "spatial spin-up drain must keep wall-clock pacing\n");
            failed = 1; break;
        }
    }
    for (int n = 0; n < 4; n++) output_push(m, fresh6, 240);
    system_spatial_read(m, out, 240);
    if (!m->ready || atomic_load(&m->transition) != 0 || fabsf(out[0] - 0.75f) > 1e-6f ||
        atomic_load(&m->overruns) != over0 || atomic_load(&m->trims) != trims0 ||
        atomic_load(&m->trimmed_frames) != trimmed0 || atomic_load(&m->underruns) != under0) {
        fprintf(stderr, "spatial spin-up drain failed: ready=%d trans=%d out0=%g over=%llu->%llu trims=%llu->%llu under=%llu->%llu\n",
                m->ready, atomic_load(&m->transition), out[0],
                (unsigned long long)over0, (unsigned long long)atomic_load(&m->overruns),
                (unsigned long long)trims0, (unsigned long long)atomic_load(&m->trims),
                (unsigned long long)under0, (unsigned long long)atomic_load(&m->underruns));
        failed = 1;
    }
    /* Mid-playback automatic flush rebuild transition drain across 120 blocks (> RING_FRAMES) resumes on fresh audio. */
    for (int n = 0; n < 120; n++) {
        output_push(m, stale6, 240);
        (void)system_spatial_read(m, out, 0);
    }
    for (int n = 0; n < 4; n++) output_push(m, fresh6_b, 240);
    system_spatial_read(m, out, 240);
    if (!m->ready || atomic_load(&m->transition) != 0 || fabsf(out[0] - 0.875f) > 1e-6f ||
        atomic_load(&m->overruns) != over0 || atomic_load(&m->trims) != trims0 ||
        atomic_load(&m->trimmed_frames) != trimmed0 || atomic_load(&m->underruns) != under0) {
        fprintf(stderr, "spatial flush-rebuild drain failed: ready=%d trans=%d out0=%g over=%llu->%llu trims=%llu->%llu\n",
                m->ready, atomic_load(&m->transition), out[0],
                (unsigned long long)over0, (unsigned long long)atomic_load(&m->overruns),
                (unsigned long long)trims0, (unsigned long long)atomic_load(&m->trims));
        failed = 1;
    }
    consumer_deactivate(m);

    atomic_store(&m->playing, 0);
    if (audio_mixer_pace(&r) != 0) { fprintf(stderr, "pacing: stopped renderer -> wall clock\n"); failed = 1; }
    semaphore_destroy(mach_task_self(), m->pace_sem); free(m);
    if (!failed) puts("spatial output: stereo fold, 5.1 copy, device pacing, route safety and VR tap passed");
    return failed;
}

/* Verify audio_mixer_active_channels() reports 2 when spatial audio is off and 6 when TOTK_SPATIAL_AUDIO=auto
   (and 2 when overridden with TOTK_AUDIO_CHANNELS=2). Run in fresh forked children before the parent caches
   spatial_on() / g_active_channels. */
static int check_active_channels_child(int auto_mode, const char *ch_override, int want) {
    fflush(stdout); fflush(stderr);
    pid_t pid = fork();
    if (pid < 0) runtime_fail("fork");
    if (pid == 0) {
        unsetenv("TOTK_AUDIO_OFF");
        if (ch_override) setenv("TOTK_AUDIO_CHANNELS", ch_override, 1);
        else unsetenv("TOTK_AUDIO_CHANNELS");
        setenv("TOTK_SPATIAL_AUDIO", auto_mode ? "auto" : "0", 1);
        int got = audio_mixer_active_channels();
        if (got != want) {
            fprintf(stderr, "audio_mixer_active_channels(spatial=%s, ch=%s): got %d, want %d\n",
                    auto_mode ? "auto" : "0", ch_override ? ch_override : "unset", got, want);
            _exit(1);
        }
        _exit(0);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) runtime_fail("waitpid");
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}

static int active_channels_check(void) {
    int failed = 0;
    failed += check_active_channels_child(0, "2", 2);
    failed += check_active_channels_child(1, NULL, 6);
    failed += check_active_channels_child(1, "2", 2);
    if (!failed) puts("audio_mixer_active_channels: 2 when off, 6 when auto");
    return failed;
}
#endif

int main(void) {
    int failed = 0;
#if AUDIO_HAS_SPATIAL
    failed += active_channels_check();
#endif
    setenv("TOTK_AUDIO_OFF", "1", 1); unsetenv("TOTK_AUDIO_CAPTURE");
    failed += eos_samples();
    for (int i = 0; i < 4; ++i) failed += run_case(i);
    failed += run_case_51();
    failed += legacy_vr_and_handoff();
#if AUDIO_HAS_SPATIAL
    failed += spatial_output();
#endif
    if (failed) return 1;
    puts("4 audio routing graphs / 64 stereo frames (128 channel samples) passed");
    puts("1 5.1 surround routing graph / 16 surround frames (96 channel samples) passed");
    return 0;
}
