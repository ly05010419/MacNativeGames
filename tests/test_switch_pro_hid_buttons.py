"""Switch Pro Controller 0x30 HID button fallback tests:
1) Pure-C state machine, 0x30 decode, face_by_position parity, and hid_open ownership rules (UBSan).
2) Real Objective-C integration probe against shared/runtime/gamepad_feedback.m + gamepad.m
   (two-controller ownership anti-crosstalk, idle guard, sustained discrepancy takeover,
   face_by_position layout switching, and native GameController recovery).
3) Cross-game (macOS) and iOS SDK clang -fsyntax-only verification with -Wall -Wextra -Werror.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
ODYSSEY = ROOT / 'games/odyssey'

OBJC_PROBE = r'''
/* Real gamepad_feedback.m integration probe with mocked IOHID and fake GCController. */
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#import <IOKit/hid/IOHIDManager.h>
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* Controllable fake IOKit HID layer so hid_open/hid_buttons_start/hid_close_now/hid_close_unused execute real code paths. */
static CFStringRef fakeDeviceTokens[4];
static CFStringRef fakeDeviceNames[4];
static int fakeDeviceVendors[4];
static int fakeDeviceProducts[4];
static int fakeDeviceCount = 1;
static int fakeHidAvailable = 1;
static int fakeGyroEnabled = 0;
static int fakeRumbleEnabled = 0;
static int fakeOpenCalls = 0, fakeCloseCalls = 0;
static IOHIDDeviceRef fakeOpenedDevice = NULL;
static _Atomic int fakeEventSeq = 0;
static _Atomic int fakeNeutralRumbleSeq = 0;
static _Atomic int fakeCloseSeq = 0;
static _Atomic int fakeNeutralRumbleSeqByIdx[4];
static _Atomic int fakeCloseSeqByIdx[4];
static _Atomic int fakeCloseCountByIdx[4];

static int fake_dev_index(IOHIDDeviceRef d) {
    for (int i = 0; i < 4; i++) {
        if (fakeDeviceTokens[i] && d == (IOHIDDeviceRef)fakeDeviceTokens[i]) return i;
    }
    return -1;
}

static IOHIDManagerRef fake_mgr_create(CFAllocatorRef a, IOOptionBits o) {
    (void)a; (void)o;
    return (IOHIDManagerRef)CFRetain(CFSTR("fake-hid-mgr"));
}
static void fake_mgr_match(IOHIDManagerRef m, CFDictionaryRef d) { (void)m; (void)d; }
static void fake_mgr_match_multi(IOHIDManagerRef m, CFArrayRef a) { (void)m; (void)a; }
static IOReturn fake_mgr_open(IOHIDManagerRef m, IOOptionBits o) { (void)m; (void)o; return kIOReturnSuccess; }
static CFSetRef fake_mgr_copy(IOHIDManagerRef m) {
    (void)m;
    if (!fakeHidAvailable || fakeDeviceCount <= 0) return NULL;
    const void *vals[4];
    for (int i = 0; i < fakeDeviceCount; i++) vals[i] = fakeDeviceTokens[i];
    return CFSetCreate(kCFAllocatorDefault, vals, fakeDeviceCount, &kCFTypeSetCallBacks);
}
static CFTypeRef fake_dev_get_prop(IOHIDDeviceRef d, CFStringRef key) {
    int idx = fake_dev_index(d);
    if (idx < 0 || idx >= fakeDeviceCount) return NULL;
    if (CFStringCompare(key, CFSTR(kIOHIDProductKey), 0) == kCFCompareEqualTo) {
        return fakeDeviceNames[idx];
    }
    if (CFStringCompare(key, CFSTR(kIOHIDVendorIDKey), 0) == kCFCompareEqualTo && fakeDeviceVendors[idx]) {
        return (__bridge CFTypeRef)@(fakeDeviceVendors[idx]);
    }
    if (CFStringCompare(key, CFSTR(kIOHIDProductIDKey), 0) == kCFCompareEqualTo && fakeDeviceProducts[idx]) {
        return (__bridge CFTypeRef)@(fakeDeviceProducts[idx]);
    }
    return NULL;
}
static IOReturn fake_dev_open(IOHIDDeviceRef d, IOOptionBits o) {
    (void)o;
    fakeOpenCalls++;
    fakeOpenedDevice = d;
    return kIOReturnSuccess;
}
static IOReturn fake_dev_close(IOHIDDeviceRef d, IOOptionBits o) {
    (void)o;
    fakeCloseCalls++;
    int seq = atomic_fetch_add(&fakeEventSeq, 1) + 1;
    atomic_store(&fakeCloseSeq, seq);
    int idx = fake_dev_index(d);
    if (idx >= 0) {
        atomic_store(&fakeCloseSeqByIdx[idx], seq);
        atomic_fetch_add(&fakeCloseCountByIdx[idx], 1);
    }
    return kIOReturnSuccess;
}
static void fake_dev_sched(IOHIDDeviceRef d, CFRunLoopRef rl, CFStringRef mode) { (void)d; (void)rl; (void)mode; }
static void fake_dev_unsched(IOHIDDeviceRef d, CFRunLoopRef rl, CFStringRef mode) { (void)d; (void)rl; (void)mode; }
static void fake_dev_reg_cb(IOHIDDeviceRef d, uint8_t *r, CFIndex l, IOHIDReportCallback cb, void *ctx) {
    (void)d; (void)r; (void)l; (void)cb; (void)ctx;
}
static void fake_dev_reg_ts_cb(IOHIDDeviceRef d, uint8_t *r, CFIndex l, IOHIDReportWithTimeStampCallback cb, void *ctx) {
    (void)d; (void)r; (void)l; (void)cb; (void)ctx;
}
static IOReturn fake_dev_set_report(IOHIDDeviceRef d, IOHIDReportType t, CFIndex id, const uint8_t *r, CFIndex l) {
    (void)t; (void)r; (void)l;
    if (id == 0x10) {
        int seq = atomic_fetch_add(&fakeEventSeq, 1) + 1;
        atomic_store(&fakeNeutralRumbleSeq, seq);
        int idx = fake_dev_index(d);
        if (idx >= 0) atomic_store(&fakeNeutralRumbleSeqByIdx[idx], seq);
    }
    return kIOReturnSuccess;
}

#define IOHIDManagerCreate fake_mgr_create
#define IOHIDManagerSetDeviceMatching fake_mgr_match
#define IOHIDManagerSetDeviceMatchingMultiple fake_mgr_match_multi
#define IOHIDManagerOpen fake_mgr_open
#define IOHIDManagerCopyDevices fake_mgr_copy
#define IOHIDDeviceGetProperty fake_dev_get_prop
#define IOHIDDeviceOpen fake_dev_open
#define IOHIDDeviceClose fake_dev_close
#define IOHIDDeviceScheduleWithRunLoop fake_dev_sched
#define IOHIDDeviceUnscheduleFromRunLoop fake_dev_unsched
#define IOHIDDeviceRegisterInputReportCallback fake_dev_reg_cb
#define IOHIDDeviceRegisterInputReportWithTimeStampCallback fake_dev_reg_ts_cb
#define IOHIDDeviceSetReport fake_dev_set_report

#define RUNTIME_GAMEPAD_SWITCH_BUTTONS_DEFINED
#include "gamepad_feedback.m"

#undef IOHIDManagerCreate
#undef IOHIDManagerSetDeviceMatching
#undef IOHIDManagerSetDeviceMatchingMultiple
#undef IOHIDManagerOpen
#undef IOHIDManagerCopyDevices
#undef IOHIDDeviceGetProperty
#undef IOHIDDeviceOpen
#undef IOHIDDeviceClose
#undef IOHIDDeviceScheduleWithRunLoop
#undef IOHIDDeviceUnscheduleFromRunLoop
#undef IOHIDDeviceRegisterInputReportCallback
#undef IOHIDDeviceRegisterInputReportWithTimeStampCallback
#undef IOHIDDeviceSetReport

static uint64_t fakeNowNs = 1000000000ULL;
static void *lastBtnController;
static uint16_t lastBtnRaw;
static int btnCalls;

uint64_t runtime_now_ns(void) { return fakeNowNs; }
int runtime_dsu_motion_active(void) { return 0; }
int runtime_gyro_enabled(void) { return fakeGyroEnabled; }
int runtime_rumble_enabled(void) { return fakeRumbleEnabled; }
int runtime_gamepad_game_input(void) { return 1; }
int runtime_save_opened(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
void runtime_motion_live(int on) { (void)on; }
void runtime_motion_deadzone_default(double v) { (void)v; }
void runtime_motion_feed(const double a[3], const double g[3], uint64_t t) { (void)a; (void)g; (void)t; }
int runtime_motion_axes(const char *axes) { (void)axes; return 0; }
void runtime_gamepad_switch_left(void *c, int x, int y) { (void)c; (void)x; (void)y; }
void runtime_gamepad_switch_right(void *c, int x, int y) { (void)c; (void)x; (void)y; }
void runtime_gamepad_switch_capture(void *c, int down) { (void)c; (void)down; }
void runtime_gamepad_hid_battery(int side, int percent) { (void)side; (void)percent; }
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *reads) { *values = *reads = 0; }
uint8_t *runtime_module_base(const char *name) { (void)name; return NULL; }
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); abort(); }

void runtime_gamepad_switch_buttons(void *controller, uint16_t raw_buttons) {
    lastBtnController = controller;
    lastBtnRaw = raw_buttons;
    btnCalls++;
}

@interface FakePad : NSObject
@property (nonatomic, copy) NSString *vendorName;
@property (nonatomic, copy) NSString *productCategory;
@end
@implementation FakePad
- (id)motion { return nil; }
- (id)haptics { return nil; }
- (GCExtendedGamepad *)extendedGamepad { return nil; }
@end

int main(void) { @autoreleasepool {
    fakeDeviceTokens[0] = CFSTR("fake-switch-pro-device-0");
    fakeDeviceTokens[1] = CFSTR("fake-switch-pro-device-1");
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    fakeDeviceNames[1] = CFSTR("Pro Controller");
    fakeDeviceCount = 1;

    /* 1. is_switch_pro_pad matching: Pro Controller / 8BitDo Switch-mode yes; Joy-Con / DualSense no. */
    FakePad *pro1 = [FakePad new];
    pro1.vendorName = @"Pro Controller"; pro1.productCategory = @"Switch Pro Controller";
    FakePad *pro2 = [FakePad new];
    pro2.vendorName = @"Pro Controller"; pro2.productCategory = @"HID";
    FakePad *joycon = [FakePad new];
    joycon.vendorName = @"Joy-Con (L/R)"; joycon.productCategory = @"Nintendo Switch Joy-Con (L/R)";
    FakePad *ds = [FakePad new];
    ds.vendorName = @"DualSense Wireless Controller"; ds.productCategory = @"DualSense";

    assert(is_switch_pro_pad((GCController *)pro1));
    assert(is_switch_pro_pad((GCController *)pro2));
    assert(!is_switch_pro_pad((GCController *)joycon));
    assert(!is_switch_pro_pad((GCController *)ds));

    /* 2. Attach Joy-Con first (with gyro/rumble off): must NOT open Switch Pro buttons stream. */
    runtime_feedback_attach((GCController *)joycon);
    assert(!hidButtons && !btnPad && !hidDevice);

    /* 3. Attach Switch Pro #1: opens 0x2009 and owns hidDevice. */
    runtime_feedback_attach((GCController *)pro1);
    assert(hidButtons && btnPad == (GCController *)pro1 && hidDevice != NULL && hidProduct == 0x2009);
    assert(fakeOpenCalls == 1);

    /* 4. Attach Switch Pro #2 while #1 holds hidDevice:
          hid_open MUST reject #2 with kIOReturnExclusiveAccess; #2 must NOT hijack #1's handle! */
    assert(hid_open((GCController *)pro2, 0x2009) == kIOReturnExclusiveAccess);
    runtime_feedback_attach((GCController *)pro2);
    assert(hidButtons && btnPad == (GCController *)pro1);
    assert(fakeOpenCalls == 1);

    /* 5. Same controller #1 CAN share its own 0x2009 device, but NOT a 0x2007 Joy-Con handle. */
    assert(hid_open((GCController *)pro1, 0x2009) == kIOReturnSuccess);
    assert(hid_open((GCController *)pro1, 0x2007) == kIOReturnExclusiveAccess);

    /* 6. Real hid_report delivers Switch Pro 0x30 raw buttons to pro1, with face layout deferred to gamepad.m. */
    uint8_t report[49] = {0};
    report[3] = 0x08 | 0x40;   /* A + R */
    report[4] = 0x02 | 0x20;   /* Plus + Capture (Capture excluded from button bits) */
    report[5] = 0x04;          /* D-pad Right */
    hid_report(hidDevice, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 0x30, report, sizeof report);
    assert(btnCalls == 1 && lastBtnController == (__bridge void *)pro1);
    assert(lastBtnRaw == (SWITCH_BTN_A | SWITCH_BTN_R | SWITCH_BTN_PLUS | SWITCH_BTN_DRIGHT));

    /* 7. Detach pro2 (non-owner) must NOT stop pro1's button stream. */
    runtime_feedback_detach((GCController *)pro2);
    assert(hidButtons && btnPad == (GCController *)pro1);

    /* 8. Detach pro1 clears button stream and synchronously closes device (no pending rumble). */
    runtime_feedback_detach((GCController *)pro1);
    assert(!hidButtons && !btnPad && lastBtnController == NULL && lastBtnRaw == 0);
    assert(!hidDevice && hidProduct == 0 && fakeCloseCalls == 1);

    /* 9. If hidDevice is already open for a right Joy-Con (0x2007) owned by joycon,
          hid_buttons_start(pro1) must go through hid_open() and be REJECTED (no bypass!). */
    assert(hid_open((GCController *)joycon, 0x2007) == kIOReturnSuccess);
    hidMotion = YES; motionPad = (GCController *)joycon; hidJoyConRight = YES;
    hid_buttons_start((GCController *)pro1);
    assert(!hidButtons && !btnPad);
    hidMotion = NO; motionPad = nil; hidJoyConRight = NO;
    hid_close_now();
    assert(!hidDevice);

    /* 10. If hidDevice is open via hid_imu_start (imuProfile != NULL), hid_buttons_start must be REJECTED. */
    assert(hid_open((GCController *)ds, 0x2009) == kIOReturnSuccess);
    imuProfile = &hid_imu_profiles[0]; hidMotion = YES; motionPad = (GCController *)ds;
    hid_buttons_start((GCController *)pro1);
    assert(!hidButtons && !btnPad);

    /* 11. [R1 #4] Detaching old IMU pad synchronously clears hidDevice & imuProfile so a Pro
           attaching immediately afterwards is NOT rejected by stale imuProfile state. */
    runtime_feedback_detach((GCController *)ds);
    assert(!hidMotion && !motionPad && !hidDevice && imuProfile == NULL && hidProduct == 0);
    runtime_feedback_attach((GCController *)pro1);
    assert(hidButtons && btnPad == (GCController *)pro1 && hidDevice != NULL && hidProduct == 0x2009);
    runtime_feedback_detach((GCController *)pro1);
    assert(!hidDevice);

    /* 11b. Even if a stale unused hidDevice still carries imuProfile (!hidMotion && !hidRumble && !hidButtons),
            hid_open closes it synchronously before opening for the new Pro. */
    assert(hid_open((GCController *)ds, 0x2009) == kIOReturnSuccess);
    imuProfile = &hid_imu_profiles[0];
    assert(hid_open((GCController *)pro1, 0x2009) == kIOReturnSuccess);
    assert(hidDevice != NULL && imuProfile == NULL && hidProduct == 0x2009);
    hid_close_now();
    assert(!hidDevice);

    /* 12. [R1 #2] Multi same-model 057e:2009 disambiguation:
           Two identical 057e:2009 devices cannot be uniquely matched -> refuse arbitrary anyObject! */
    fakeDeviceCount = 2;
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    fakeDeviceNames[1] = CFSTR("Pro Controller");
    int opensBefore = fakeOpenCalls;
    runtime_feedback_attach((GCController *)pro1);
    assert(!hidButtons && !btnPad && !hidDevice && fakeOpenCalls == opensBefore);

    /* One unknown (NULL) product name alongside a matching name is also ambiguous -> refused. */
    fakeDeviceNames[0] = NULL;
    fakeDeviceNames[1] = CFSTR("Pro Controller");
    runtime_feedback_attach((GCController *)pro1);
    assert(!hidButtons && !btnPad && !hidDevice && fakeOpenCalls == opensBefore);

    /* Distinct product names with unique match -> opens the exact matching physical device! */
    fakeDeviceNames[0] = CFSTR("8BitDo Pro 2");
    fakeDeviceNames[1] = CFSTR("Pro Controller");
    runtime_feedback_attach((GCController *)pro1);
    assert(hidButtons && btnPad == (GCController *)pro1 && hidDevice == (IOHIDDeviceRef)fakeDeviceTokens[1]);
    runtime_feedback_detach((GCController *)pro1);
    assert(!hidDevice);
    fakeDeviceCount = 1;
    fakeDeviceNames[0] = CFSTR("Pro Controller");

    /* 13. [R1 #3] Non-FEEDBACK_KEEP_FIRST takeover: Joy-Con attaching after Switch Pro releases
           Pro's hidButtons/btnPad so Joy-Con acquires HID motion and HID rumble without rejection. */
    assert(FEEDBACK_KEEP_FIRST == 0);
    fakeGyroEnabled = 1; fakeRumbleEnabled = 0;
    runtime_feedback_attach((GCController *)pro1);
    assert(hidButtons && btnPad == (GCController *)pro1 && hidProduct == 0x2009);
    runtime_feedback_attach((GCController *)joycon);
    assert(!hidButtons && !btnPad && lastBtnController == NULL);
    assert(hidMotion && motionPad == (GCController *)joycon && hidProduct == 0x2007);
    runtime_feedback_detach((GCController *)joycon);
    assert(!hidMotion && !hidDevice);

    /* Joy-Con rumble takeover after Switch Pro also releases Pro's hidButtons. */
    fakeGyroEnabled = 0; fakeRumbleEnabled = 1;
    runtime_feedback_attach((GCController *)pro1);
    assert(hidButtons && btnPad == (GCController *)pro1 && hidProduct == 0x2009);
    runtime_feedback_attach((GCController *)joycon);
    assert(!hidButtons && !btnPad && lastBtnController == NULL);
    assert(hidRumble && hidRumblePad == (GCController *)joycon && hidProduct == 0x2007);
    runtime_feedback_detach((GCController *)joycon);
    /* Drain deferred neutral-rumble close before next test. */
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(!hidRumble && !hidDevice && !hidRumblePending);

    /* 14. [R1 #4] Neutral rumble flush semantics preserved when hid_rumble_stop closes device:
           device stays open while neutral 0x10 report flushes on rumbleQueue -> hidOut, then closes AFTER. */
    fakeGyroEnabled = 0; fakeRumbleEnabled = 1;
    atomic_store(&fakeEventSeq, 0);
    atomic_store(&fakeNeutralRumbleSeq, 0);
    atomic_store(&fakeCloseSeq, 0);
    assert(hid_rumble_start((GCController *)pro1));
    assert(hidRumble && hidDevice != NULL && !hidRumblePending);
    hid_rumble_stop();
    /* Immediately after stop: close MUST still be deferred pending neutral rumble flush! */
    assert(!hidRumble && hidRumblePending && hidDevice != NULL);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(!hidDevice && !hidRumblePending);
    int neutralSeq = atomic_load(&fakeNeutralRumbleSeq);
    int closeSeq = atomic_load(&fakeCloseSeq);
    assert(neutralSeq > 0 && closeSeq > neutralSeq);

    /* 15. [R2 #5] New controller takeover via hid_open while old controller has hidRumblePending:
           old handle is detached (NOT synchronously closed!) so its neutral 0x10 report flushes
           on rumbleQueue -> hidOut BEFORE old handle closes, while new pad opens immediately. */
    CFStringRef dev0Tok = CFSTR("fake-switch-pro-device-0");
    CFStringRef dev1Tok = CFSTR("fake-joycon-or-imu-device-1");
    fakeDeviceTokens[0] = dev0Tok;
    fakeDeviceTokens[1] = dev1Tok;
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    fakeDeviceCount = 1;
    fakeGyroEnabled = 0; fakeRumbleEnabled = 1;
    for (int i = 0; i < 4; i++) {
        atomic_store(&fakeNeutralRumbleSeqByIdx[i], 0);
        atomic_store(&fakeCloseSeqByIdx[i], 0);
        atomic_store(&fakeCloseCountByIdx[i], 0);
    }
    atomic_store(&fakeEventSeq, 0);
    runtime_feedback_attach((GCController *)pro1);
    assert(hidRumble && hidButtons && hidDevice == (IOHIDDeviceRef)dev0Tok && hidProduct == 0x2009);

    /* Pause rumbleQueue so takeover occurs deterministically BEFORE neutral 0x10 flushes. */
    dispatch_semaphore_t pauseTakeover = dispatch_semaphore_create(0);
    dispatch_async(rumbleQueue, ^{ dispatch_semaphore_wait(pauseTakeover, DISPATCH_TIME_FOREVER); });

    /* Switch visible HID device to dev1Tok for incoming Joy-Con takeover. */
    fakeDeviceTokens[0] = dev1Tok;
    fakeDeviceTokens[1] = dev0Tok;
    fakeDeviceNames[0] = CFSTR("Joy-Con (R)");
    runtime_feedback_attach((GCController *)joycon);
    /* New Joy-Con opened dev1Tok immediately; old Pro dev0Tok (now at index 1) MUST NOT be closed yet! */
    assert(hidRumble && hidRumblePad == (GCController *)joycon && hidDevice == (IOHIDDeviceRef)dev1Tok && hidProduct == 0x2007);
    assert(atomic_load(&fakeCloseSeqByIdx[1]) == 0);

    dispatch_semaphore_signal(pauseTakeover);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    /* Old Pro dev0Tok received neutral 0x10 BEFORE closing; new Joy-Con dev1Tok stayed open! */
    assert(atomic_load(&fakeNeutralRumbleSeqByIdx[1]) > 0);
    assert(atomic_load(&fakeCloseSeqByIdx[1]) > atomic_load(&fakeNeutralRumbleSeqByIdx[1]));
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 0 && hidDevice == (IOHIDDeviceRef)dev1Tok);
    runtime_feedback_detach((GCController *)joycon);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(!hidDevice && !hidRumblePending);

    /* 16. [R2 #5] hid_imu_start takeover while old Switch Pro has hidRumblePending:
           old Pro handle is detached to finish neutral 0x10 before close while IMU pad opens immediately. */
    fakeDeviceTokens[0] = dev0Tok;
    fakeDeviceTokens[1] = dev1Tok;
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    fakeDeviceVendors[0] = 0; fakeDeviceProducts[0] = 0;
    fakeDeviceCount = 1;
    for (int i = 0; i < 4; i++) {
        atomic_store(&fakeNeutralRumbleSeqByIdx[i], 0);
        atomic_store(&fakeCloseSeqByIdx[i], 0);
        atomic_store(&fakeCloseCountByIdx[i], 0);
    }
    atomic_store(&fakeEventSeq, 0);
    assert(hid_rumble_start((GCController *)pro1));
    assert(hidRumble && hidDevice == (IOHIDDeviceRef)dev0Tok);

    dispatch_semaphore_t pauseImu = dispatch_semaphore_create(0);
    dispatch_async(rumbleQueue, ^{ dispatch_semaphore_wait(pauseImu, DISPATCH_TIME_FOREVER); });
    hid_rumble_stop();
    assert(!hidRumble && hidRumblePending && hidDevice == (IOHIDDeviceRef)dev0Tok);

    /* Present DS4 HID IMU device at index 0 (dev1Tok), keep dev0Tok at index 1 for tracking. */
    FakePad *ds4 = [FakePad new];
    ds4.vendorName = @"DUALSHOCK 4 Wireless Controller";
    ds4.productCategory = @"DualShock 4";
    fakeDeviceTokens[0] = dev1Tok;
    fakeDeviceTokens[1] = dev0Tok;
    fakeDeviceNames[0] = CFSTR("DUALSHOCK 4");
    fakeDeviceVendors[0] = hid_imu_profiles[0].vendor;
    fakeDeviceProducts[0] = hid_imu_profiles[0].product;
    assert(hid_imu_start((GCController *)ds4));
    assert(hidMotion && motionPad == (GCController *)ds4 && imuProfile == &hid_imu_profiles[0]);
    assert(hidDevice == (IOHIDDeviceRef)dev1Tok && !hidRumblePending);
    assert(atomic_load(&fakeCloseSeqByIdx[1]) == 0);   /* old Pro NOT closed before neutral 0x10! */

    dispatch_semaphore_signal(pauseImu);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(atomic_load(&fakeNeutralRumbleSeqByIdx[1]) > 0);
    assert(atomic_load(&fakeCloseSeqByIdx[1]) > atomic_load(&fakeNeutralRumbleSeqByIdx[1]));
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 0 && hidDevice == (IOHIDDeviceRef)dev1Tok);
    runtime_feedback_detach((GCController *)ds4);
    assert(!hidDevice && imuProfile == NULL);

    /* 17. [R2 #6] Cross-generation & cross-device delayed hid_close_unused callback guard:
           an older queued close callback MUST NOT close a newer pad (even with the same device pointer
           or while the newer pad is idle with hidRumblePending == YES). */
    fakeDeviceTokens[0] = dev0Tok;
    fakeDeviceTokens[1] = dev1Tok;
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    fakeDeviceVendors[0] = 0; fakeDeviceProducts[0] = 0;
    fakeDeviceCount = 1;
    for (int i = 0; i < 4; i++) {
        atomic_store(&fakeNeutralRumbleSeqByIdx[i], 0);
        atomic_store(&fakeCloseSeqByIdx[i], 0);
        atomic_store(&fakeCloseCountByIdx[i], 0);
    }
    atomic_store(&fakeEventSeq, 0);
    assert(hid_rumble_start((GCController *)pro1));
    assert(hidDevice == (IOHIDDeviceRef)dev0Tok);

    /* Queue generation 1 close behind sem1. */
    dispatch_semaphore_t sem1 = dispatch_semaphore_create(0);
    dispatch_semaphore_t sem1Passed = dispatch_semaphore_create(0);
    dispatch_semaphore_t sem2 = dispatch_semaphore_create(0);
    dispatch_async(rumbleQueue, ^{ dispatch_semaphore_wait(sem1, DISPATCH_TIME_FOREVER); });
    hid_rumble_stop();   /* queues neutral #1 + hid_close_unused(dev0, gen1) */
    assert(hidRumblePending && hidDevice == (IOHIDDeviceRef)dev0Tok);

    /* Before sem1 runs, reopen the SAME dev0Tok pointer for pro1 (detaching gen1 handle and bumping gen),
       then stop again behind sem2 so hidDevice == dev0Tok is idle with hidRumblePending == YES (gen3). */
    assert(hid_rumble_start((GCController *)pro1));
    assert(hidDevice == (IOHIDDeviceRef)dev0Tok && !hidRumblePending);
    dispatch_async(rumbleQueue, ^{
        dispatch_semaphore_signal(sem1Passed);
        dispatch_semaphore_wait(sem2, DISPATCH_TIME_FOREVER);
    });
    hid_rumble_stop();   /* queues neutral #2 + hid_close_unused(dev0, gen3) AFTER sem2 */
    assert(hidRumblePending && hidDevice == (IOHIDDeviceRef)dev0Tok);

    /* Release sem1 ONLY: neutral #1, detached close of gen1 handle (close count -> 1), AND stale
       hid_close_unused(dev0, gen1) all execute while gen3 is STILL pending behind sem2.
       Stale (dev0, gen1) MUST see gen mismatch and return WITHOUT closing the active dev0 (gen3)! */
    dispatch_semaphore_signal(sem1);
    dispatch_semaphore_wait(sem1Passed, DISPATCH_TIME_FOREVER);
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 1);   /* only the detached gen1 handle closed */
    assert(hidDevice == (IOHIDDeviceRef)dev0Tok && hidRumblePending);

    /* Now release sem2: neutral #2 flushes and (dev0, gen3) closes the gen3 handle cleanly. */
    atomic_store(&fakeNeutralRumbleSeqByIdx[0], 0);
    atomic_store(&fakeCloseSeqByIdx[0], 0);
    dispatch_semaphore_signal(sem2);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 2);
    assert(atomic_load(&fakeNeutralRumbleSeqByIdx[0]) > 0);
    assert(atomic_load(&fakeCloseSeqByIdx[0]) > atomic_load(&fakeNeutralRumbleSeqByIdx[0]));
    assert(!hidDevice && !hidRumblePending);

    /* Also verify mismatched device pointer (dev0 callback arriving while dev1 is idle with hidRumblePending). */
    for (int i = 0; i < 4; i++) {
        atomic_store(&fakeNeutralRumbleSeqByIdx[i], 0);
        atomic_store(&fakeCloseSeqByIdx[i], 0);
        atomic_store(&fakeCloseCountByIdx[i], 0);
    }
    atomic_store(&fakeEventSeq, 0);
    assert(hid_rumble_start((GCController *)pro1));
    dispatch_semaphore_t semA = dispatch_semaphore_create(0);
    dispatch_semaphore_t semAPassed = dispatch_semaphore_create(0);
    dispatch_semaphore_t semB = dispatch_semaphore_create(0);
    dispatch_async(rumbleQueue, ^{ dispatch_semaphore_wait(semA, DISPATCH_TIME_FOREVER); });
    hid_rumble_stop();   /* queues (dev0, genA) */

    fakeDeviceTokens[0] = dev1Tok;
    fakeDeviceTokens[1] = dev0Tok;
    fakeDeviceNames[0] = CFSTR("Pro Controller");
    assert(hid_rumble_start((GCController *)pro2));
    assert(hidDevice == (IOHIDDeviceRef)dev1Tok);
    dispatch_async(rumbleQueue, ^{
        dispatch_semaphore_signal(semAPassed);
        dispatch_semaphore_wait(semB, DISPATCH_TIME_FOREVER);
    });
    hid_rumble_stop();   /* queues (dev1, genB) behind semB */

    dispatch_semaphore_signal(semA);
    dispatch_semaphore_wait(semAPassed, DISPATCH_TIME_FOREVER);
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(atomic_load(&fakeCloseCountByIdx[1]) == 1);   /* dev0 detached handle closed */
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 0);   /* dev1 MUST NOT be closed by dev0's callback! */
    assert(hidDevice == (IOHIDDeviceRef)dev1Tok && hidRumblePending);

    dispatch_semaphore_signal(semB);
    dispatch_sync(rumbleQueue, ^{});
    dispatch_sync(hid_out_queue(), ^{});
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    assert(atomic_load(&fakeCloseCountByIdx[0]) == 1 && !hidDevice && !hidRumblePending);

    puts("PASS: objc feedback ownership, multi-2009 disambiguation, Joy-Con takeover, IMU sync close, detached neutral flush, and cross-gen close guard");
    return 0;
} }
'''

OBJC_GAMEPAD_LINK_PROBE = r'''
/* Verify gamepad_feedback.o (weak stub) + gamepad.o (strong runtime_gamepad_switch_buttons) link cleanly
   and run real gamepad_core.h + gamepad.m face_by_position, 250ms stale button expiry, and focus reset end-to-end. */
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#import <objc/runtime.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static _Atomic uint64_t fakeNowNs = 1000000000ULL;
uint64_t runtime_now_ns(void) { return atomic_load(&fakeNowNs); }

static NSArray<GCController *> *fakeControllers;
@interface GCController (TestStub)
+ (NSArray<GCController *> *)test_controllers;
@end
@implementation GCController (TestStub)
+ (NSArray<GCController *> *)test_controllers { return fakeControllers ?: @[]; }
@end

#include "gamepad.m"

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); abort(); }
void runtime_feedback_attach(GCController *c) { (void)c; }
void runtime_feedback_detach(GCController *c) { (void)c; }
void runtime_feedback_quiet(void) {}
void runtime_feedback_motion_source_changed(void) {}
void runtime_motion_feed(const double a[3], const double g[3], uint64_t t) { (void)a; (void)g; (void)t; }
void runtime_motion_feed_mouse(const double a[3], const double g[3], uint64_t t) { (void)a; (void)g; (void)t; }
void runtime_motion_mouse(int on) { (void)on; }
void runtime_motion_live(int on) { (void)on; }
void runtime_motion_deadzone_default(double v) { (void)v; }
int runtime_motion_axes(const char *axes) { (void)axes; return 0; }
int runtime_gyro_enabled(void) { return 0; }
uint64_t runtime_keyboard_buttons(void) { return 0; }
void runtime_input_mouse(int button, int down) { (void)button; (void)down; }
void runtime_input_pad_type(int type) { (void)type; }
void runtime_prompt_controller(const uint16_t map[CONTROLLER_BUTTONS]) { (void)map; }
void runtime_prompt_mouse_mode(int on) { (void)on; }
void runtime_prompt_note_input(PromptDevice device) { (void)device; }
void runtime_autoload_user_input(void) {}
void runtime_survey_cancel_user(void) {}
void runtime_settings_toggle(void) {}
int (*runtime_vr_pad)(int plain, uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) = NULL;
void (*runtime_vr_chord_tap)(void) = NULL;
uint64_t runtime_input_trace_row(void) { return 0; }

static _Atomic int singleLayoutStop = 0;
static void *single_layout_reader_thread(void *arg) {
    (void)arg;
    uint16_t map[CONTROLLER_BUTTONS];
    uint8_t modes[CONTROLLER_BUTTONS];
    uint16_t defMap[CONTROLLER_BUTTONS];
    uint8_t defModes[CONTROLLER_BUTTONS];
    controller_map_default(defMap, defModes);
    RuntimeGamepadState st = {0};
    while (!atomic_load(&singleLayoutStop)) {
        runtime_controller_map_get(map, modes);
        int isDefault = (map[0] == defMap[0] && map[1] == defMap[1]);
        int isSwapped = (map[0] == defMap[1] && map[1] == defMap[0]);
        assert(isDefault || isSwapped);
        runtime_gamepad_read(&st);
    }
    return NULL;
}

/* Drive real gamepad.m with a real synthetic GCController snapshot + runtime_gamepad_switch_buttons. */
int main(void) { @autoreleasepool {
    unsetenv("TOTK_CONTROLS");
    unsetenv("TOTK_FACE_BUTTONS");
    controller_map_default(controllerMap, controllerModes);

    GCController *pad = [GCController controllerWithExtendedGamepad];
    assert(pad && pad.extendedGamepad);
    fakeControllers = @[pad];
    method_exchangeImplementations(
        class_getClassMethod(GCController.class, @selector(controllers)),
        class_getClassMethod(GCController.class, @selector(test_controllers)));

    /* Verify face_by_position on gamepad.m switches mapping when controllerType changes. */
    atomic_store(&controllerType, GAMEPAD_TYPE_SWITCH);
    assert(face_by_position(pad) == 0);
    atomic_store(&controllerType, GAMEPAD_TYPE_XBOX);
    assert(face_by_position(pad) == 1);

    /* 1. Idle 500 ms then first press: no false fallback. */
    atomic_store(&controllerType, GAMEPAD_TYPE_SWITCH);
    for (int i = 0; i < 35; i++) {
        fakeNowNs += 16000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, 0);
    }
    fakeNowNs += 16000000ULL;
    runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
    assert(!rawButtons.active && rawButtons.zeroSince == fakeNowNs);

    /* 2. [R1 #5] Focus loss & unfocused HID reports must reset zeroSince and never accrue 400 ms timer. */
    runtime_gamepad_focus(0);
    assert(rawButtons.zeroSince == 0);
    for (int i = 0; i < 20; i++) {
        fakeNowNs += 16000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, 0);
        assert(rawButtons.zeroSince == 0 && !rawButtons.active);
    }
    for (int i = 0; i < 20; i++) {
        fakeNowNs += 16000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
        assert(rawButtons.zeroSince == 0 && !rawButtons.active);
    }
    RuntimeGamepadState read = {0};
    runtime_gamepad_read(&read);
    assert(read.buttons == 0);
    /* Return to foreground: first press starts fresh 400 ms timer, no instant trigger! */
    fakeNowNs += 16000000ULL;
    runtime_gamepad_focus(1);
    fakeNowNs += 16000000ULL;
    runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_B);
    assert(!rawButtons.active && rawButtons.zeroSince == fakeNowNs);
    /* Release cleanly before next test */
    fakeNowNs += 16000000ULL;
    runtime_gamepad_switch_buttons((__bridge void *)pad, 0);
    assert(!rawButtons.active && rawButtons.zeroSince == 0);

    /* 3. Sustained 400 ms press engages fallback in real refresh_gamepads -> runtime_gamepad_read. */
    hidPad.present = 1;
    hidPad.buttons = 1ULL << 6;   /* native L button from another source */
    hidPad.lx = 20000;
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
        if (i < 4) assert(!rawButtons.active);
    }
    assert(rawButtons.active);
    uint64_t mappedA = controller_map_apply(controllerMap, 1ULL << 1);   /* Switch label A -> EAST (1) -> Switch A */
    uint64_t mappedL = controller_map_apply(controllerMap, 1ULL << 6);
    runtime_gamepad_read(&read);
    assert(read.buttons == (mappedA | mappedL) && read.lx == 20000);
    RuntimeGamepadState textRead = {0};
    runtime_gamepad_text_read(&textRead);
    assert(textRead.buttons == ((1ULL << 1) | (1ULL << 6)) && textRead.lx == 20000);

    /* 4. [R1 #1] Stale >250 ms without new HID reports clears stuck HID button while preserving native button & stick! */
    fakeNowNs += 250000000ULL;   /* exactly 250 ms: still fresh */
    runtime_gamepad_read(&read);
    assert(read.buttons == (mappedA | mappedL) && read.lx == 20000);

    fakeNowNs += 1000000ULL;     /* 251 ms: stale! HID A must drop, native L & stick stay */
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedL && read.lx == 20000);
    runtime_gamepad_text_read(&textRead);
    assert(textRead.buttons == (1ULL << 6) && textRead.lx == 20000);

    /* Also verify pressedEdges does not leak an expired HID press if read only happens after >250 ms. */
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_X);
    }
    assert(rawButtons.active);
    /* Do NOT call runtime_gamepad_read while fresh; jump straight to 300 ms stale. */
    fakeNowNs += 300000000ULL;
    runtime_gamepad_read(&read);
    assert(read.buttons == 0);

    /* Also verify textCapture == 2 (waiting for release) unblocks once HID buttons expire >250 ms. */
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    runtime_gamepad_text_capture(1);
    runtime_gamepad_text_capture(0);
    assert(atomic_load(&textCapture) == 2);
    fakeNowNs += 260000000ULL;
    runtime_gamepad_read(&read);
    assert(atomic_load(&textCapture) == 0 && read.buttons == 0);

    /* 5. [R2 #3] Single-slot expiry restores gamepadState.buttons / textPad.buttons / physicalPrev to native baseline
          so a subsequent native short press + release of the SAME button does NOT lose its rising edge. */
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedA);
    runtime_gamepad_text_read(&textRead);
    assert(textRead.buttons == (1ULL << 1));

    /* Expire via runtime_gamepad_read (>250 ms), then quick native press + release of EAST (bit 1) before next read. */
    fakeNowNs += 260000000ULL;
    runtime_gamepad_read(&read);
    assert(read.buttons == 0);
    pthread_mutex_lock(&gamepadLock);
    assert(gamepadState.buttons == 0 && textPad.buttons == 0 && (physicalPrev & (1ULL << 1)) == 0 && gamepadRawButtonsAt == 0);
    pthread_mutex_unlock(&gamepadLock);

    hidPad.present = 1; hidPad.buttons = 1ULL << 1;
    refresh_gamepads();
    hidPad.buttons = 0;
    refresh_gamepads();
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedA);
    runtime_gamepad_text_read(&textRead);
    assert(textRead.buttons == (1ULL << 1));
    hidPad.present = 0; hidPad.buttons = 0;

    /* 5b. [R2 #3] Direct refresh_gamepads after >250 ms expiry (without prior runtime_gamepad_read) also restores
           physicalPrev so a TAP-mode binding on the same button fires its rising edge on native short press. */
    uint16_t tapMap[CONTROLLER_BUTTONS]; uint8_t tapModes[CONTROLLER_BUTTONS];
    controller_map_default(tapMap, tapModes);
    tapModes[3] = CONTROLLER_TAP;   /* physical NORTH (3) -> Switch X as 400ms TAP */
    runtime_controller_map_set(tapMap, tapModes);
    uint64_t mappedX = controller_map_apply(tapMap, 1ULL << 3);

    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_X);
    }
    assert(rawButtons.active);
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedX);   /* initial tap pulse latched */
    /* Let the initial 400 ms tap pulse expire while HID X stays fresh and held (physicalPrev keeps bit 3). */
    for (int i = 0; i < 3; i++) {
        fakeNowNs += 160000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_X);
    }
    runtime_gamepad_read(&read);
    assert(read.buttons == 0);   /* tap pulse ended while held */
    /* Now HID stream stops >250 ms; do NOT call runtime_gamepad_read first! Native short press of X MUST retrigger TAP. */
    fakeNowNs += 260000000ULL;
    hidPad.present = 1; hidPad.buttons = 1ULL << 3;
    refresh_gamepads();
    hidPad.buttons = 0;
    refresh_gamepads();
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedX);
    hidPad.present = 0; hidPad.buttons = 0;
    runtime_controller_map_reset();

    /* 6. [R2 #4] Expired HID edges MUST NOT leak when refresh_gamepads runs >250 ms later before runtime_gamepad_read. */
    hidPad.present = 1; hidPad.buttons = 1ULL << 6; hidPad.lx = 0;
    refresh_gamepads();
    runtime_gamepad_read(&read);
    runtime_gamepad_text_read(&textRead);
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    /* Do NOT read while fresh; jump >250 ms and trigger refresh_gamepads via stick movement. */
    fakeNowNs += 260000000ULL;
    hidPad.lx = 12345;
    refresh_gamepads();
    runtime_gamepad_read(&read);
    assert(read.buttons == mappedL && read.lx == 12345);
    runtime_gamepad_text_read(&textRead);
    assert(textRead.buttons == (1ULL << 6) && textRead.lx == 12345);
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;

    /* 7. [R2 #2] Concurrent layout publish (controller_map_set / reset / load) vs reader thread under gamepadLock. */
    uint16_t defMap[CONTROLLER_BUTTONS], swapMap[CONTROLLER_BUTTONS];
    uint8_t defModes[CONTROLLER_BUTTONS], swapModes[CONTROLLER_BUTTONS];
    controller_map_default(defMap, defModes);
    memcpy(swapMap, defMap, sizeof swapMap);
    memcpy(swapModes, defModes, sizeof swapModes);
    swapMap[0] = defMap[1]; swapMap[1] = defMap[0];
    atomic_store(&singleLayoutStop, 0);
    pthread_t reader;
    assert(pthread_create(&reader, NULL, single_layout_reader_thread, NULL) == 0);
    for (int i = 0; i < 400; i++) {
        if (i & 1) runtime_controller_map_set(swapMap, swapModes);
        else runtime_controller_map_reset();
    }
    load_controller_map();
    atomic_store(&singleLayoutStop, 1);
    assert(pthread_join(reader, NULL) == 0);

    /* 8. Flip controller type to Xbox (face_by_position == 1): same raw A now maps to SOUTH (Switch B). */
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad, SWITCH_BTN_A);
    }
    uint64_t out = 0;
    atomic_store(&controllerType, GAMEPAD_TYPE_XBOX);
    assert(switch_buttons_get(&rawButtons, 0, face_by_position(pad), fakeNowNs, &out));
    assert(out == (1ULL << 0));

    /* Native button arrives -> cleanly exits fallback. */
    assert(!switch_buttons_get(&rawButtons, 1ULL << 0, face_by_position(pad), fakeNowNs + 10000000ULL, &out));
    assert(!rawButtons.active);

    /* Detach forgets raw buttons state. */
    gamepad_forget_raw(pad);
    assert(!rawButtonsController && !rawButtons.valid && !rawButtons.active);

    puts("PASS: objc gamepad.m + gamepad_core.h fallback, 250ms expiry, baseline restore, edge scrub, concurrent layout publish, focus reset, and face_by_position");
    return 0;
} }
'''

OBJC_DUAL_SLOT_PROBE = r'''
/* Real dual-slot (GAME_ODYSSEY) gamepad.m probe verifying >250ms HID button expiry across
   shared 1P and split 2P samples/mappings without affecting native buttons, sticks, or the other seat. */
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static _Atomic uint64_t fakeNowNs = 1000000000ULL;
static _Atomic uint64_t fakeNowStepNs = 0;
uint64_t runtime_now_ns(void) {
    uint64_t step = atomic_load(&fakeNowStepNs);
    if (step) return atomic_fetch_add(&fakeNowNs, step);
    return atomic_load(&fakeNowNs);
}

#include "gamepad.m"

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); abort(); }
void runtime_feedback_attach(GCController *c) { (void)c; }
void runtime_feedback_detach(GCController *c) { (void)c; }
void runtime_feedback_quiet(void) {}
void runtime_feedback_motion_source_changed(void) {}
void runtime_motion_feed(const double a[3], const double g[3], uint64_t t) { (void)a; (void)g; (void)t; }
void runtime_motion_feed_mouse(const double a[3], const double g[3], uint64_t t) { (void)a; (void)g; (void)t; }
void runtime_motion_mouse(int on) { (void)on; }
void runtime_motion_live(int on) { (void)on; }
void runtime_motion_deadzone_default(double v) { (void)v; }
int runtime_motion_axes(const char *axes) { (void)axes; return 0; }
int runtime_gyro_enabled(void) { return 0; }
uint64_t runtime_keyboard_buttons(void) { return 0; }
void runtime_input_mouse(int button, int down) { (void)button; (void)down; }

static _Atomic int dualLayoutStop = 0;
static void *dual_layout_reader_thread(void *arg) {
    (void)arg;
    uint16_t map[CONTROLLER_BUTTONS];
    uint8_t modes[CONTROLLER_BUTTONS];
    uint16_t defMap[CONTROLLER_BUTTONS];
    uint8_t defModes[CONTROLLER_BUTTONS];
    controller_map_default(defMap, defModes);
    uint64_t mappedA = controller_map_apply(defMap, 1ULL << 1);
    uint64_t mappedB = controller_map_apply(defMap, 1ULL << 0);
    RuntimeGamepadState out = {0};
    while (!atomic_load(&dualLayoutStop)) {
        runtime_controller_map_get(map, modes);
        int isDefault = (map[0] == defMap[0] && map[1] == defMap[1]);
        int isSwapped = (map[0] == defMap[1] && map[1] == defMap[0]);
        assert(isDefault || isSwapped);
        /* Force an expired buttonsAt window so runtime_gamepad_read_player invokes map_buttons_at under gamepadLock. */
        pthread_mutex_lock(&gamepadLock);
        shared.native.connected = 1;
        shared.native.buttons = 1ULL << 1;
        shared.buttonsAt = 1;
        shared.rawButtons = 1ULL << 3;
        mappings[0].buttonsAt = 1;
        pthread_mutex_unlock(&gamepadLock);
        runtime_gamepad_read_player(0, &out);
        assert(out.buttons == 0 || out.buttons == mappedA || out.buttons == mappedB);
    }
    return NULL;
}

int main(void) { @autoreleasepool {
    unsetenv("TOTK_CONTROLS");
    unsetenv("TOTK_FACE_BUTTONS");
    controller_map_default(controllerMap, controllerModes);
    atomic_store(&controllerType, GAMEPAD_TYPE_SWITCH);

    GCController *pad1 = [GCController controllerWithExtendedGamepad];
    GCController *pad2 = [GCController controllerWithExtendedGamepad];
    assert(pad1 && pad2);
    attach_gamepad(pad1);
    attach_gamepad(pad2);

    uint64_t mappedA = controller_map_apply(controllerMap, 1ULL << 1);   /* Switch A -> EAST(1) */
    uint64_t mappedL = controller_map_apply(controllerMap, 1ULL << 6);

    /* 1. Shared 1P mode (twoPlayers == 0): activate HID A on pad1 alongside a native HID pad button + stick. */
    hidPad.present = 1;
    hidPad.buttons = 1ULL << 6;
    hidPad.lx = 18000;
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad1, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    RuntimeGamepadState out0 = {0}, textOut = {0};
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == (mappedA | mappedL) && out0.lx == 18000);
    runtime_gamepad_text_read(&textOut);
    assert(textOut.buttons == ((1ULL << 1) | (1ULL << 6)));

    /* Advance >250 ms without new HID reports: HID A drops, native L and stick remain! */
    fakeNowNs += 260000000ULL;
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == mappedL && out0.lx == 18000);
    runtime_gamepad_text_read(&textOut);
    assert(textOut.buttons == (1ULL << 6));

    /* 2. Split 2P mode (twoPlayers == 1): seat 0 uses HID A, seat 1 has native touch/pad state via samples[1]. */
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;
    assert(runtime_gamepad_set_players(2) == 2);
    for (int i = 0; i <= 4; i++) {
        fakeNowNs += 100000000ULL;
        runtime_gamepad_switch_buttons((__bridge void *)pad1, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    /* Inject native button on seat 1 to verify seat 0 expiry never disturbs seat 1. */
    pthread_mutex_lock(&gamepadLock);
    samples[1].native.buttons = 1ULL << 7;   /* R */
    map_buttons_at(&mappings[1], &samples[1], fakeNowNs);
    pthread_mutex_unlock(&gamepadLock);
    uint64_t mappedR = controller_map_apply(controllerMap, 1ULL << 7);

    RuntimeGamepadState out1 = {0};
    runtime_gamepad_read_player(0, &out0);
    runtime_gamepad_read_player(1, &out1);
    assert(out0.buttons == mappedA && out1.buttons == mappedR);

    /* Advance >250 ms without new HID reports: seat 0 unsticks to 0 while seat 1 stays intact! */
    fakeNowNs += 260000000ULL;
    runtime_gamepad_read_player(0, &out0);
    runtime_gamepad_read_player(1, &out1);
    assert(out0.buttons == 0 && out1.buttons == mappedR);

    /* 3. [R2 #1] Dual-slot single-timestamp consistency across the exact 250 ms boundary:
          stepping runtime_now_ns() by +1 ms on every call MUST NEVER keep HID bits while zeroing buttonsAt! */
    assert(runtime_gamepad_set_players(1) == 1);
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;
    for (int i = 0; i <= 4; i++) {
        atomic_fetch_add(&fakeNowNs, 100000000ULL);
        runtime_gamepad_switch_buttons((__bridge void *)pad1, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    uint64_t btnTimestamp = rawButtons.at;
    /* Position clock right at the 250 ms boundary with +1 ms auto-step per runtime_now_ns() call. */
    atomic_store(&fakeNowNs, btnTimestamp + SWITCH_BUTTONS_STALE_NS);
    atomic_store(&fakeNowStepNs, 1000000ULL);
    pthread_mutex_lock(&gamepadLock);
    shared.buttonsAt = btnTimestamp;
    shared.rawButtons = 1ULL << 1;
    mappings[0].buttonsAt = btnTimestamp;
    pthread_mutex_unlock(&gamepadLock);
    runtime_gamepad_read_player(0, &out0);
    pthread_mutex_lock(&gamepadLock);
    assert((mappings[0].buttons & mappedA) == 0 || mappings[0].buttonsAt != 0);
    pthread_mutex_unlock(&gamepadLock);

    /* Also test map_buttons_at called directly at exact boundary while clock auto-steps past 250 ms. */
    atomic_store(&fakeNowNs, btnTimestamp + SWITCH_BUTTONS_STALE_NS);
    pthread_mutex_lock(&gamepadLock);
    shared.buttonsAt = btnTimestamp;
    shared.rawButtons = 1ULL << 1;
    mappings[0] = (PadMapping){0};
    map_buttons_at(&mappings[0], &shared, runtime_now_ns());
    assert((mappings[0].buttons & mappedA) != 0 && mappings[0].buttonsAt == btnTimestamp);
    pthread_mutex_unlock(&gamepadLock);

    /* One more nanosecond past 250 ms -> unsticks completely! */
    atomic_store(&fakeNowStepNs, 0);
    atomic_store(&fakeNowNs, btnTimestamp + SWITCH_BUTTONS_STALE_NS + 1);
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == 0 && mappings[0].buttonsAt == 0);

    /* 4. [R2 #4] Dual-slot expired edge MUST NOT leak when refresh_gamepads runs >250 ms later before read
          (both 1P shared and 2P split), and subsequent native short press of the same button keeps its edge. */
    hidPad.present = 1; hidPad.buttons = 1ULL << 6; hidPad.lx = 0;
    refresh_gamepads();
    runtime_gamepad_read_player(0, &out0);
    runtime_gamepad_text_read(&textOut);
    for (int i = 0; i <= 4; i++) {
        atomic_fetch_add(&fakeNowNs, 100000000ULL);
        runtime_gamepad_switch_buttons((__bridge void *)pad1, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    /* Do NOT call read; jump >250 ms and trigger refresh_gamepads with stick move. */
    atomic_fetch_add(&fakeNowNs, 260000000ULL);
    hidPad.lx = 12345;
    refresh_gamepads();
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == mappedL && out0.lx == 12345);
    runtime_gamepad_text_read(&textOut);
    assert(textOut.buttons == (1ULL << 6) && textOut.lx == 12345);

    /* Subsequent native short press + release of same button A right after expiry MUST deliver rising edge. */
    hidPad.buttons = (1ULL << 6) | (1ULL << 1);
    refresh_gamepads();
    hidPad.buttons = 1ULL << 6;
    refresh_gamepads();
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == (mappedL | mappedA));
    hidPad.present = 0; hidPad.buttons = 0; hidPad.lx = 0;

    /* 4b. Same expired-edge no-leak in 2P split mode. */
    assert(runtime_gamepad_set_players(2) == 2);
    for (int i = 0; i <= 4; i++) {
        atomic_fetch_add(&fakeNowNs, 100000000ULL);
        runtime_gamepad_switch_buttons((__bridge void *)pad1, SWITCH_BTN_A);
    }
    assert(rawButtons.active);
    /* Do NOT read; jump >250 ms and refresh. */
    atomic_fetch_add(&fakeNowNs, 260000000ULL);
    refresh_gamepads();
    runtime_gamepad_read_player(0, &out0);
    assert(out0.buttons == 0);
    assert(runtime_gamepad_set_players(1) == 1);

    /* 5. [R2 #2] Concurrent layout publish vs dual-slot expired remapping under gamepadLock. */
    uint16_t defMap[CONTROLLER_BUTTONS], swapMap[CONTROLLER_BUTTONS];
    uint8_t defModes[CONTROLLER_BUTTONS], swapModes[CONTROLLER_BUTTONS];
    controller_map_default(defMap, defModes);
    memcpy(swapMap, defMap, sizeof swapMap);
    memcpy(swapModes, defModes, sizeof swapModes);
    swapMap[0] = defMap[1]; swapMap[1] = defMap[0];
    atomic_store(&dualLayoutStop, 0);
    pthread_t reader;
    assert(pthread_create(&reader, NULL, dual_layout_reader_thread, NULL) == 0);
    for (int i = 0; i < 400; i++) {
        if (i & 1) runtime_controller_map_set(swapMap, swapModes);
        else runtime_controller_map_reset();
    }
    load_controller_map();
    atomic_store(&dualLayoutStop, 1);
    assert(pthread_join(reader, NULL) == 0);

    puts("PASS: objc dual-slot (Odyssey) 1P/2P 250ms expiry, single-timestamp boundary, edge scrub, and concurrent layout publish");
    return 0;
} }
'''


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and Xcode')
class SwitchProHidButtonsTests(unittest.TestCase):
    def test_c_state_machine_and_ownership(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'test-switch-pro-hid-buttons'
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 f'-I{ROOT / "shared/runtime"}',
                 str(ROOT / 'tests/test_switch_pro_hid_buttons.c'), '-o', str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS:', run.stdout)

    def test_objc_feedback_ownership_and_report_delivery(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'feedback_probe.m'
            exe = Path(tmp) / 'feedback_probe'
            src.write_text(OBJC_PROBE, encoding='utf-8')
            build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1',
                 f'-I{TOTK / "runtime"}', f'-I{ROOT / "shared/runtime"}',
                 str(src), '-framework', 'Foundation', '-framework', 'AppKit',
                 '-framework', 'CoreHaptics', '-framework', 'CoreAudio',
                 '-framework', 'GameController', '-framework', 'IOKit', '-o', str(exe)],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS:', run.stdout)

    def test_objc_gamepad_fallback_and_weak_override_link(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'gamepad_probe.m'
            fb_obj = Path(tmp) / 'gamepad_feedback.o'
            gp_obj = Path(tmp) / 'gamepad.o'
            exe = Path(tmp) / 'gamepad_probe'
            src.write_text(OBJC_GAMEPAD_LINK_PROBE, encoding='utf-8')
            # Compile real gamepad_feedback.m (weak stub) and gamepad.m (strong symbol from gamepad_core.h)
            # into separate object files and check symbol table confirms weak/strong pairing.
            fb_build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-c', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1',
                 f'-I{TOTK / "runtime"}', str(TOTK / 'runtime/gamepad_feedback.m'), '-o', str(fb_obj)],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(fb_build.returncode, 0, fb_build.stdout + fb_build.stderr)
            gp_obj_build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-c', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1',
                 f'-I{TOTK / "runtime"}', str(TOTK / 'runtime/gamepad.m'), '-o', str(gp_obj)],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(gp_obj_build.returncode, 0, gp_obj_build.stdout + gp_obj_build.stderr)
            link_check = subprocess.run(
                ['xcrun', 'clang', '-Wl,-undefined,dynamic_lookup', str(fb_obj), str(gp_obj),
                 '-framework', 'Foundation', '-framework', 'AppKit', '-framework', 'CoreHaptics',
                 '-framework', 'CoreAudio', '-framework', 'GameController', '-framework', 'IOKit',
                 '-bundle', '-o', str(Path(tmp) / 'linked.bundle')],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(link_check.returncode, 0, link_check.stdout + link_check.stderr)
            gp_build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1',
                 f'-I{TOTK / "runtime"}', str(src), '-framework', 'Foundation',
                 '-framework', 'GameController', '-framework', 'IOKit', '-o', str(exe)],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(gp_build.returncode, 0, gp_build.stdout + gp_build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS:', run.stdout)

    def test_objc_dual_slot_expiry(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'dual_slot_probe.m'
            exe = Path(tmp) / 'dual_slot_probe'
            src.write_text(OBJC_DUAL_SLOT_PROBE, encoding='utf-8')
            build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_ODYSSEY=1',
                 f'-I{ODYSSEY / "runtime"}', f'-I{ROOT / "shared/runtime"}',
                 str(src), '-framework', 'Foundation', '-framework', 'GameController',
                 '-framework', 'IOKit', '-o', str(exe)],
                capture_output=True, text=True, timeout=120,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS:', run.stdout)

    def test_cross_game_and_ios_syntax(self):
        mac_targets = [
            ('totk', ['-DGAME_TOTK_RT=1']),
            ('totk', ['-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1']),
            ('totk', ['-DGAME_TOTK_RT=1', '-DGAME_BOTW=1']),
            ('totk', ['-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1']),
            ('oot', ['-DGAME_OOT=1']),
            ('aocx', ['-DGAME_AOCX=1']),
            ('eow', ['-DGAME_EOW=1']),
            ('hwdex', ['-DGAME_HWDEX=1', '-DGAME_AOCX=1']),
            ('mk8dx', ['-DGAME_MK8DX=1']),
            ('odyssey', ['-DGAME_ODYSSEY=1']),
            ('p5r', ['-DGAME_P5R=1']),
            ('w3', ['-DGAME_W3=1']),
            ('acnh', ['-DGAME_ACNH=1']),
            ('fefw', ['-DGAME_FEFW=1']),
        ]
        for game, defs in mac_targets:
            for src in ('gamepad_feedback.m', 'gamepad.m'):
                extra = ['-Wno-unused-function'] if (src == 'gamepad.m' and game in ('acnh', 'eow')) else []
                cmd = (['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-fsyntax-only',
                        '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                        f'-I{ROOT / "games" / game / "runtime"}']
                       + defs + extra + [str(ROOT / 'games' / game / 'runtime' / src)])
                res = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
                self.assertEqual(res.returncode, 0, f'{game} {defs} {src}:\n{res.stdout}{res.stderr}')

        for sdk, target in [('iphoneos', 'arm64-apple-ios17.0'), ('iphonesimulator', 'arm64-apple-ios17.0-simulator')]:
            if subprocess.run(['xcrun', '--sdk', sdk, '--show-sdk-path'], capture_output=True).returncode != 0:
                continue
            for game, defs in [('totk', ['-DGAME_TOTK_RT=1']), ('oot', ['-DGAME_OOT=1']), ('odyssey', ['-DGAME_ODYSSEY=1'])]:
                for src in ('gamepad_feedback.m', 'gamepad.m'):
                    cmd = (['xcrun', '--sdk', sdk, 'clang', '-std=gnu11', '-fobjc-arc',
                            '-target', target, '-fsyntax-only',
                            '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                            f'-I{ROOT / "games" / game / "runtime"}']
                           + defs + [str(ROOT / 'games' / game / 'runtime' / src)])
                    res = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
                    self.assertEqual(res.returncode, 0, f'{sdk} {game} {src}:\n{res.stdout}{res.stderr}')


if __name__ == '__main__':
    unittest.main()
