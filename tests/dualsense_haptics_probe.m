/* The DualSense haptics' life (shared/runtime/dualsense_haptics.h) with the real gamepad_feedback.m and a pretend sound
   system: a cable in and out, the switch, another controller, a device that is not ready, and what reaches the four
   channels. Nothing is played. Built and run by tests/test_dualsense_haptics.py. */
#include "../games/oot/runtime/gamepad_feedback.m"
#define PAD_SPEAKER_TEST 1
#include "../games/oot/runtime/pad_speaker.c"
#include <assert.h>
#include <zlib.h>

enum { SPEAKERS = 10, PAD = 11, USB_DAC = 12 };
static _Atomic int plugged, formatReady = 1, startFails, starts, stops;
static AudioDeviceIOProc proc;
static AudioObjectPropertyListenerBlock listener, outputListener;
static AudioObjectID output = SPEAKERS;
static dispatch_queue_t listenerQueue;
static char saved[64], hapticsFile[16];

static UInt32 devices(AudioObjectID *d) { UInt32 n = 0; d[n++] = SPEAKERS; d[n++] = USB_DAC; if (plugged) d[n++] = PAD; return n; }
OSStatus AudioObjectGetPropertyDataSize(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 q, const void *qd, UInt32 *size) {
    (void)o; (void)q; (void)qd; AudioObjectID d[4];
    *size = a->mSelector == kAudioHardwarePropertyDevices ? devices(d) * 4 : 4;
    return noErr;
}
OSStatus AudioObjectGetPropertyData(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 q, const void *qd, UInt32 *size, void *out) {
    (void)q; (void)qd;
    switch (a->mSelector) {
        case kAudioHardwarePropertyDefaultOutputDevice: *(AudioObjectID *)out = output; return noErr;
        case kAudioHardwarePropertyDevices: { AudioObjectID d[4]; *size = devices(d) * 4; memcpy(out, d, *size); return noErr; }
        case kAudioDevicePropertyTransportType: *(UInt32 *)out = o == SPEAKERS ? kAudioDeviceTransportTypeBuiltIn : kAudioDeviceTransportTypeUSB; return noErr;
        case kAudioDevicePropertyModelUID: *(CFStringRef *)out = CFStringCreateWithCString(NULL, o == PAD ? "Wireless Controller:054C:0CE6" : "Other:1234:5678", kCFStringEncodingUTF8); return noErr;
        case kAudioObjectPropertyName: *(CFStringRef *)out = CFStringCreateWithCString(NULL, "Sound", kCFStringEncodingUTF8); return noErr;
        case kAudioDevicePropertyStreams: *(AudioStreamID *)out = o + 100; return noErr;
        case kAudioDevicePropertyBufferFrameSizeRange: *(AudioValueRange *)out = (AudioValueRange){15, 4096}; return noErr;
        case kAudioStreamPropertyVirtualFormat: assert(o == PAD + 100);
            *(AudioStreamBasicDescription *)out = (AudioStreamBasicDescription){48000, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked, 16, 1, 16, formatReady ? 4 : 2, 32, 0};
            return noErr;
    }
    return kAudioHardwareUnknownPropertyError;
}
OSStatus AudioObjectSetPropertyData(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 q, const void *qd, UInt32 size, const void *in) {
    (void)q; (void)qd; (void)size; assert(o == PAD && a->mSelector == kAudioDevicePropertyBufferFrameSize && *(const UInt32 *)in == 128); return noErr;
}
OSStatus AudioObjectAddPropertyListenerBlock(AudioObjectID o, const AudioObjectPropertyAddress *a, dispatch_queue_t queue, AudioObjectPropertyListenerBlock b) {
    if (a->mSelector == kAudioHardwarePropertyDefaultOutputDevice) { assert(!outputListener && queue == listenerQueue); outputListener = [b copy]; return noErr; }
    assert(o == kAudioObjectSystemObject && a->mSelector == kAudioHardwarePropertyDevices && !listener); listener = [b copy]; listenerQueue = queue; return noErr;
}
OSStatus AudioDeviceCreateIOProcID(AudioObjectID d, AudioDeviceIOProc p, void *ctx, AudioDeviceIOProcID *out) { (void)ctx; assert(d == PAD && !proc); proc = p; *out = p; return noErr; }
OSStatus AudioDeviceDestroyIOProcID(AudioObjectID d, AudioDeviceIOProcID p) { assert(d == PAD && p == proc); proc = NULL; return noErr; }
OSStatus AudioDeviceStart(AudioObjectID d, AudioDeviceIOProcID p) { assert(d == PAD && p == proc); if (startFails) return -1; starts++; return noErr; }
OSStatus AudioDeviceStop(AudioObjectID d, AudioDeviceIOProcID p) { assert(d == PAD && p == proc); stops++; return noErr; }

/* a pretend controller: the reports that make its grips listen to sound again */
static _Atomic int speakerOn, speakerReports, woken, hidOpens, hidCloses, wireless, slowLink, linkLost, firsts, nexts, controls, loud[2]; static const void *hidPad;
static _Atomic uint64_t controlAt; static _Atomic int early;   /* control reports less than 450 ms after the last: bt_run's own come every 500 */
static _Atomic uint64_t soundFrom, soundAt, soundLost;   /* the first and last sound report; the time in gaps too long to make up for (bt_run goes on from there) */
CFSetRef IOHIDManagerCopyDevices(IOHIDManagerRef m) { (void)m; hidPad = CFSTR("pad"); return CFSetCreate(NULL, &hidPad, 1, &kCFTypeSetCallBacks); }
CFTypeRef IOHIDDeviceGetProperty(IOHIDDeviceRef d, CFStringRef key) {
    assert((const void *)d == hidPad);
    if (CFEqual(key, CFSTR(kIOHIDTransportKey))) return wireless ? CFSTR("Bluetooth") : CFSTR("USB");
    return CFEqual(key, CFSTR(kIOHIDProductIDKey)) ? (__bridge CFTypeRef)@0x0ce6 : CFEqual(key, CFSTR(kIOHIDMaxOutputReportSizeKey)) ? (__bridge CFTypeRef)@48 : NULL;
}
IOReturn IOHIDDeviceOpen(IOHIDDeviceRef d, IOOptionBits o) { assert((const void *)d == hidPad && o == kIOHIDOptionsTypeNone); hidOpens++; return kIOReturnSuccess; }
IOReturn IOHIDDeviceClose(IOHIDDeviceRef d, IOOptionBits o) { (void)o; assert((const void *)d == hidPad); hidCloses++; return kIOReturnSuccess; }
IOReturn IOHIDDeviceSetReport(IOHIDDeviceRef d, IOHIDReportType t, CFIndex id, const uint8_t *r, CFIndex n) {
    if (wireless) {
        assert((const void *)d == hidPad && t == kIOHIDReportTypeOutput && id == r[0] && r[1] % 16 == 0);
        uint32_t c = 0; for (int i = 0; i < 4; i++) c |= (uint32_t)r[n - 4 + i] << 8 * i;
        uint8_t all[256] = {0xa2}; memcpy(all + 1, r, (size_t)n - 4); assert(c == (uint32_t)crc32(0, all, (uInt)n - 3));
        if (linkLost) return kIOReturnNoDevice;
        if (r[0] == 0x31) { assert(n == 78 && r[2] == 0x10); for (int i = 3; i < 74; i++) assert(!r[i]); uint64_t t = runtime_now_ns(); if (controlAt && t - controlAt < 450 * NSEC_PER_MSEC) early++; controlAt = t; controls++; return kIOReturnSuccess; }
        assert((r[0] == 0x33 && n == 206) || (r[0] == 0x32 && n == 142));
        const int8_t *pcm = (const int8_t *)r + (r[0] == 0x33 ? 13 : 9); if (r[0] == 0x33) firsts++; else nexts++;
        for (int i = 0; i < 128; i++) if (abs(pcm[i]) > loud[i % 2]) loud[i % 2] = abs(pcm[i]);
        uint64_t now = runtime_now_ns(), gap = now - soundAt;
        if (!soundFrom) soundFrom = now; else if (gap > 2 * BT_BLOCK_NS) soundLost += gap - BT_BLOCK_NS;
        soundAt = now;
        if (slowLink) usleep(30000);
        return kIOReturnSuccess;
    }
    assert((const void *)d == hidPad && t == kIOHIDReportTypeOutput && id == 2 && n == 48 && r[0] == 2);
    if (r[1]) {   /* the speaker: its path, volume and preamp, and nothing else */
        const int on = r[1] == 0xa0; assert(on || r[1] == 0x80);
        for (int i = 2; i < 48; i++) assert(r[i] == (!on ? 0 : i == 2 ? 0x80 : i == 6 ? 0x64 : i == 8 ? 0x30 : i == 38 ? 2 : 0));
        speakerOn = on; speakerReports++; return kIOReturnSuccess;
    }
    for (int i = 1; i < 48; i++) assert(!r[i]);   /* sets nothing: not the motors, not the triggers, not the lights */
    woken++; return kIOReturnSuccess;
}

_Noreturn void runtime_fail(const char *what) { fprintf(stderr, "runtime_fail: %s\n", what); abort(); }
uint64_t runtime_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
int runtime_setting_word(const char *name, char *word, size_t size) {
    if (!strcmp(name, "dualsense-haptics.txt") && hapticsFile[0]) { snprintf(word, size, "%s", hapticsFile); return 1; }
    return 0;
}
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)what; snprintf(saved, sizeof saved, "%s=%s", name, word);
    if (!strcmp(name, "dualsense-haptics.txt")) snprintf(hapticsFile, sizeof hapticsFile, "%s\n", word);
}
/* the rest of the runtime that gamepad_feedback.m names; not reached here */
int runtime_dsu_motion_active(void) { return 0; }
int runtime_gamepad_game_input(void) { return 1; }
void runtime_gamepad_hid_battery(int left, int percent) { (void)left; (void)percent; }
void runtime_gamepad_switch_capture(void *c, int pressed) { (void)c; (void)pressed; }
void runtime_gamepad_switch_left(void *c, int x, int y) { (void)c; (void)x; (void)y; }
void runtime_gamepad_switch_right(void *c, int x, int y) { (void)c; (void)x; (void)y; }
int runtime_rumble_enabled(void) { return 1; }
int runtime_gyro_enabled(void) { return 0; }
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *reads) { *values = *reads = 0; }
uint8_t *runtime_module_base(const char *name) { (void)name; return NULL; }
int runtime_oot_scene(uint64_t *scene, uint64_t *holder) { (void)scene; (void)holder; return 0; }

/* The game's values for that long, or until done says so (then ms is the limit). By the clock, not by the count of sleeps:
   a busy Mac stretches each. Returns the longest pause between two values, in ms: one longer than the rumble's tail makes
   the next value a new rumble. */
static double rumble_until(int ms, float l, float r, BOOL (^done)(void)) {
    double longest = 0; uint64_t start = runtime_now_ns(), last = start;
    for (;;) {
        uint64_t now = runtime_now_ns(); longest = fmax(longest, (now - last) / 1e6); last = now;
        if (now - start >= ms * NSEC_PER_MSEC || (done && done())) return longest;
        runtime_rumble_set(0, l, 160, 0, 320); runtime_rumble_set(1, 0, 160, r, 320); usleep(5000);
    }
}
static double rumble_for(int ms, float l, float r) { return rumble_until(ms, l, r, nil); }
enum { LIMIT_MS = 5000 };   /* for what must come: below BT_RETRY_S */
static void settle(void) { dispatch_sync(rumbleQueue, ^{}); }
static void cable(int in) { plugged = in; dispatch_sync(listenerQueue, ^{ AudioObjectPropertyAddress a = {0}; listener(1, &a); }); }
/* 200 ms of the audio thread's work, in real time, while the game sends both sides; the swing on each channel */
static void run(float swing[4]) {
    memset(swing, 0, 4 * sizeof *swing);
    for (int i = 0; i < 75; i++) {
        runtime_rumble_set(0, 0.5f, 160, 0, 320); runtime_rumble_set(1, 0, 160, 0.25f, 320);
        float x[128 * 4]; memset(x, 0x7f, sizeof x);   /* the runtime clears it */
        AudioBufferList l = {1, {{4, sizeof x, x}}}, in = {0}; AudioTimeStamp at = {0};
        proc(PAD, &at, &in, &at, &l, &at, NULL);
        for (int s = 0; s < 512; s++) swing[s % 4] = fmaxf(swing[s % 4], fabsf(x[s]));
        usleep(2667);
    }
}

static void set_output(AudioObjectID d) { output = d; dispatch_sync(listenerQueue, ^{ AudioObjectPropertyAddress a = {0}; outputListener(1, &a); }); }
/* The mixer and the controller's thread in step for ms: one voice, a tone that the table's level brings to 0.1. */
static float speaker(const int16_t *coefficients, float hz, float volume, int ms) {
    static double phase; float most = 0, left = 0; int given = 0, taken = 0;
    for (int f = 0; f < ms / 5; f++) {
        float x[240]; for (int k = 0; k < 240; k++) { x[k] = 0.1f / padSounds[0].gain * (float)sin(phase); phase += 2 * M_PI * hz / 48000; }
        pad_speaker_voice(7, coefficients, x, volume, 240); pad_speaker_frame(240, 48000);
        for (given += 240; taken + 128 <= given; taken += 128) {
            float y[512] = {0}; pad_speaker_read(y, 128);
            for (int k = 0; k < 128; k++) { left = fmaxf(left, fabsf(y[4 * k] - y[4 * k + 1])); most = fmaxf(most, fabsf(y[4 * k + 1])); assert(!y[4 * k + 2] && !y[4 * k + 3]); }
        }
    }
    assert(left == 0);
    return most;
}
static void speaker_quiet(void) { for (int i = 0; i < 40; i++) { float y[512]; pad_speaker_frame(240, 48000); pad_speaker_read(y, 128); pad_speaker_read(y, 128); } }

int main(void) { @autoreleasepool {
    float w[4];
    setenv("TOTK_RUMBLE_GAIN", "1", 1);
    rumble_start();
    ds_haptics_pad(YES); settle();
    assert(!dsPlaying && !starts && listener);                       /* Bluetooth: no device, so Core Haptics */
    runtime_rumble_set(0, 0.5f, 160, 0, 320); ds_grips_triggers(); usleep(200000); settle(); assert(!woken && !hidOpens);

    cable(1); assert(dsPlaying && starts == 1);                      /* plugged in while playing */
    assert(hidOpens == 1 && woken == 1);
    runtime_rumble_set(0, 0, 160, 0, 320); settle(); assert(woken == 1);   /* silence wakes nothing */
    runtime_rumble_set(0, 0.1f, 160, 0, 320); settle(); assert(woken == 2);   /* a rumble begins */
    runtime_rumble_set(1, 0.1f, 160, 0, 320); settle(); assert(woken == 2);   /* not with every value */
    usleep(110000); runtime_rumble_set(0, 0, 160, 0.1f, 320); settle(); assert(woken == 3);   /* it goes on */
    ds_grips_triggers(); usleep(200000); settle(); assert(woken == 5);        /* after a trigger effect */
    cable(1); assert(dsPlaying && starts == 1 && !stops);            /* some other device changed: not opened twice */
    run(w); fprintf(stderr, "channels: %.2f %.2f %.2f %.2f\n", w[0], w[1], w[2], w[3]);
    assert(w[0] == 0 && w[1] == 0);                                  /* the controller's speaker stays silent */
    assert(fabsf(w[2] - 0.8f * sqrtf(0.5f)) < 0.03f && fabsf(w[3] - 0.8f * 0.5f) < 0.03f);   /* left, right */

    runtime_feedback_quiet(); usleep(5000); run(w);                  /* still works after the quiet of a lost controller */
    assert(w[2] > 0.5f);

    /* the speaker */
    assert(!runtime_speaker_choice() && !speakerOn && !speakerReports && !pad_speaker_active());   /* off until the player turns it on */
    runtime_speaker_choose(1); settle(); assert(speakerOn && speakerReports == 1 && pad_speaker_active() && !strcmp(saved, "dualsense-speaker.txt=on"));
    int16_t known[16] = {1, 2, 3}, unknown[16] = {3, 2, 1};
    padTestKey = pad_key(known);
    assert(speaker(unknown, 1000, 1, 200) == 0);               /* not one of its sounds */
    const float full = speaker(known, 1000, 1, 400); fprintf(stderr, "speaker: %.3f\n", full);
    assert(full > 0.095f && full < 0.12f); speaker_quiet();
    assert(fabsf(speaker(known, 1000, 0.05f, 400) - full) < 0.015f);    /* the game's level for a sound does not matter */
    assert(speaker(known, 1000, 0, 400) <= full); speaker_quiet();     /* ... a fade to nothing does */
    assert(speaker(known, 1000, 0, 200) == 0);
    assert(speaker(known, 60, 1, 400) < 0.02f); speaker_quiet();       /* nothing the speaker cannot play */
    pad_speaker_frame(240, 48000); float none[512] = {0}; pad_speaker_read(none, 128); for (int i = 0; i < 512; i++) assert(!none[i]);
    set_output(PAD); assert(!speakerOn && !pad_speaker_active());    /* it is the Mac's sound output: left alone */
    set_output(SPEAKERS); assert(speakerOn && pad_speaker_active());
    runtime_speaker_choose(0); settle(); assert(!speakerOn && !pad_speaker_active() && dsPlaying && !strcmp(saved, "dualsense-speaker.txt=off"));
    runtime_speaker_choose(1); settle(); assert(speakerOn && pad_speaker_active());

    runtime_haptics_choose(0); settle(); assert(!speakerOn && !pad_speaker_active()); assert(!dsPlaying && stops == 1 && !proc && !strcmp(saved, "dualsense-haptics.txt=off"));
    /* Issue #2672 persistence check: saved "off\n" survives a cold reload and reconnects. */
    atomic_store(&dsChoice, -1); assert(!runtime_haptics_choice());
    cable(0); cable(1); assert(!dsPlaying && !runtime_haptics_choice());   /* off stays off */
    runtime_haptics_choose(1); settle(); assert(dsPlaying && starts == 2 && runtime_haptics_choice());
    atomic_store(&dsChoice, -1); assert(runtime_haptics_choice());

    cable(0); assert(!dsPlaying && stops == 2 && hidCloses == hidOpens);                      /* unplugged */
    formatReady = 0; cable(1); assert(!dsPlaying && starts == 2);    /* not ready: tried again by itself */
    formatReady = 1; usleep(1300000); settle(); assert(dsPlaying && starts == 3);

    ds_haptics_pad(NO); settle(); assert(!dsPlaying && stops == 3);  /* an Xbox controller took over */
    startFails = 1; ds_haptics_pad(YES); settle(); assert(!dsPlaying && !proc);   /* the device refuses: Core Haptics */
    startFails = 0; cable(1); assert(dsPlaying);

    /* Bluetooth */
    ds_haptics_pad(NO); settle(); wireless = 1; plugged = 0; const int opens = hidOpens;
    ds_haptics_pad(YES); settle(); assert(dsPlaying && btPad && hidOpens == opens + 1 && !pad_speaker_active());
    rumble_for(300, 0, 0); assert(!firsts && !nexts && !controls);      /* nothing rumbles: nothing is sent */
    __block int in = 0; double s = 0, pause = 0; BOOL steady = NO;     /* one every 21.3 ms: never more, fewer only for a stall; measured again when the Mac held the thread up too often to tell */
    for (int i = 0; i < 5 && !steady; i++) {
        soundFrom = soundLost = 0; in = firsts + nexts; uint64_t t0 = runtime_now_ns();
        pause = fmax(pause, rumble_for(1200, 0.5f, 0.25f)); in = firsts + nexts - in; s += (runtime_now_ns() - t0) / 1e9;
        double took = (runtime_now_ns() - t0) / 1e9, sent = (soundAt - soundFrom) / 1e9, lost = soundLost / 1e9;
        fprintf(stderr, "bluetooth: %d reports (%d first) in %.2f s, %.2f s of it stalled, longest pause %.0f ms, %d controls, loudest %d %d\n", in, firsts, took, lost, pause, controls, loud[0], loud[1]);
        assert(in && in <= took * 46.9 + 4); steady = in >= (sent - lost) * 46.9 - 4;
    }
    assert(steady);
    assert(firsts == 1 || pause > BT_TAIL_MS - 20);
    assert(controls >= 2 && controls <= 2 * s + 1 + firsts);           /* twice a second, and at a rumble's start */
    assert(abs(loud[0] - (int)(127 * 0.8f * sqrtf(0.5f))) < 5 && abs(loud[1] - (int)(127 * 0.8f * 0.5f)) < 5);   /* left, right */
    /* A trigger effect: sound mode again, soon and once more. Asked right after a report of its own, the next 500 ms
       away, so both are the answer; asked again when the Mac slept through it. */
    for (int i = 0; i < 10 && early < 2; i++) {
        int before = controls; rumble_until(LIMIT_MS, 0.5f, 0, ^BOOL { return controls > before; });
        early = 0; ds_grips_triggers(); rumble_until(300, 0.5f, 0, ^BOOL { return early >= 2; });
    }
    assert(early >= 2);
    rumble_for(400, 0, 0); in = firsts + nexts; rumble_for(300, 0, 0); assert(firsts + nexts == in);          /* over: silent again */
    int rumbles = firsts; loud[1] = 0; pause = rumble_until(LIMIT_MS, 0, 0.5f, ^BOOL { return loud[1] > 60; });   /* the next one, right only */
    assert((firsts == rumbles + 1 || pause > BT_TAIL_MS - 20) && loud[1] > 60);
    loud[0] = loud[1] = 0; rumble_until(LIMIT_MS, 0, 0.5f, ^BOOL { return loud[1] > 60; }); assert(loud[0] == 0 && loud[1] > 60);   /* the first report may still fade the left out: 2 ms, had the Mac slept through the silence */
    slowLink = 1; rumble_until(LIMIT_MS, 0.5f, 0.5f, ^BOOL { return !dsPlaying; }); settle(); assert(!dsPlaying && btPad);                          /* too slow: Core Haptics */
    in = firsts + nexts; rumble_for(200, 0.5f, 0.5f); assert(firsts + nexts == in);
    slowLink = 0; ds_haptics_pad(YES); settle(); rumble_until(LIMIT_MS, 0.5f, 0.5f, ^BOOL { return firsts + nexts > in; }); assert(dsPlaying && firsts + nexts > in);
    runtime_haptics_choose(0); settle(); assert(!dsPlaying && !btPad); runtime_haptics_choose(1); settle(); assert(dsPlaying && btPad);
    /* The controller went away: the stream's thread stops playing first and queues the close after it, so wait for both. */
    linkLost = 1; rumble_until(LIMIT_MS, 0.5f, 0.5f, ^BOOL { settle(); return !dsPlaying && !btPad; }); assert(!dsPlaying && !btPad); linkLost = 0;
    ds_haptics_pad(YES); settle(); assert(dsPlaying && btPad);
    dispatch_sync(rumbleQueue, ^{ wireless = 0; }); cable(1); assert(dsPlaying && !btPad && dsDevice);          /* the cable wins */
    assert(hidCloses == hidOpens - 1);
    puts("DualSense haptics: ok");
    return 0;
} }
