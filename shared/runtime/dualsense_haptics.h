/* The game's HD rumble on a DualSense's own haptics, on a cable or over Bluetooth (Mac). Core Haptics takes one strength and one sharpness a
   side, so the game's two bands become one there. On a cable the controller is also a sound device with four channels:
   1 and 2 its headphones and speaker, 3 and 4 the left and right grips. The two bands play there at the game's own
   frequencies (runtime/haptics_synth.h); channels 1 and 2 stay silent, except in a game with runtime/pad_speaker.h, whose
   sounds go to the speaker there: the second switch, dualsense-speaker.txt and TOTK_DUALSENSE_SPEAKER, off until the player
   turns it on, needs this one on.
   Over Bluetooth there is no such device, and the same waveform goes out in HID reports (runtime/dualsense_bluetooth.h).
   The rumble stays on Core Haptics when neither can be opened, the link is too slow or the switch is off. Plugging in or
   out changes over while the game runs.
   On by default: dualsense-haptics.txt next to controls.txt saying "off" turns it off, TOTK_DUALSENSE_HAPTICS=on|off decides
   first. The rumble switch and strength apply here too. TOTK_HAPTICS_CURVE (0.2..2, default 0.5) is the power the game's
   amplitudes are raised to: below 1 lifts the weak ones.
   A game that wants it has this file, dualsense_bluetooth.h and haptics_synth.h in its runtime folder. Included once, by gamepad_feedback.m,
   after its Core Haptics code.
   The grips have two modes, sound and the older controllers' motors, and macOS puts them in the second with every trigger
   effect it sets: the sound then plays to nobody (2026-12-13: no rumble at all while R2 was a bowstring, back in a menu).
   So ds_grips_wake sends the controller an output report that asks for neither motors nor anything else, which is sound
   again and leaves the triggers as they are: after the triggers change, and as a rumble begins or goes on. */
#include <CoreAudio/CoreAudio.h>
#include <IOKit/hid/IOHIDLib.h>
#include "haptics_call.h"   /* every Core Haptics call (report 81) */
#if __has_include("pad_speaker.h")
#include "pad_speaker.h"
#define DS_SPEAKER 1
#endif

static AudioObjectID dsDevice;          /* rumbleQueue: the open device, 0 none */
static AudioDeviceIOProcID dsProc;      /* rumbleQueue */
static BOOL dsPad, dsListening;         /* rumbleQueue: the rumble's controller is a DualSense; device changes are watched */
static int dsTries;                     /* rumbleQueue: openings that failed since the last change */
static double dsRate;                   /* set before the audio thread starts */
static float dsCurve = 0.5f;
static CFMutableArrayRef dsGrips;       /* rumbleQueue: the HID devices of the DualSenses on a cable, open while dsDevice is */
static _Atomic uint64_t dsWokenAt;
enum { DS_WAKE_MS = 100, DS_REPORT = 2, DS_REPORT_SIZE = 48, DS_REPORT_MAX = 64 };   /* an Edge's report is longer */
static _Atomic int dsChoice = -1;       /* the settings panel's pick, or the file's word once read; -1 not yet */

static int ds_switch(const char *env, const char *file, _Atomic int *choice, int start) {   /* start: with no file */
    const char *e = getenv(env);
    if (e && *e) {
        int on = !strcmp(e, "1") ? 1 : !strcmp(e, "0") ? 0 : feedback_word_on(e);
        if (on == FEEDBACK_BAD) { fprintf(stderr, "[haptics] %s\n", env); runtime_fail("a DualSense switch in the environment must be on or off"); }
        return on;
    }
    if (atomic_load(choice) < 0) {
        char word[16] = {0}; int on = start;
        if (runtime_setting_word(file, word, sizeof word) && (on = feedback_word_on(word)) == FEEDBACK_BAD) {
            fprintf(stderr, "[haptics] %s: not on or off; %s\n", file, start ? "on" : "off"); on = start;
        }
        atomic_store(choice, on);
    }
    return atomic_load(choice);
}
static int ds_haptics_wanted(void) { return ds_switch("TOTK_DUALSENSE_HAPTICS", "dualsense-haptics.txt", &dsChoice, 1); }

static OSStatus ds_prop(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope, void *out, UInt32 size) {
    AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain};
    return AudioObjectGetPropertyData(o, &a, 0, NULL, &size, out);
}
static NSString *ds_string(AudioObjectID o, AudioObjectPropertySelector sel) {
    CFStringRef s = NULL;
    return ds_prop(o, sel, kAudioObjectPropertyScopeGlobal, &s, sizeof s) == noErr && s ? CFBridgingRelease(s) : @"";
}
/* The device's only output stream's format, when it is the four float channels this file writes. */
static BOOL ds_format(AudioObjectID d, AudioStreamBasicDescription *f) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    AudioStreamID stream; UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(d, &a, 0, NULL, &size) != noErr || size != sizeof stream) return NO;
    if (ds_prop(d, a.mSelector, a.mScope, &stream, sizeof stream) != noErr ||
        ds_prop(stream, kAudioStreamPropertyVirtualFormat, kAudioObjectPropertyScopeGlobal, f, sizeof *f) != noErr) return NO;
    return f->mFormatID == kAudioFormatLinearPCM && (f->mFormatFlags & kAudioFormatFlagIsFloat) && f->mBitsPerChannel == 32 &&
           f->mChannelsPerFrame == 4 && f->mBytesPerFrame == 16 && f->mSampleRate >= 8000;
}
/* A DualSense's sound device: USB, known by Sony's product numbers in the model or by its name. */
static BOOL ds_is_dualsense(AudioObjectID d) {
    UInt32 transport = 0;
    if (ds_prop(d, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, &transport, sizeof transport) != noErr ||
        transport != kAudioDeviceTransportTypeUSB) return NO;
    NSString *model = ds_string(d, kAudioDevicePropertyModelUID).uppercaseString;
    return [model containsString:@"054C:0CE6"] || [model containsString:@"054C:0DF2"] ||
           [ds_string(d, kAudioObjectPropertyName).lowercaseString containsString:@"dualsense"];
}
static NSArray<NSNumber *> *ds_devices(void) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || !size) return @[];
    NSMutableData *ids = [NSMutableData dataWithLength:size];
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, ids.mutableBytes) != noErr) return @[];
    NSMutableArray *out = [NSMutableArray array];
    for (UInt32 i = 0; i < size / sizeof(AudioObjectID); i++) [out addObject:@(((const AudioObjectID *)ids.bytes)[i])];
    return out;
}

static OSStatus ds_render(AudioObjectID d, const AudioTimeStamp *now, const AudioBufferList *in, const AudioTimeStamp *inTime,
                          AudioBufferList *out, const AudioTimeStamp *outTime, void *ctx) {   /* the audio thread */
    (void)d; (void)now; (void)in; (void)inTime; (void)outTime; (void)ctx;
    if (!out->mNumberBuffers) return noErr;
    AudioBuffer *b = &out->mBuffers[0]; float *x = b->mData;
    memset(x, 0, b->mDataByteSize);
    if (b->mNumberChannels != 4) return noErr;
    int frames = (int)(b->mDataByteSize / 16);
    uint64_t start = runtime_now_ns() - (uint64_t)(frames * 1e9 / dsRate);
    for (int s = 0; s < 2; s++) haptics_render(&dsSide[s], x + 2 + s, 4, frames, start, dsRate, gain, dsCurve);
#ifdef DS_SPEAKER
    pad_speaker_read(x, frames);
#endif
    return noErr;
}
static int ds_hid_number(IOHIDDeviceRef d, CFStringRef key) {
    CFTypeRef v = IOHIDDeviceGetProperty(d, key); int n = 0;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberIntType, &n);
    return n;
}
static void ds_grips_open(void) {   /* rumbleQueue */
    dsGrips = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    IOHIDManagerRef m = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    IOHIDManagerSetDeviceMatching(m, (__bridge CFDictionaryRef)@{@kIOHIDVendorIDKey: @0x054c, @kIOHIDTransportKey: @"USB"});
    CFSetRef all = IOHIDManagerCopyDevices(m);
    for (id one in (__bridge NSSet *)all) {
        IOHIDDeviceRef d = (__bridge IOHIDDeviceRef)one;
        int product = ds_hid_number(d, CFSTR(kIOHIDProductIDKey));
        if (product != 0x0ce6 && product != 0x0df2) continue;
        IOReturn r = IOHIDDeviceOpen(d, kIOHIDOptionsTypeNone);
        if (r == kIOReturnSuccess) CFArrayAppendValue(dsGrips, d);
        else fprintf(stderr, "[haptics] the DualSense could not be opened (0x%x): no rumble while its triggers have an effect\n", r);
    }
    if (all) CFRelease(all);
    CFRelease(m);
}
static void ds_grips_close(void) {   /* rumbleQueue */
    for (CFIndex i = 0; dsGrips && i < CFArrayGetCount(dsGrips); i++) IOHIDDeviceClose((IOHIDDeviceRef)CFArrayGetValueAtIndex(dsGrips, i), kIOHIDOptionsTypeNone);
    if (dsGrips) CFRelease(dsGrips);
    dsGrips = NULL;
}
static void ds_grips_report(const uint8_t *report) {   /* rumbleQueue; DS_REPORT_MAX bytes */
    static BOOL failed;
    for (CFIndex i = 0; dsGrips && i < CFArrayGetCount(dsGrips); i++) {
        IOHIDDeviceRef d = (IOHIDDeviceRef)CFArrayGetValueAtIndex(dsGrips, i);
        int size = ds_hid_number(d, CFSTR(kIOHIDMaxOutputReportSizeKey));
        IOReturn r = IOHIDDeviceSetReport(d, kIOHIDReportTypeOutput, DS_REPORT, report, size >= DS_REPORT_SIZE && size <= DS_REPORT_MAX ? size : DS_REPORT_SIZE);
        if (r != kIOReturnSuccess && !failed) { failed = YES; fprintf(stderr, "[haptics] the DualSense did not take a report (0x%x; not logged again)\n", r); }
    }
}
static void ds_grips_send(void) { ds_grips_report((const uint8_t[DS_REPORT_MAX]){DS_REPORT}); }   /* every "set this" bit off */
#ifdef DS_SPEAKER
/* The sound device's channels 1 and 2 go to the headphone jack until the controller is told to use its speaker. The report
   sets only that (layout: Linux's hid-playstation), so the triggers and the grips stay as they are. While the controller is
   the Mac's own sound output its sound is left alone. */
static _Atomic int spChoice = -1;
static BOOL spOn, spListening;         /* rumbleQueue */
static int ds_speaker_wanted(void) { return ds_switch("TOTK_DUALSENSE_SPEAKER", "dualsense-speaker.txt", &spChoice, 0); }
static void ds_speaker_update(void) {   /* rumbleQueue, when anything it depends on changed */
    if (!spListening) {
        spListening = YES;
        AudioObjectPropertyAddress a = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &a, rumbleQueue, ^(UInt32 n, const AudioObjectPropertyAddress *p) {
            (void)n; (void)p; @autoreleasepool { ds_speaker_update(); }
        });
    }
    AudioObjectID output = 0;
    ds_prop(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, &output, sizeof output);
    BOOL on = dsDevice && output != dsDevice && ds_speaker_wanted();
    if (on == spOn) return;
    spOn = on;
    ds_grips_report((const uint8_t[DS_REPORT_MAX]){DS_REPORT, 0x80 | (on ? 0x20 : 0), on ? 0x80 : 0,   /* sets: the sound path, the speaker's volume, its preamp */
                                                                 [6] = on ? 0x64 : 0, [8] = on ? 0x30 : 0, [38] = on ? 2 : 0});
    pad_speaker_open(on ? dsRate : 0);
    fprintf(stderr, "[speaker] %s\n", on ? "the game's hand sounds also play on the DualSense's speaker" : "the DualSense's speaker is off");
}
#endif
#include "dualsense_bluetooth.h"
/* A rumble plays: any thread, under wantLock, with every value; sends at most ten times a second. */
static void ds_grips_wake(void) {
    uint64_t now = runtime_now_ns(), last = atomic_load_explicit(&dsWokenAt, memory_order_relaxed);
    if (atomic_load(&btOpen)) { ds_bt_sound(now); return; }
    if (!dsPlaying || (last && now - last < DS_WAKE_MS * NSEC_PER_MSEC) || !atomic_compare_exchange_strong(&dsWokenAt, &last, now)) return;
    dispatch_async(rumbleQueue, ^{ ds_grips_send(); });
}
/* The triggers were set: macOS sends that a little later, so after it and once more for a slow one. */
__attribute__((unused)) static void ds_grips_triggers(void) {
    if (!dsPlaying) return;
    if (atomic_load(&btOpen)) { atomic_store(&btTriggersAt, runtime_now_ns()); return; }
    for (int ms = 20; ms <= 120; ms += 100) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC), rumbleQueue, ^{ ds_grips_send(); });
}
static void ds_close(const char *why) {   /* rumbleQueue */
    if (!dsDevice) return;
    pthread_mutex_lock(&wantLock); atomic_store(&dsPlaying, 0); pthread_mutex_unlock(&wantLock);
    AudioDeviceStop(dsDevice, dsProc); AudioDeviceDestroyIOProcID(dsDevice, dsProc);
    dsDevice = 0; dsProc = NULL;
#ifdef DS_SPEAKER
    ds_speaker_update();
#endif
    ds_grips_close();
    fprintf(stderr, "[haptics] %s: rumble on Core Haptics\n", why);
}
static BOOL ds_open(AudioObjectID d) {   /* rumbleQueue */
    AudioStreamBasicDescription f;
    if (!ds_format(d, &f)) { fprintf(stderr, "[haptics] the DualSense's sound device has no four-channel output\n"); return NO; }
    AudioObjectPropertyAddress a = {kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioValueRange range = {128, 128}; UInt32 frames = 128;   /* 2.7 ms: this process's buffer only */
    if (ds_prop(d, kAudioDevicePropertyBufferFrameSizeRange, kAudioObjectPropertyScopeGlobal, &range, sizeof range) == noErr)
        frames = (UInt32)fmin(fmax(frames, range.mMinimum), range.mMaximum);
    AudioObjectSetPropertyData(d, &a, 0, NULL, sizeof frames, &frames);
    haptics_reset(&dsSide[0]); haptics_reset(&dsSide[1]); dsRate = f.mSampleRate;
    OSStatus err = AudioDeviceCreateIOProcID(d, ds_render, NULL, &dsProc);
    if (err == noErr && (err = AudioDeviceStart(d, dsProc)) != noErr) AudioDeviceDestroyIOProcID(d, dsProc);
    if (err != noErr) { dsProc = NULL; fprintf(stderr, "[haptics] opening the DualSense's sound device failed (%d)\n", (int)err); return NO; }
    dsDevice = d;
    for (int s = 0; s < 2; s++) { if (players[s]) haptics_stop(players[s]); forget_side(s); }   /* Core Haptics lets the grips go */
    ds_grips_open(); ds_grips_send();
    pthread_mutex_lock(&wantLock); atomic_store(&dsPlaying, 1); pthread_mutex_unlock(&wantLock);
    fprintf(stderr, "[haptics] DualSense on a cable: the game's HD rumble on its grips (%.0f Hz, %u frames)\n", dsRate, frames);
#ifdef DS_SPEAKER
    ds_speaker_update();
#endif
    return YES;
}
static void ds_update(void);
static void ds_watch(void) {   /* rumbleQueue, once: a cable in or out */
    if (dsListening) return;
    dsListening = YES;
    const char *c = getenv("TOTK_HAPTICS_CURVE");
    if (c) { char *end; double v = strtod(c, &end); if (end == c || *end || !(v >= 0.2) || v > 2) runtime_fail("TOTK_HAPTICS_CURVE must be a number from 0.2 to 2"); dsCurve = (float)v; }
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &a, rumbleQueue, ^(UInt32 n, const AudioObjectPropertyAddress *p) {
        (void)n; (void)p; @autoreleasepool { dsTries = 0; ds_update(); }
    });
}
/* Its sound device, or else its Bluetooth link, open exactly while the rumble's controller is a DualSense and the switch is on. */
static void ds_update(void) {   /* rumbleQueue */
    if (!dsPad || !ds_haptics_wanted()) { const char *why = dsPad ? "off (settings)" : "another controller"; ds_close(why); ds_bt_close(why); return; }
    ds_watch();
    AudioObjectID found = 0;
    for (NSNumber *n in ds_devices()) {
        AudioObjectID d = n.unsignedIntValue;
        if (d == dsDevice) return;   /* already on it */
        if (!found && ds_is_dualsense(d)) found = d;
    }
    ds_close("the cable is out");
    if (found) ds_bt_close("the cable is in");
    if ((found ? ds_open(found) : ds_bt_open()) || ++dsTries >= 4) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), rumbleQueue, ^{ @autoreleasepool { ds_update(); } });   /* just plugged in or connected: not ready yet */
}
static void ds_haptics_pad(BOOL is) {   /* main queue, once the rumble runs: what its controller is now */
    dispatch_async(rumbleQueue, ^{ @autoreleasepool { dsPad = is; dsTries = 0; ds_bt_close("a controller connected"); ds_update(); } });   /* its link may be a new one */
}

/* The settings panel's switch (key 1, runtime/settings_game.h; main queue): TOTK_DUALSENSE_HAPTICS decides first and the row
   is greyed out; a pick is saved in dualsense-haptics.txt and acts at once. */
int runtime_haptics_available(void) { return 1; }
int runtime_haptics_locked(void) { const char *e = getenv("TOTK_DUALSENSE_HAPTICS"); return e && *e; }
int runtime_haptics_choice(void) { return ds_haptics_wanted(); }
void runtime_haptics_choose(int on) {
    if (runtime_haptics_locked()) return;
    atomic_store(&dsChoice, !!on);
    runtime_setting_save("dualsense-haptics.txt", on ? "on" : "off", "DualSense haptics setting");
    if (rumbleQueue) dispatch_async(rumbleQueue, ^{ @autoreleasepool { dsTries = 0; ds_update(); } });
}
#ifdef DS_SPEAKER
int runtime_speaker_locked(void) { const char *e = getenv("TOTK_DUALSENSE_SPEAKER"); return e && *e; }
int runtime_speaker_choice(void) { return ds_speaker_wanted(); }
void runtime_speaker_choose(int on) {
    if (runtime_speaker_locked()) return;
    atomic_store(&spChoice, !!on);
    runtime_setting_save("dualsense-speaker.txt", on ? "on" : "off", "DualSense speaker setting");
    if (rumbleQueue) dispatch_async(rumbleQueue, ^{ @autoreleasepool { ds_speaker_update(); } });
}
#endif
