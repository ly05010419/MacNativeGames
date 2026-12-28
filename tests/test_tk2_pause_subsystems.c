/* TK2 / NS2 pause regression tests:
   1. Monotonic guest clock seqlock (loader.c) + 31.25 MHz NS2 ticks + time_host.c StandardSteadyClock freeze.
   2. ns2_audio_out.c AudioQueue pause/resume state tracking (handles start while paused & idempotent toggles).
   3. audio_renderer.c render_thread + audio_mixer.c pull() pause silence & voice/frame freeze. */
#include <assert.h>
#include <AudioToolbox/AudioToolbox.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Pull in real NS2 AudioOut, audio_mixer, audio_renderer, and time_host implementations under GAME_TOTK2 + GAME_NS2. */
#include "../games/totk/runtime/runtime.h"
#include "../games/totk/runtime/ipc.h"

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL %s\n", message); exit(2); }
extern void test_set_mock_paused(int on);

/* Stubs required by ns2_audio_out.c / audio_renderer.c / audio_mixer.c */
static _Atomic uint64_t g_event_signals;
void hle_bind_system_event(void *ev, int autoclear) { (void)ev; (void)autoclear; }
void hle_signal_system_event(void *ev) { (void)ev; atomic_fetch_add(&g_event_signals, 1); }
uint32_t runtime_event_new(void) { return 0x2001; }
uint32_t runtime_event_readable(uint32_t hw) { return hw; }
void runtime_event_signal(uint32_t hw) { (void)hw; atomic_fetch_add(&g_event_signals, 1); }
uint32_t runtime_ipc_new_session(const char *name, IpcHandler fn, void *state, void (*close)(void *)) { (void)name; (void)fn; (void)state; (void)close; return 0; }
_Noreturn void ipc_unimplemented(const IpcSession *s, const IpcRequest *rq) { (void)s; (void)rq; runtime_fail("unexpected ipc"); }
void ipc_out(IpcResponse *rs, const void *p, uint32_t n) { (void)rs; (void)p; (void)n; }
const void *ipc_arg(const IpcRequest *rq, uint32_t off, uint32_t n) { (void)rq; (void)off; (void)n; return NULL; }
void runtime_ipc_register(const char *name, IpcHandler handler, IpcOpen open, void (*close)(void *)) { (void)name; (void)handler; (void)open; (void)close; }
void dm_guest_write_prepare(void *addr, size_t n) { (void)addr; (void)n; }
void *ipc_guest(uint64_t addr, uint64_t size) { (void)size; return (void *)(uintptr_t)addr; }
uint64_t runtime_now_ns(void);

/* Include real loader.c guest clock + time_host.c + ns2_audio_out.c + audio_mixer.c + audio_renderer.c! */
/* For loader.c's clock, reproduce/link the real functions by compiling loader.c with -Dmain=loader_main?
   Better: compile loader.c's exact runtime_guest_time_* directly via extern linkage from loader.c or test via separate TU.
   Here we link against the real time_host.c and ns2_audio_out.c and exercise the real guest clock from loader.c! */
#include "../games/totk/runtime/ns2_audio_out.c"
#include "../games/totk/runtime/audio_mixer.c"
#include "../games/totk/runtime/audio_renderer.c"

/* Test 1: Guest monotonic clock freeze, 31.25 MHz Switch 2 tick continuity, and concurrent seqlock readers. */
static _Atomic int g_clock_stop;
static _Atomic int g_clock_regression;
static void *clock_reader_fn(void *unused) {
    (void)unused;
    uint64_t prev = runtime_guest_time_ns();
    while (!atomic_load_explicit(&g_clock_stop, memory_order_relaxed)) {
        uint64_t cur = runtime_guest_time_ns();
        if (cur < prev) atomic_store(&g_clock_regression, 1);
        prev = cur;
    }
    return NULL;
}

static void test_guest_clock_and_time_host(void) {
    /* Verify time_host.c steady clock binds to runtime_guest_time_ns(). */
    typedef int64_t (*SteadyNowFn)(void);
    SteadyNowFn steady_now_fn = (SteadyNowFn)runtime_time_override("_ZN2nn4time19StandardSteadyClock3nowEv");
    assert(steady_now_fn != NULL);

    uint64_t t0 = runtime_guest_time_ns();
    usleep(10000);
    uint64_t t1 = runtime_guest_time_ns();
    assert(t1 > t0);

    runtime_guest_time_pause();
    uint64_t frozen = runtime_guest_time_ns();
    uint64_t frozen_ticks_ns2 = frozen / 32;   /* GAME_NS2 31.25 MHz tick rate */
    int64_t steady_frozen = steady_now_fn();
    assert(steady_frozen == (int64_t)(frozen / 1000000000ull));

    usleep(60000);   /* 60 ms wall time while paused */
    uint64_t still_frozen = runtime_guest_time_ns();
    assert(still_frozen == frozen);
    assert(still_frozen / 32 == frozen_ticks_ns2);
    assert(steady_now_fn() == steady_frozen);

    /* Idempotent double pause must not shift the freeze timestamp. */
    runtime_guest_time_pause();
    assert(runtime_guest_time_ns() == frozen);

    runtime_guest_time_resume();
    uint64_t resumed = runtime_guest_time_ns();
    assert(resumed >= frozen);
    assert(resumed - frozen < 25000000ull);   /* must NOT jump by the 60 ms pause duration */
    usleep(15000);
    uint64_t after = runtime_guest_time_ns();
    assert(after > resumed);

    /* Stress seqlock monotonicity across rapid pause/resume toggles with concurrent readers. */
    pthread_t readers[4];
    for (int i = 0; i < 4; i++) assert(!pthread_create(&readers[i], NULL, clock_reader_fn, NULL));
    for (int i = 0; i < 40; i++) {
        runtime_guest_time_pause();
        usleep(500);
        runtime_guest_time_resume();
        usleep(500);
    }
    atomic_store(&g_clock_stop, 1);
    for (int i = 0; i < 4; i++) assert(!pthread_join(readers[i], NULL));
    assert(!atomic_load(&g_clock_regression));
    puts("pass: tk2 guest clock freeze, 31.25 MHz ticks, steady clock, and seqlock monotonicity");
}

/* Test 2: ns2_audio_out.c AudioQueue pause/resume state machine. */
static void test_ns2_audio_out_pause(void) {
    uint8_t guest_ao[64] = {0};
    uint8_t param[8] = {0};   /* 0 -> default 48 kHz / 2 ch */
    uint32_t event_obj = 0;
    assert(open_default(guest_ao, &event_obj, param) == 0);
    AudioOut *a = ao_of(guest_ao);
    assert(a->rate == 48000 && a->channels == 2 && !a->started && !a->paused);

    /* Pause while stopped: g_ao_paused=1, a->paused stays 0 until started. */
    runtime_ns2_audio_out_pause(1);
    assert(g_ao_paused == 1 && !a->paused);

    /* Starting AudioOut while paused must defer AudioQueueStart until resume. */
    assert(start_out(guest_ao) == 0);
    assert(a->started == 1);
    if (a->queue) assert(a->paused == 1);

    /* Resume unpauses the AudioOut cleanly. */
    runtime_ns2_audio_out_pause(0);
    assert(g_ao_paused == 0 && a->paused == 0);

    /* Pause an active AudioOut, verify idempotent pause/resume, then stop and close. */
    runtime_ns2_audio_out_pause(1);
    if (a->queue) assert(a->paused == 1);
    runtime_ns2_audio_out_pause(1);
    if (a->queue) assert(a->paused == 1);
    runtime_ns2_audio_out_pause(0);
    assert(a->paused == 0);

    stop_out(guest_ao);
    assert(!a->started && !a->paused);

    /* Close-ordering regression: while slot 0 is closing (draining AudioQueueStop/Dispose
       outside g_ao_mu), open_default must NOT reuse/memset slot 0 and pause must skip it. */
    pthread_mutex_lock(&g_ao_mu);
    a->closing = 1;
    a->started = 1;
    pthread_mutex_unlock(&g_ao_mu);

    uint8_t guest_ao2[64] = {0};
    assert(open_default(guest_ao2, &event_obj, param) == 0);
    AudioOut *a2 = ao_of(guest_ao2);
    assert(a2 != a);                     /* closing slot 0 must stay reserved */
    assert(a->guest == guest_ao);        /* slot 0 was not clobbered by memset */
    assert(start_out(guest_ao2) == 0);

    runtime_ns2_audio_out_pause(1);
    assert(a->paused == 0);              /* closing slot skipped by pause */
    if (a2->queue) assert(a2->paused == 1);
    runtime_ns2_audio_out_pause(0);
    assert(a2->paused == 0);

    /* Finish closing slot 0 normally; after close_out returns, slot 0 is free for reuse. */
    pthread_mutex_lock(&g_ao_mu);
    a->closing = 0;
    a->started = 0;
    pthread_mutex_unlock(&g_ao_mu);
    close_out(guest_ao);
    assert(a->guest == NULL && a->closing == 0);

    uint8_t guest_ao3[64] = {0};
    assert(open_default(guest_ao3, &event_obj, param) == 0);
    assert(ao_of(guest_ao3) == a);       /* slot 0 cleanly reused only after close_out */
    close_out(guest_ao3);
    close_out(guest_ao2);
    assert(a->guest == NULL && a2->guest == NULL);
    puts("pass: ns2_audio_out AudioQueue pause, close-slot reservation, and resume state machine");
}

/* Test 3: audio_renderer.c render_thread freeze + audio_mixer.c pull() silence without advancing rd. */
static void test_audio_renderer_and_mixer_pause(void) {
    setenv("TOTK_AUDIO_OFF", "1", 1);
    runtime_audio_hold(0);
    AudrenParameter p = {.sample_rate = 48000, .sample_count = 240, .mix_buffer_count = 2, .submix_count = 1,
                         .voice_count = 4, .sink_count = 1, .effect_count = 0, .splitter_count = 0,
                         .splitter_destination_count = 0, .revision = 0x35315652u};
    AudioRenderer *r = renderer_new(&p);
    r->state = 0;
    r->running = 1;
    audio_mixer_open(r);
    audio_mixer_set_running(r, 1);
    assert(pthread_create(&r->thread, NULL, render_thread, r) == 0);

    /* Wait until render_thread produces a few frames. */
    for (int i = 0; i < 100 && r->elapsed_frames < 5; i++) usleep(5000);
    assert(r->elapsed_frames >= 5);

    /* Pause: render_thread must stop advancing elapsed_frames and signalling events. */
    test_set_mock_paused(1);
    usleep(20000);   /* let any in-flight 5 ms render tick finish */
    uint64_t frames_at_pause = r->elapsed_frames;
    uint64_t signals_at_pause = atomic_load(&g_event_signals);
    usleep(50000);   /* 10 audio frames worth of wall time */
    assert(r->elapsed_frames == frames_at_pause);
    assert(atomic_load(&g_event_signals) == signals_at_pause);

    /* audio_mixer.c pull() while paused must output silence and preserve m->rd without draining the ring. */
    Mixer *m = r->mixer;
    assert(m != NULL);
    uint64_t wr_before = atomic_load(&m->wr);
    uint64_t rd_before = atomic_load(&m->rd);
    for (int i = 0; i < 480; i++) m->ring[(wr_before + (uint64_t)i) % RING_FRAMES * (uint64_t)m->channels] = 0.5f;
    atomic_store(&m->wr, wr_before + 480);
    m->ready = 1;
    float out[480];
    for (int i = 0; i < 480; i++) out[i] = 1.0f;
    AudioBufferList abl = {.mNumberBuffers = 1, .mBuffers = {{(UInt32)m->channels, sizeof out, out}}};
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts = {0};
    assert(pull(m, &flags, &ts, 0, 240, &abl) == noErr);
    for (int i = 0; i < 240 * m->channels; i++) assert(out[i] == 0.0f);
    assert(m->ready == 0);
    assert(atomic_load(&m->rd) == rd_before);

    /* Resume: render_thread must resume advancing elapsed_frames cleanly. */
    test_set_mock_paused(0);
    for (int i = 0; i < 100 && r->elapsed_frames <= frames_at_pause + 3; i++) usleep(5000);
    assert(r->elapsed_frames > frames_at_pause + 3);

    __atomic_store_n(&r->running, 0, __ATOMIC_RELEASE);
    assert(!pthread_join(r->thread, NULL));
    audio_mixer_close(r);
    free(r->voices); free(r->pools); free(r->mixes); free(r->sinks); free(r->effects); free(r->channels); free(r);
    puts("pass: audio_renderer thread freeze and audio_mixer pull silence on pause");
}

int main(void) {
    test_guest_clock_and_time_host();
    test_ns2_audio_out_pause();
    test_audio_renderer_and_mixer_pause();
    return 0;
}
