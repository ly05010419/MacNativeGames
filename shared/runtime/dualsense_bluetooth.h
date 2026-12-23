/* The same waveform (runtime/haptics_synth.h) on a DualSense's grips over Bluetooth, where the controller is no sound device:
   it goes out in HID reports, 3 kHz, signed 8-bit, left and right, 64 pairs a report, so one every 21.3 ms. The first
   of a rumble is report 0x33, which sets the sound up, the others 0x32; each ends in a CRC-32 that starts from the byte 0xA2.
   Reports go out only while something rumbles and 150 ms after; in between the thread sleeps.
   The link carries that only while macOS gives the game its Game Mode (full screen): measured 2026-12-14, 47 reports a
   second, 0.3 ms each; without it 33, each held for 30 ms. When sends take that long the rumble goes back to Core Haptics,
   and this is tried again after 10 s, then 20, 40 and 60.
   The trigger effects are macOS's own, and each puts the grips in the motors' mode: a report that sets nothing (0x31)
   puts them back, at a rumble's start, after a trigger effect and twice a second.
   Included once, by dualsense_haptics.h, which opens and closes it. */
enum { BT_PAIRS = 64, BT_RATE = 3000, BT_STEP = 8, BT_FIRST_SIZE = 206, BT_NEXT_SIZE = 142, BT_CONTROL_SIZE = 78, BT_TAIL_MS = 150,
       BT_SLOW_MS = 14, BT_RETRY_S = 10, BT_RETRY_MAX_S = 60, BT_FAILS = 3 };
static const uint64_t BT_BLOCK_NS = 1000000000ull * BT_PAIRS / BT_RATE;

static uint32_t bt_crc(const uint8_t *p, size_t n) {
    uint32_t c = ~0u;
    for (size_t i = 0; i <= n; i++) { c ^= i ? p[i - 1] : 0xa2; for (int b = 0; b < 8; b++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); }
    return ~c;
}
static int bt_seal(uint8_t *r, int size) {
    uint32_t c = bt_crc(r, (size_t)size - 4);
    for (int i = 0; i < 4; i++) r[size - 4 + i] = (uint8_t)(c >> 8 * i);
    return size;
}
/* index: 0 for a rumble's first report. Returns the size. */
static int bt_sound_report(uint8_t r[BT_FIRST_SIZE], unsigned index, unsigned seq, const int8_t pcm[BT_PAIRS * 2]) {
    int at = index ? 9 : 13;
    memset(r, 0, BT_FIRST_SIZE);
    r[0] = index ? 0x32 : 0x33; r[1] = (uint8_t)(seq << 4); r[2] = 0x91;
    if (index) { r[3] = 3; r[4] = 0x62; r[5] = 48; r[6] = (uint8_t)(index * 2); }
    else { r[3] = 7; r[4] = 0xfe; memset(r + 5, 48, 5); }
    r[at - 2] = 0xd2; r[at - 1] = BT_PAIRS; memcpy(r + at, pcm, BT_PAIRS * 2);
    return bt_seal(r, index ? BT_NEXT_SIZE : BT_FIRST_SIZE);
}
static int bt_control_report(uint8_t r[BT_FIRST_SIZE], unsigned seq) {   /* every "set this" bit off */
    memset(r, 0, BT_FIRST_SIZE); r[0] = 0x31; r[1] = (uint8_t)(seq << 4); r[2] = 0x10;
    return bt_seal(r, BT_CONTROL_SIZE);
}

static IOHIDDeviceRef btPad;                 /* rumbleQueue; the thread's while it runs */
static pthread_t btThread;                   /* rumbleQueue */
static dispatch_semaphore_t btSignal;
static _Atomic int btOpen, btStop;
static int btStreaming;                      /* wantLock: the thread reads the queued values */
static _Atomic uint64_t btSoundAt, btTriggersAt;
static int btRetry;                          /* rumbleQueue: the next wait for a faster link, in seconds */
static unsigned btLife;                      /* rumbleQueue: counts openings, so a late block knows its own is over */

static void ds_bt_play(void);
static void ds_bt_close(const char *why);

/* wantLock, before a value is queued: while the thread sleeps nobody takes them, so the old ones go. */
static void ds_bt_queue(HapticsSide *s) {
    if (atomic_load(&btOpen) && !btStreaming) atomic_store(&s->tail, atomic_load(&s->head));
}
static void ds_bt_sound(uint64_t now) {   /* wantLock: something rumbles */
    atomic_store(&btSoundAt, now);
    if (!btStreaming) dispatch_semaphore_signal(btSignal);
}
static void bt_stream(BOOL on) { pthread_mutex_lock(&wantLock); btStreaming = on; pthread_mutex_unlock(&wantLock); }
static void *bt_run(void *arg) {
    const unsigned life = (unsigned)(uintptr_t)arg;
    pthread_setname_np("dualsense-bluetooth");
    unsigned seq = 0, index = 0; uint64_t due = 0, control = 0; double held = 0; int fails = 0; BOOL streaming = NO;
    while (!atomic_load(&btStop)) {
        uint64_t now = runtime_now_ns(), sound = atomic_load(&btSoundAt), triggers = atomic_load(&btTriggersAt);
        BOOL sounds = sound && (now < sound || now - sound < BT_TAIL_MS * NSEC_PER_MSEC);
        if (!sounds) {
            if (streaming) { streaming = NO; bt_stream(NO); continue; }
            dispatch_semaphore_wait(btSignal, DISPATCH_TIME_FOREVER);
            continue;
        }
        uint8_t r[BT_FIRST_SIZE];
        if (!streaming) { streaming = YES; bt_stream(YES); index = 0; control = 0; held = 0; due = now + BT_BLOCK_NS; }
        if (now >= control) {
            int size = bt_control_report(r, seq++ & 15);
            IOHIDDeviceSetReport(btPad, kIOHIDReportTypeOutput, r[0], r, size);
            control = now + (triggers && now - triggers < 200 * NSEC_PER_MSEC ? 40 : 500) * NSEC_PER_MSEC;
        } else if (triggers && now > triggers && now - triggers < 200 * NSEC_PER_MSEC && control - now > 40 * NSEC_PER_MSEC) control = now + 20 * NSEC_PER_MSEC;
        now = runtime_now_ns();
        if (now < due) { uint64_t left = due - now; nanosleep(&(struct timespec){0, (long)left}, NULL); }
        else if (now - due > 2 * BT_BLOCK_NS) due = now;   /* after a stall: on from here, no burst */
        float x[BT_PAIRS * 2]; int8_t pcm[BT_PAIRS * 2];
        for (int from = 0; from < BT_PAIRS; from += BT_STEP)
            for (int s = 0; s < 2; s++)
                haptics_render(&dsSide[s], x + from * 2 + s, 2, BT_STEP, due - BT_BLOCK_NS + BT_BLOCK_NS * (uint64_t)from / BT_PAIRS, BT_RATE, gain, dsCurve);
        for (int i = 0; i < BT_PAIRS * 2; i++) pcm[i] = (int8_t)lroundf(fminf(fmaxf(x[i], -1), 1) * 127);
        int size = bt_sound_report(r, index, seq++ & 15, pcm); index++;
        uint64_t before = runtime_now_ns();
        IOReturn e = IOHIDDeviceSetReport(btPad, kIOHIDReportTypeOutput, r[0], r, size);
        held += ((runtime_now_ns() - before) / 1e6 - held) * 0.1;
        due += BT_BLOCK_NS;
        fails = e == kIOReturnSuccess ? 0 : fails + 1;
        if (fails < BT_FAILS && held < BT_SLOW_MS) continue;
        /* gone, or too slow: back to Core Haptics before the thread sleeps */
        const BOOL gone = fails >= BT_FAILS; const double ms = held;
        pthread_mutex_lock(&wantLock); btStreaming = 0; atomic_store(&dsPlaying, 0); pthread_mutex_unlock(&wantLock);
        streaming = NO; fails = 0; atomic_store(&btSoundAt, 0);
        dispatch_async(rumbleQueue, ^{ @autoreleasepool {
            if (life != btLife || !btPad) return;
            if (gone) { fprintf(stderr, "[haptics] the DualSense stopped taking reports (0x%x)\n", e); ds_bt_close("no Bluetooth link"); return; }
            fprintf(stderr, "[haptics] Bluetooth is too slow for the DualSense's haptics (%.0f ms a report; full screen gives it more): rumble on Core Haptics, trying again in %d s\n", ms, btRetry);
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, btRetry * (int64_t)NSEC_PER_SEC), rumbleQueue, ^{ @autoreleasepool { if (life == btLife && btPad) ds_bt_play(); } });
            btRetry = btRetry * 2 < BT_RETRY_MAX_S ? btRetry * 2 : BT_RETRY_MAX_S;
        } });
    }
    return NULL;
}
static void ds_bt_play(void) {   /* rumbleQueue: the grips are this file's from here on */
    for (int s = 0; s < 2; s++) { if (players[s]) haptics_stop(players[s]); forget_side(s); }
    pthread_mutex_lock(&wantLock);
    haptics_reset(&dsSide[0]); haptics_reset(&dsSide[1]); atomic_store(&dsPlaying, 1);
    pthread_mutex_unlock(&wantLock);
}
static IOHIDDeviceRef bt_find(void) {
    IOHIDManagerRef m = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    IOHIDManagerSetDeviceMatching(m, (__bridge CFDictionaryRef)@{@kIOHIDVendorIDKey: @0x054c, @kIOHIDTransportKey: @"Bluetooth"});
    CFSetRef all = IOHIDManagerCopyDevices(m); IOHIDDeviceRef found = NULL;
    for (id one in (__bridge NSSet *)all) {
        IOHIDDeviceRef d = (__bridge IOHIDDeviceRef)one; int product = ds_hid_number(d, CFSTR(kIOHIDProductIDKey));
        NSString *transport = (__bridge NSString *)IOHIDDeviceGetProperty(d, CFSTR(kIOHIDTransportKey));
        if (!found && (product == 0x0ce6 || product == 0x0df2) && [transport isEqualToString:@"Bluetooth"]) found = (IOHIDDeviceRef)CFRetain(d);
    }
    if (all) CFRelease(all);
    CFRelease(m);
    return found;
}
static BOOL ds_bt_open(void) {   /* rumbleQueue */
    if (btPad) return YES;
    IOHIDDeviceRef d = bt_find();
    if (!d) return NO;
    IOReturn r = IOHIDDeviceOpen(d, kIOHIDOptionsTypeNone);
    if (r != kIOReturnSuccess) { fprintf(stderr, "[haptics] the DualSense could not be opened over Bluetooth (0x%x)\n", r); CFRelease(d); return NO; }
    if (!btSignal) btSignal = dispatch_semaphore_create(0);
    btPad = d; btLife++; btRetry = BT_RETRY_S; btStreaming = 0;
    atomic_store(&btStop, 0); atomic_store(&btSoundAt, 0); atomic_store(&btTriggersAt, 0);
    pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_set_qos_class_np(&attr, QOS_CLASS_USER_INTERACTIVE, 0);
    int failed = pthread_create(&btThread, &attr, bt_run, (void *)(uintptr_t)btLife);
    pthread_attr_destroy(&attr);
    if (failed) { fprintf(stderr, "[haptics] no thread for the DualSense over Bluetooth (%d)\n", failed); IOHIDDeviceClose(d, kIOHIDOptionsTypeNone); CFRelease(d); btPad = NULL; return NO; }
    atomic_store(&btOpen, 1); ds_bt_play();
    fprintf(stderr, "[haptics] DualSense over Bluetooth: the game's HD rumble on its grips (%d Hz)\n", BT_RATE);
    return YES;
}
static void ds_bt_close(const char *why) {   /* rumbleQueue */
    if (!btPad) return;
    pthread_mutex_lock(&wantLock); atomic_store(&dsPlaying, 0); atomic_store(&btOpen, 0); pthread_mutex_unlock(&wantLock);
    atomic_store(&btStop, 1); dispatch_semaphore_signal(btSignal); pthread_join(btThread, NULL);
    IOHIDDeviceClose(btPad, kIOHIDOptionsTypeNone); CFRelease(btPad); btPad = NULL; btLife++; btStreaming = 0;
    fprintf(stderr, "[haptics] %s: rumble on Core Haptics\n", why);
}
