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
static int fakeDeviceCount = 1;
static int fakeHidAvailable = 1;
static int fakeGyroEnabled = 0;
static int fakeRumbleEnabled = 0;
static int fakeOpenCalls = 0, fakeCloseCalls = 0;
static IOHIDDeviceRef fakeOpenedDevice = NULL;
static _Atomic int fakeEventSeq = 0;
static _Atomic int fakeNeutralRumbleSeq = 0;
static _Atomic int fakeCloseSeq = 0;

static IOHIDManagerRef fake_mgr_create(CFAllocatorRef a, IOOptionBits o) {
    (void)a; (void)o;
    return (IOHIDManagerRef)CFRetain(CFSTR("fake-hid-mgr"));
}
static void fake_mgr_match(IOHIDManagerRef m, CFDictionaryRef d) { (void)m; (void)d; }
static CFSetRef fake_mgr_copy(IOHIDManagerRef m) {
    (void)m;
    if (!fakeHidAvailable || fakeDeviceCount <= 0) return NULL;
    const void *vals[4];
    for (int i = 0; i < fakeDeviceCount; i++) vals[i] = fakeDeviceTokens[i];
    return CFSetCreate(kCFAllocatorDefault, vals, fakeDeviceCount, &kCFTypeSetCallBacks);
}
static CFTypeRef fake_dev_get_prop(IOHIDDeviceRef d, CFStringRef key) {
    if (CFStringCompare(key, CFSTR(kIOHIDProductKey), 0) == kCFCompareEqualTo) {
        for (int i = 0; i < fakeDeviceCount; i++) {
            if (d == (IOHIDDeviceRef)fakeDeviceTokens[i]) return fakeDeviceNames[i];
        }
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
    (void)d; (void)o;
    fakeCloseCalls++;
    atomic_store(&fakeCloseSeq, atomic_fetch_add(&fakeEventSeq, 1) + 1);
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
    (void)d; (void)t; (void)r; (void)l;
    if (id == 0x10) {
        atomic_store(&fakeNeutralRumbleSeq, atomic_fetch_add(&fakeEventSeq, 1) + 1);
    }
    return kIOReturnSuccess;
}

#define IOHIDManagerCreate fake_mgr_create
#define IOHIDManagerSetDeviceMatching fake_mgr_match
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

    puts("PASS: objc feedback ownership, multi-2009 disambiguation, Joy-Con takeover, IMU sync close, and neutral rumble flush");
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
#include <stdio.h>
#include <stdlib.h>

static uint64_t fakeNowNs = 1000000000ULL;
uint64_t runtime_now_ns(void) { return fakeNowNs; }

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

    /* 5. Flip controller type to Xbox (face_by_position == 1): same raw A now maps to SOUTH (Switch B). */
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

    puts("PASS: objc gamepad.m + gamepad_core.h fallback, 250ms expiry, focus reset, and face_by_position");
    return 0;
} }
'''

OBJC_DUAL_SLOT_PROBE = r'''
/* Real dual-slot (GAME_ODYSSEY) gamepad.m probe verifying >250ms HID button expiry across
   shared 1P and split 2P samples/mappings without affecting native buttons, sticks, or the other seat. */
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t fakeNowNs = 1000000000ULL;
uint64_t runtime_now_ns(void) { return fakeNowNs; }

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
    map_buttons(&mappings[1], &samples[1]);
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

    puts("PASS: objc dual-slot (Odyssey) 1P and 2P 250ms HID button expiry");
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
