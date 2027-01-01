#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
/* Native macOS controllers feed the same FullKey state as the keyboard. */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Native macOS controllers feed the same FullKey state as the keyboard, for one player or two (Mario and Cappy): this
   game's own seats, layout per seat and stick reach. The plumbing every game shares is runtime/gamepad_core.h
   (shared/README.md); this game's hooks are in runtime/gamepad_game.h. */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* Native macOS controllers feed the same FullKey state as the keyboard. */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
/* Native macOS controllers feed the same FullKey state as the keyboard. */
#else
#if defined(GAME_KIRBY)
/* Native macOS controllers feed the same FullKey state as the keyboard. */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Native macOS controllers feed the same FullKey state as the keyboard, for one player or two (Mario and Cappy): this
   game's own seats, layout per seat and stick reach. The plumbing every game shares is runtime/gamepad_core.h
   (shared/README.md); this game's hooks are in runtime/gamepad_game.h. */
#else
/* Native macOS controllers feed the same FullKey state as the keyboard: one player, every controller, generic HID pad,
   DSU pad, the mouse's buttons and the iPhone's touch controls together (shared/README.md). The plumbing is in
   runtime/gamepad_core.h; what one game adds is in its runtime/gamepad_game.h (Tears of the Kingdom's live button prompts,
   ability wheel and zeldaVR; Ocarina of Time's input trace; which games have mouse mode). Linked by games/totk (also Breath
   of the Wild, Donkey Kong Bananza and Pokopia), games/oot, games/acnh and games/eow; games/odyssey keeps its own, with two
   seats for Mario and Cappy. */
#endif
#endif
#endif
#endif
#endif
#endif
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#endif
#elif defined(GAME_LM3)
#include <TargetConditionals.h>
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
#elif defined(GAME_TOMODACHI)
#include <dispatch/dispatch.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <TargetConditionals.h>
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#elif defined(GAME_XC3)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#endif
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#endif
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOKit/hid/IOHIDManager.h>
#include <IOKit/hid/IOHIDUsageTables.h>
#endif
#else
#if defined(GAME_KIRBY)
#else
#include <TargetConditionals.h>
#endif
#endif
#endif
#endif
#endif
#include <math.h>
#include <pthread.h>
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
#include <stdatomic.h>
#endif
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_WONDER)
#include <stdatomic.h>
#elif defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <stdatomic.h>
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#elif defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#include <stdatomic.h>
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
#include <stdatomic.h>
#else
#if defined(GAME_KIRBY)
#else
#include <stdatomic.h>
#endif
#endif
#endif
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <unistd.h>
#elif defined(GAME_LM3)
#include <strings.h>
#include <unistd.h>
#elif defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <strings.h>
#include <unistd.h>
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#elif defined(GAME_XC3)
#include <strings.h>
#include <unistd.h>
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include <unistd.h>
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_ALC)
#include <strings.h>
#include <unistd.h>
#else
#if defined(GAME_KIRBY)
#else
#include <strings.h>
#include <unistd.h>
#endif
#endif
#endif
#endif
#endif
#include "runtime.h"
#if TARGET_OS_OSX
#define MNG_PHONE_GAMEPAD
#include "phone_input.h"
#else
#define phone_merge(seat, next, physical) ((void)0)
#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include "gamepad_layout.h"   // face buttons by position (PlayStation, Xbox) or label (Nintendo)
#include "controller_map.h"   // the player's button layout (controls.txt)
#include "switch_left_fallback.h"
#include "mouse_look.h"       // mouse mode: movement as the right stick and the gyro
#elif defined(GAME_LM3)
#include "gamepad_layout.h"   // face buttons by position (PlayStation, Xbox) or label (Nintendo)
#include "controller_map.h"   // the player's button layout (controls.txt)
#include "dsu_client.h"       // DSU (cemuhook) motion and input over UDP, off by default (shared/runtime, as games/totk)
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
#include "gamepad_layout.h"   // face buttons by position (PlayStation, Xbox) or label (Nintendo)
#include "controller_map.h"   // the player's button layout (controls.txt)
#elif defined(GAME_TOMODACHI)
#else
#include "gamepad_layout.h"   // face buttons by position (PlayStation, Xbox) or label (Nintendo)
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include "controller_map.h"   // the player's button layout (controls.txt), with this game's stick reach lines
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#include "controller_map.h"   // the player's button layout (controls.txt)
#elif defined(GAME_XC3)
#include "controller_map.h"   // the player's button layout (controls.txt)
#include "switch_left_fallback.h"
#include "mouse_look.h"       // mouse mode: movement as the right stick and the gyro
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include "controller_map.h"   // the player's button layout (controls.txt)
#include "mouse_look.h"       // mouse mode: movement as the right stick and the gyro
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#include "controller_map.h"   // the player's button layout (controls.txt)
#elif defined(GAME_ALC)
#include "controller_map.h"   // the player's button layout (controls.txt)
#include "switch_left_fallback.h"
#include "mouse_look.h"       // mouse mode: movement as the right stick and the gyro
#else
#if defined(GAME_KIRBY)
#include "controller_map.h"   // the player's button layout (controls.txt)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include "controller_map.h"   // the player's button layout (controls.txt), with this game's stick reach lines
#else
#include "controller_map.h"   // the player's button layout (controls.txt)
#endif
#endif
#endif
#endif
#endif
#endif

#if defined(GAME_TOMODACHI)
extern void runtime_title_gamepad_event(RuntimeGamepadState) __attribute__((weak_import));
extern uint64_t runtime_title_physical_buttons(uint64_t,const char *,const char *) __attribute__((weak_import));
#endif
static pthread_mutex_t gamepadLock = PTHREAD_MUTEX_INITIALIZER;
#if defined(GAME_MVDK)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static __weak GCController *rawLeftController;
static SwitchLeftFallback rawLeft;
/* The HID stick fallback's reach (gamepad_layout.h gamepad_hid_reach), X and Y: a Switch Pro Controller's sticks
   stop at about 0.68-0.83 of the 12-bit range, so without it the fallback gave 64-79 % of a full push (#2417, as
   shared/runtime/gamepad_core.h). Reset with the fallback. */
static GamepadHidReach rawLeftReach[2];
static uint64_t gamepadRawLeftAt;
static int32_t gamepadNativeLx, gamepadNativeLy;
static void refresh_gamepads(void);

/* Called on the main run loop by the already-open Switch HID motion stream. */
void runtime_gamepad_switch_left(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawLeftController != controller) { rawLeft = (SwitchLeftFallback){0}; memset(rawLeftReach, 0, sizeof rawLeftReach); }
    rawLeftController = controller;
    switch_left_feed(&rawLeft, x, y, runtime_now_ns());
    refresh_gamepads();
}

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

/* Settings the keys change (6: controller type, 7: mouse mode), one word each in a file next to controls.txt
   (TOTK_CONTROLS; a run without it, such as a test, neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], temp[4200];
    if (!setting_path(name, path, sizeof path)) return;
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s\n", word) > 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), key 6 on the Mac, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

static void save_controller_type(int type) { setting_write("controller-type.txt", gamepad_type_name(type), "controller type"); }

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

#if TARGET_OS_OSX
/* ---- Generic HID pads macOS will not hand to GameController ----

   GameController only adopts a fixed set of controller families, so a generic USB pad (a Switch-style clone, a DirectInput
   pad from a budget brand) is invisible to it: GCController.controllers stays empty and none of the code below ever runs.
   The HID stack still sees such a pad, and the kernel marks it, per device, with GameControllerSupportedHIDDevice = No.

   This backend opens exactly those devices - present and false, never absent - so a controller GameController already
   handles is not read twice, and feeds the same physical button bits and stick values as the GameController path. From
   there the player's layout file (controller_map.h) applies unchanged, so face buttons, modes and remapping work the same.

   Usages come from the pad's own descriptor, so nothing here is specific to one model: button usages 1-15, the hat switch,
   and the X/Y/Z/Rz axes. A pad whose buttons sit elsewhere simply leaves those bits unused. */
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static IOHIDManagerRef hidManager;
static IOHIDDeviceRef hidDevice;
static BOOL hidRefreshPending;
static unsigned char hidButtons[16];          /* usage 1..15, 1 = pressed */
static int hidHat = 8;                        /* 0 N, 1 NE, 2 E ... 7 NW; 8 centred */
static float hidX, hidY, hidZ, hidRz;         /* -1..1, 0 centred */

/* Axes and the hat are scaled from the element's own logical range (after PR #190): pads report 8-bit sticks (0..255),
   16-bit ones (0..65535 or -32768..32767) or a hat numbered from 1. A range the descriptor leaves empty counts as 0..255. */
static float hid_axis(IOHIDElementRef element, int v) {
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element);
    if (hi <= lo) { lo = 0; hi = 255; }
    float f = (float)(v - lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}
static int hid_hat(IOHIDElementRef element, int v) {   /* 8 positions (or 4, every other one); outside the range: centred */
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element), n = hi - lo + 1;
    if (v < lo || v > hi || (n != 8 && n != 4)) return 8;
    return (int)(v - lo) * (n == 4 ? 2 : 1);
}

/* The same physical bits gamepad_buttons() produces, so the layout file cannot tell the two sources apart. */
static void hid_pad_compute(void) {
    /* The usages are Switch-style: B at the bottom (1), A on the right (2), Y on the left (4), X at the top (5). Those are
       positions, so they go in as GameController's buttonA (bottom), buttonB (right), buttonX (left), buttonY (top) and
       are always taken by position, whatever the maker's name says. */
    uint64_t buttons = gamepad_face_positions(hidButtons[1], hidButtons[2], hidButtons[4], hidButtons[5], 1);
    if (hidButtons[14]) buttons |= 1ULL << 4;    /* l3 */
    if (hidButtons[15]) buttons |= 1ULL << 5;    /* r3 */
    if (hidButtons[7]) buttons |= 1ULL << 6;     /* l1 */
    if (hidButtons[8]) buttons |= 1ULL << 7;     /* r1 */
    if (hidButtons[9]) buttons |= 1ULL << 8;     /* l2 = ZL */
    if (hidButtons[10]) buttons |= 1ULL << 9;    /* r2 = ZR */
    if (hidButtons[12]) buttons |= 1ULL << 10;   /* menu = plus (start) */
    if (hidButtons[11]) buttons |= 1ULL << 11;   /* view = minus (select) */
    switch (hidHat) {
    case 0: buttons |= 1ULL << 13; break;
    case 1: buttons |= (1ULL << 13) | (1ULL << 14); break;
    case 2: buttons |= 1ULL << 14; break;
    case 3: buttons |= (1ULL << 14) | (1ULL << 15); break;
    case 4: buttons |= 1ULL << 15; break;
    case 5: buttons |= (1ULL << 15) | (1ULL << 12); break;
    case 6: buttons |= 1ULL << 12; break;
    case 7: buttons |= (1ULL << 12) | (1ULL << 13); break;
    default: break;
    }
    hidPad.present = 1;
    hidPad.buttons = buttons;
    hidPad.lx = stick_axis(hidX);
    hidPad.ly = stick_axis(-hidY);    /* HID Y grows downwards, the game's grows upwards */
    hidPad.rx = stick_axis(hidZ);
    hidPad.ry = stick_axis(-hidRz);
}

static void hid_value(void *context, IOReturn result, void *sender, IOHIDValueRef value) {
    (void)context; (void)result; (void)sender;
    IOHIDElementRef element = IOHIDValueGetElement(value);
    uint32_t page = IOHIDElementGetUsagePage(element), usage = IOHIDElementGetUsage(element);
    int v = (int)IOHIDValueGetIntegerValue(value);
    if (page == kHIDPage_Button && usage >= 1 && usage <= 15) {
        hidButtons[usage] = (unsigned char)(v != 0);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
        hidHat = hid_hat(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
        hidX = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
        hidY = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Z) {
        hidZ = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rz) {
        hidRz = hid_axis(element, v);
    } else {
        return;
    }
    hid_pad_compute();
    /* One report delivers a value per element: coalesce them into one refresh on the next run loop turn. */
    if (!hidRefreshPending) {
        hidRefreshPending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ hidRefreshPending = NO; refresh_gamepads(); });
    }
}

static void hid_pad_reset(void) {
    memset(hidButtons, 0, sizeof hidButtons);
    hidHat = 8;
    hidX = hidY = hidZ = hidRz = 0;
    hidPad = (HIDPadState){0};
}

static void hid_pad_detach(void) {
    if (!hidDevice) return;
    IOHIDDeviceUnscheduleFromRunLoop(hidDevice, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hidDevice, kIOHIDOptionsTypeNone);
    CFRelease(hidDevice);
    hidDevice = NULL;
    hid_pad_reset();
    fprintf(stderr, "[totk-input] HID gamepad disconnected\n");
    refresh_gamepads();
}

static void hid_pad_attach(IOHIDDeviceRef device) {
    if (hidDevice) return;
    /* Absent means GameController may well own it; only a definite No says the pad is unreachable otherwise. The flag also
       reads No on pads GameController does adopt (a Bluetooth Switch Pro Controller), so Nintendo, Sony and Microsoft
       devices are left to it. */
    CFTypeRef vendorId = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
    int vid = 0;
    if (vendorId && CFGetTypeID(vendorId) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)vendorId, kCFNumberIntType, &vid);
    if (vid == 0x057e || vid == 0x054c || vid == 0x045e) return;
    CFTypeRef supported = IOHIDDeviceGetProperty(device, CFSTR("GameControllerSupportedHIDDevice"));
    if (!supported || CFGetTypeID(supported) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)supported)) return;
    if (IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) != kIOReturnSuccess) return;

    hidDevice = (IOHIDDeviceRef)CFRetain(device);
    const char *name = NULL, *manufacturer = NULL;
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product && CFGetTypeID(product) == CFStringGetTypeID()) {
        name = [(__bridge NSString *)product UTF8String];
    }
    CFTypeRef vendor = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDManufacturerKey));
    if (vendor && CFGetTypeID(vendor) == CFStringGetTypeID()) {
        manufacturer = [(__bridge NSString *)vendor UTF8String];
    }
    hid_pad_reset();
    IOHIDDeviceRegisterInputValueCallback(device, hid_value, NULL);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    hidPad.present = 1;
    fprintf(stderr, "[totk-input] HID gamepad connected: %s (%s)\n", name ? name : "unknown", manufacturer ? manufacturer : "unknown");
    refresh_gamepads();
}

static void hid_matched(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)sender;
    if (result == kIOReturnSuccess) hid_pad_attach(device);
}

static void hid_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)result; (void)sender;
    if (hidDevice && CFEqual(hidDevice, device)) hid_pad_detach();
}

static void hid_pad_start(void) {
    if (hidManager) return;
    hid_pad_reset();
    hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hidManager) return;
    NSArray *matches = @[
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_GamePad) },
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Joystick) },
    ];
    IOHIDManagerSetDeviceMatchingMultiple(hidManager, (__bridge CFArrayRef)matches);
    IOHIDManagerRegisterDeviceMatchingCallback(hidManager, hid_matched, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(hidManager, hid_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDManagerOpen(hidManager, kIOHIDOptionsTypeNone);
}

#else
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static void hid_pad_start(void) {}
#endif

/* ---- Mouse mode (Mac, key 7; in mouse.txt) ----
   The window (runtime/frontend.m) holds the pointer while mouse mode is on and the window has the keyboard, and sends
   the mouse's buttons and movement here. Buttons are physical buttons 17-21 of the controller layout (controller_map.h:
   left attack, right draw the bow with left to shoot, middle target), so controls.txt can change them. Movement goes to
   runtime/mouse_look.h, ticked every 10 ms by a timer while mouse mode is on: the right stick (the stronger of it and a
   controller's) and, unless TOTK_MOUSE_GYRO=0 or the game has no six-axis device (TOTK_GYRO=0), the gyro, which the
   mouse then has to itself (runtime_motion_mouse). Settings: TOTK_MOUSE_SENSITIVITY 1-100 (50), TOTK_MOUSE_INVERT_Y=1,
   TOTK_MOUSE_COUNTERWEIGHT, TOTK_MOUSE_DECAY, TOTK_MOUSE_MIN_DECAY 0-100 (20, 18, 6). */
static _Atomic int mouseMode;
static unsigned mouseButtons;                  /* main thread; bit i = mouse button i (0 left, 1 right, 2 middle, 3, 4) */
static MouseLook mouseLook;                    /* gamepadLock */
static MouseLookSettings mouseSettings;        /* gamepadLock */
static int32_t mouseRX, mouseRY;               /* gamepadLock; the stick shown by the last tick */
static int mouseGyro;                          /* the mouse feeds the gyro in this mouse mode */
static dispatch_source_t mouseTimer;
static int mouseTicksByHand;                   /* tests/mouse/probe.m drives mouse_tick itself */
static void (*mouseHook)(void);                /* the window: mouse mode changed */

static void mouse_tick(void) {
    double gyro[3], acc[3]; int32_t rx, ry;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_tick(&mouseLook, &mouseSettings, &rx, &ry, gyro, acc);
    mouseRX = rx; mouseRY = ry;
    int feed = mouseGyro;
    pthread_mutex_unlock(&gamepadLock);
    if (feed) runtime_motion_feed_mouse(acc, gyro, runtime_now_ns());
}

static void mouse_apply(int on) {   /* start or stop the ticks and the gyro takeover */
    if (on) {
        const char *g = getenv("TOTK_MOUSE_GYRO");
        MouseLookSettings settings = mouse_look_settings(getenv("TOTK_MOUSE_SENSITIVITY"), getenv("TOTK_MOUSE_INVERT_Y"),
                                                         getenv("TOTK_MOUSE_COUNTERWEIGHT"), getenv("TOTK_MOUSE_DECAY"), getenv("TOTK_MOUSE_MIN_DECAY"));
        int gyro = runtime_gyro_enabled() && !(g && !strcmp(g, "0"));
        pthread_mutex_lock(&gamepadLock);
        mouseSettings = settings; mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = gyro;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(gyro);
        fprintf(stderr, "[totk-input] mouse mode on: sensitivity %d%s, counterweight %d, decay %d, minimum decay %d, gyro %s\n",
                settings.sensitivity, settings.invert_y ? " (Y inverted)" : "", settings.counterweight, settings.decay, settings.min_decay,
                gyro ? "from the mouse" : "not from the mouse");
        if (!mouseTicksByHand && !mouseTimer) {
            mouseTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_queue_create("totk.mouse", DISPATCH_QUEUE_SERIAL));
            dispatch_source_set_timer(mouseTimer, dispatch_time(DISPATCH_TIME_NOW, MOUSE_LOOK_TICK_NS), MOUSE_LOOK_TICK_NS, 1000000);
            dispatch_source_set_event_handler(mouseTimer, ^{ mouse_tick(); });
            dispatch_resume(mouseTimer);
        }
    } else {
        if (mouseTimer) { dispatch_source_cancel(mouseTimer); mouseTimer = nil; }
        pthread_mutex_lock(&gamepadLock);
        mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = 0;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(0);
        fprintf(stderr, "[totk-input] mouse mode off\n");
    }
    if (mouseHook) dispatch_async(dispatch_get_main_queue(), ^{ mouseHook(); });
}

static void load_mouse_mode(void) {
    char path[4096], word[16] = {0};
    if (!setting_read("mouse.txt", word, sizeof word, path, sizeof path)) return;
    int on = !strcmp(word, "on\n") || !strcmp(word, "on");
    if (!on && strcmp(word, "off\n") && strcmp(word, "off")) fprintf(stderr, "[totk-input] %s: not on or off; mouse mode off\n", path);
    if (on != atomic_load(&mouseMode)) { atomic_store(&mouseMode, on); mouse_apply(on); }
}

int runtime_mouse_enabled(void) { return atomic_load(&mouseMode); }
void runtime_mouse_set_hook(void (*hook)(void)) { mouseHook = hook; }

/* Key 7 (runtime/input.c). */
int runtime_mouse_toggle(void) {
    int on = !atomic_load(&mouseMode);
    atomic_store(&mouseMode, on);
    setting_write("mouse.txt", on ? "on" : "off", "mouse mode");
    if (!on) dispatch_async(dispatch_get_main_queue(), ^{ runtime_mouse_release(); });
    mouse_apply(on);
    return on;
}

void runtime_mouse_move(double dx, double dy) {   /* the window, while it holds the pointer */
    if (!atomic_load(&mouseMode)) return;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_move(&mouseLook, dx, dy, &mouseSettings);
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_mouse_button(int button, int down) {   /* main thread */
    if (button < 0 || button >= CONTROLLER_MOUSE_BUTTONS || (down && !atomic_load(&mouseMode))) return;
    unsigned bit = 1u << button, next = down ? mouseButtons | bit : mouseButtons & ~bit;
    if (next == mouseButtons) return;
    mouseButtons = next;
    refresh_gamepads();
}

void runtime_mouse_release(void) {   /* main thread: the window let the pointer go (focus lost, text entry, mouse mode off) */
    pthread_mutex_lock(&gamepadLock);
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
    if (mouseButtons) { mouseButtons = 0; refresh_gamepads(); }
}

/* Two players (games/mvdk: Mario vs. Donkey Kong's co-op): the first controller is player 1, with the keyboard, the mouse,
   a generic HID pad and the touch controls; the second (and any further) controller is player 2, the Switch's controller
   No. 2 (runtime/input.c), with the same layout file, held buttons only. TOTK_TWO_PLAYERS=0 merges every controller into
   player 1, as before. */
static RuntimeGamepadState player2State;
static uint64_t player2Edges;
static int two_players(void) { static int v = -1; if (v < 0) { const char *e = getenv("TOTK_TWO_PLAYERS"); v = !(e && !strcmp(e, "0")); } return v; }

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0}, second = {0};
    uint64_t physical2 = 0;
    int index = 0;
    uint64_t physical = (uint64_t)mouseButtons << CONTROLLER_MOUSE_FIRST;
    phone_merge(0, &next, &physical);
    if (two_players()) phone_merge(1, &second, &physical2);
    else phone_merge(1, &next, &physical);
    int32_t nativeLx = 0, nativeLy = 0;
    uint64_t rawAt = 0;
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        int player = two_players() && index++ > 0 ? 2 : 1;
        GCControllerPlayerIndex light = player == 1 ? GCControllerPlayerIndex1 : GCControllerPlayerIndex2;
        if (two_players() && controller.playerIndex != light) controller.playerIndex = light;
        if (player == 2) {
            second.connected = 1;
            physical2 |= gamepad_buttons(pad, face_by_position(controller));
            second.lx = stronger_axis(second.lx, stick_axis(pad.leftThumbstick.xAxis.value));
            second.ly = stronger_axis(second.ly, stick_axis(pad.leftThumbstick.yAxis.value));
            second.rx = stronger_axis(second.rx, stick_axis(pad.rightThumbstick.xAxis.value));
            second.ry = stronger_axis(second.ry, stick_axis(pad.rightThumbstick.yAxis.value));
            continue;
        }
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
        nativeLx = stronger_axis(nativeLx, stick_axis(lx));
        nativeLy = stronger_axis(nativeLy, stick_axis(ly));
        int wasActive = rawLeft.active;
        float rawX, rawY;
        if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &rawX, &rawY)) {
            lx = gamepad_hid_reach(&rawLeftReach[0], rawX); ly = gamepad_hid_reach(&rawLeftReach[1], rawY);   /* the stick's reach (#2417) */
            rawAt = rawLeft.at;
            if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
        }
        next.lx = stronger_axis(next.lx, stick_axis(lx));
        next.ly = stronger_axis(next.ly, stick_axis(ly));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
    if (hidPad.present) {
        next.connected = 1;
        physical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
    }
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
    int moving = next.lx || next.ly;
    physicalPrev = physical;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    uint64_t held2 = physical2 & ((1ULL << CONTROLLER_MOUSE_FIRST) - 1);
    for (int i = 0; i < CONTROLLER_MOUSE_FIRST; i++) if (controllerModes[i] != CONTROLLER_HOLD) held2 &= ~(1ULL << i);
    second.buttons = controller_map_apply(controllerMap, held2);
    pthread_mutex_lock(&gamepadLock);
    if (second.connected != player2State.connected)
        fprintf(stderr, "[totk-input] player 2 %s\n", second.connected ? "connected: the second controller" : "disconnected");
    player2Edges |= second.buttons & ~player2State.buttons;
    player2State = second;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    gamepadRawLeftAt = rawAt;
    gamepadNativeLx = nativeLx; gamepadNativeLy = nativeLy;
    pthread_mutex_unlock(&gamepadLock);
#elif defined(GAME_LM3)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
/* The settings panel (key 1, runtime/settings_panel.h) and the text entry bar read the controller here instead of the
   game: textPad and textEdges are the physical buttons (controller_map.h order) and the sticks. */
static RuntimeGamepadState textPad;
static uint64_t textEdges;
static _Atomic int textCapture;       /* gamepadLock: 1 the panel owns input, 2 wait for release, 0 the game */
static BOOL started;
static _Atomic int settingsShortcutEnabled;
static int settingsShortcutDown, settingsShortcutPending;
/* The controller's way to the settings panel (as games/totk and games/acnh): L3 and R3 pressed together by default, or
   one button the player picks in the key bindings (the touchpad, say), kept in controller-settings.txt. It opens or
   closes the panel as soon as it is all down; from there the game gets no controller input until everything is
   released. A picked button drives nothing in the game. */
#define SETTINGS_CHORD ((1ull << 4) | (1ull << 5))
static _Atomic int settingsButton = CONTROLLER_SETTINGS_CHORD;   /* physical button (controller_map.h), -1 the chord, -2 none */
static inline int settings_trigger_down(uint64_t buttons, uint64_t trigger) { return trigger != 0 && (buttons & trigger) == trigger; }
static uint64_t settings_trigger(void) {
    int b = atomic_load(&settingsButton);
    return b >= 0 ? 1ull << b : b == CONTROLLER_SETTINGS_CHORD ? SETTINGS_CHORD : 0;
}
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);
static void (*captureHook)(void);
static int captureDown, captureSeen;   /* the capture button as the reports say, and as refresh_gamepads last saw it */
/* The screenshot button (controller_map.h CONTROLLER_SCREENSHOT_*, games/totk user 2026-11-11): the physical button whose
   3-second hold takes the capture button's picture, -1 none; chosen in the key bindings and kept in
   controller-screenshot.txt. */
static _Atomic int screenshotButton = CONTROLLER_SCREENSHOT_DEFAULT;
static ControllerHold screenshotHold;   /* gamepadLock */

/* The capture button (the window's screenshot, runtime/screenshot.h; as games/odyssey): macOS's Share button on a controller
   GameController reports, or bit 5 of a Switch controller's 0x30 HID report (a Pro Controller's square button below the
   D-pad, gamepad_feedback.m, while it reads that controller's motion from its reports). Both only set a flag, and the
   refresh that follows calls the hook once per press. A macOS shortcut already bound to the button keeps it (System
   Settings > Game Center): the button then takes no picture. */
void runtime_capture_set_hook(void (*hook)(void)) { captureHook = hook; }
/* The input file's "capture" (runtime/input.c) and the screenshot key: the capture button pressed once. */
void runtime_capture_press(void) { if (captureHook) captureHook(); }
/* A Switch 0x30 report: 1 while its button 5 is down, which arrives every few milliseconds while it is held. */
void runtime_gamepad_switch_capture(void *controller, int pressed) {
    if (!controller) captureDown = 0;
    else if (pressed && !captureDown) { captureDown = 1; refresh_gamepads(); }   /* the refresh calls the hook once */
    else if (!pressed && captureDown) captureDown = 0;
}

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt, which
   the settings panel's key bindings write). No file: the default layout. A file that does not parse leaves the default
   and names its bad line in the log (the panel writes it again at the next change). */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) { fprintf(stderr, "[totk-input] %s: too large; using the default controller layout\n", path); return; }
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s; using the default controller layout\n", path, line, error); return; }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

/* Settings of the panel, one word each in a file next to controls.txt (TOTK_CONTROLS; a run without it, such as a test,
   neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void file_write(const char *path, const char *text, const char *what) {   /* whole or not at all */
    char temp[4200];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s", text) >= 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], text[16384];
    if (!setting_path(name, path, sizeof path)) return;
    size_t n = strlen(word);
    snprintf(text, sizeof text, "%s%s", word, n && word[n - 1] == '\n' ? "" : "\n");
    file_write(path, text, what);
}

/* The same files for the rest of the runtime: 1 with the file's text in word as written (the caller drops the blanks
   around the word), 0 when there is no such file or no settings folder (a run without TOTK_CONTROLS). */
int runtime_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    return setting_read(name, word, size, path, sizeof path);
}
void runtime_setting_save(const char *name, const char *word, const char *what) { setting_write(name, word, what); }
/* ... or removes it: the default again (the settings panel's resets). */
void runtime_setting_remove(const char *name) {
    char path[4096];
    if (setting_path(name, path, sizeof path)) unlink(path);
}

/* The settings panel's key bindings (main thread, as refresh_gamepads): the layout in force, a new one (saved in the
   TOTK_CONTROLS file with only what differs from the default), or the default (the file removed). */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes) {
    memcpy(map, controllerMap, sizeof controllerMap); memcpy(modes, controllerModes, sizeof controllerModes);
}
static void controller_map_changed(void) {
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
#if defined(GAME_LM3)
    pthread_mutex_lock(&gamepadLock);
    screenshotHold = (ControllerHold){0};
    pthread_mutex_unlock(&gamepadLock);
#endif
    refresh_gamepads();
}
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes) {
    memcpy(controllerMap, map, sizeof controllerMap); memcpy(controllerModes, modes, sizeof controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS"); char text[8192];
    if (path && *path && controller_map_format(controllerMap, controllerModes, text, sizeof text) > 0) file_write(path, text, "controller layout");
    fprintf(stderr, "[totk-input] controller layout: changed in the settings panel\n");
}
void runtime_controller_map_reset(void) {
    controller_map_default(controllerMap, controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS");
    if (path && *path) unlink(path);
    fprintf(stderr, "[totk-input] controller layout: default (reset)\n");
}

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), in the settings panel, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

/* The settings panel's button (key bindings): -1 the L3 + R3 chord, -2 none ("none"), else the physical button, saved in
   controller-settings.txt by its controls.txt name; -1 removes the file. */
static void load_settings_button(void) {
    char path[4096], word[32] = {0};
    if (!setting_read("controller-settings.txt", word, sizeof word, path, sizeof path)) return;
    word[strcspn(word, " \t\r\n")] = 0;
    if (!strcasecmp(word, "none")) {
        atomic_store(&settingsButton, CONTROLLER_SETTINGS_NONE);
        fprintf(stderr, "[totk-input] settings panel button: none (%s)\n", path);
        return;
    }
    for (int i = 0; i < CONTROLLER_BUTTONS; i++)
        if (!strcasecmp(word, controller_physical_names[i])) {
            atomic_store(&settingsButton, i);
            fprintf(stderr, "[totk-input] settings panel button: %s (%s)\n", controller_physical_names[i], path);
            return;
        }
    fprintf(stderr, "[totk-input] %s: not a controller button; the settings panel stays on L3 + R3\n", path);
}
int runtime_gamepad_settings_button(void) { return atomic_load(&settingsButton); }
void runtime_gamepad_settings_button_set(int physical) {
    if (physical >= CONTROLLER_BUTTONS) return;
    if (physical < CONTROLLER_SETTINGS_NONE) physical = CONTROLLER_SETTINGS_CHORD;
    atomic_store(&settingsButton, physical);
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());
    screenshotHold = (ControllerHold){0};
    pthread_mutex_unlock(&gamepadLock);
    if (physical == CONTROLLER_SETTINGS_CHORD) runtime_setting_remove("controller-settings.txt");
    else setting_write("controller-settings.txt", physical == CONTROLLER_SETTINGS_NONE ? "none" : controller_physical_names[physical], "settings panel button");
    fprintf(stderr, "[totk-input] settings panel button: %s\n", physical == CONTROLLER_SETTINGS_NONE ? "none" : physical == CONTROLLER_SETTINGS_CHORD ? "L3 + R3" : controller_physical_names[physical]);
    refresh_gamepads();
}

/* The screenshot button (key bindings): CONTROLLER_SCREENSHOT_DEFAULT (the touchpad) without a file; the file names another
   by its controls.txt name, or "none". */
static void load_screenshot_button(void) {
    char path[4096], word[32] = {0};
    if (!setting_read("controller-screenshot.txt", word, sizeof word, path, sizeof path)) return;
    word[strcspn(word, " \t\r\n")] = 0;
    if (!strcasecmp(word, "none")) {
        atomic_store(&screenshotButton, -1);
        fprintf(stderr, "[totk-input] screenshot button: none (%s)\n", path);
        return;
    }
    for (int i = 0; i <= CONTROLLER_SWITCH_BUTTONS; i++)   /* the controller's buttons and the touchpad */
        if (!strcasecmp(word, controller_physical_names[i])) {
            atomic_store(&screenshotButton, i);
            fprintf(stderr, "[totk-input] screenshot button: %s (%s)\n", controller_physical_names[i], path);
            return;
        }
    fprintf(stderr, "[totk-input] %s: not a controller button; the screenshot stays on the %s\n", path,
            controller_physical_names[CONTROLLER_SCREENSHOT_DEFAULT]);
}
int runtime_gamepad_screenshot_button(void) { return atomic_load(&screenshotButton); }
void runtime_gamepad_screenshot_button_set(int physical) {
    if (physical > CONTROLLER_SWITCH_BUTTONS) return;
    if (physical < 0) physical = -1;
    atomic_store(&screenshotButton, physical);
    pthread_mutex_lock(&gamepadLock);
    screenshotHold = (ControllerHold){0};   /* a hold of the old button does not carry over */
    pthread_mutex_unlock(&gamepadLock);
    if (physical == CONTROLLER_SCREENSHOT_DEFAULT) runtime_setting_remove("controller-screenshot.txt");
    else setting_write("controller-screenshot.txt", physical < 0 ? "none" : controller_physical_names[physical], "screenshot button");
    fprintf(stderr, "[totk-input] screenshot button: %s\n", physical < 0 ? "none" : controller_physical_names[physical]);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

/* An overlay (the cheat panel, frontend.m) may take the controllers: the hook sees the held and newly pressed buttons
   (left stick up / down as bits 16 / 17) and returns 1 to keep them from the game. Buttons still held when it lets go
   stay hidden from the game until released, so the button that closed the overlay does not also act in the game. */
static int (*overlayHook)(uint64_t held, uint64_t pressed);
static uint64_t overlayPrev, overlaySwallow, overlayHeld;   // overlayHeld: buttons down while the overlay had them
static int overlayActive;
void runtime_gamepad_set_overlay(int (*hook)(uint64_t held, uint64_t pressed)) { overlayHook = hook; }
static void refresh_gamepads(void) {   // on the main queue (controller value handlers and notifications)
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    int capture = captureDown;
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        if (!capture && pad.buttons[GCInputButtonShare].isPressed) capture = 1;   /* the capture button (see runtime_capture_set_hook) */
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
#if TARGET_OS_OSX
    /* A DSU server's pad (dsu_client.h): its buttons (the physical order, controller_map.h) and sticks join the controllers'. */
    if (dsuInput.connected && dsuAt && runtime_now_ns() - dsuAt < 500000000ull) {
        next.connected = 1;
        physical |= dsuInput.buttons & ((1ull << CONTROLLER_BUTTONS) - 1);
        float axes[4];
        for (int i = 0; i < 4; i++) axes[i] = (dsuInput.axes[i] - 128) / (dsuInput.axes[i] >= 128 ? 127.f : 128.f);
        next.lx = stronger_axis(next.lx, stick_axis(axes[0])); next.ly = stronger_axis(next.ly, stick_axis(axes[1]));
        next.rx = stronger_axis(next.rx, stick_axis(axes[2])); next.ry = stronger_axis(next.ry, stick_axis(axes[3]));
    }
#endif
    if (capture && !captureSeen && captureHook) captureHook();
    captureSeen = capture;
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
    int shotButton = atomic_load(&screenshotButton), shotHeld = !atomic_load(&textCapture) && shotButton >= 0 && (physical >> shotButton & 1), shotFire = 0;
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
    if (atomic_load(&settingsButton) >= 0) suppressed |= trigger;   /* a picked button is the panel's only */
    int shortcut = settingsShortcutEnabled && settings_trigger_down(physical, trigger);
    int moving = next.lx || next.ly;
    physicalPrev = physical;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
        if (!textCapture && !shortcut && kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
            if (!textCapture && !shortcut && (edges & bit)) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    if (overlayHook) {   /* the cheat panel reads the physical buttons (a remap cannot lock it out); while it has them the game gets none */
        uint64_t seen = physical | (next.ly > 16384 ? 1ULL << 16 : 0) | (next.ly < -16384 ? 1ULL << 17 : 0);
        int take = overlayHook(seen, seen & ~overlayPrev);
        overlayPrev = seen;
        if (overlayActive && !take) overlaySwallow = next.buttons & overlayHeld;
        overlayActive = take;
        if (take) { overlayHeld = next.buttons; next = (RuntimeGamepadState){.connected = next.connected}; }
        overlaySwallow &= next.buttons;
        next.buttons &= ~overlaySwallow;
    }
    pthread_mutex_lock(&gamepadLock);
    if (shortcut && !settingsShortcutDown) {
        settingsShortcutPending = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the controller, until it is released */
    }
    settingsShortcutDown = shortcut;
    uint64_t all = (1ull << CONTROLLER_BUTTONS) - 1;
    textEdges |= (physical & all) & ~textPad.buttons;
    textPad = next; textPad.buttons = physical & all;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    /* The screenshot button held CONTROLLER_SCREENSHOT_HOLD_MS: one picture per hold. A button held still sends no report,
       so the refresh comes again when the time is up. What else the button does is untouched. */
    const uint64_t shotNeed = CONTROLLER_SCREENSHOT_HOLD_MS * 1000000ull;
    int shotStarted = shotHeld && !screenshotHold.down;
    screenshotHold = controller_hold_next(screenshotHold, shotHeld, now, shotNeed, &shotFire);
    uint64_t shotWait = shotStarted ? controller_hold_wait(screenshotHold, now, shotNeed) : UINT64_MAX;
    pthread_mutex_unlock(&gamepadLock);
    if (shotWait != UINT64_MAX)
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(shotWait + 20 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
    if (shotFire) {
        fprintf(stderr, "[totk-input] screenshot: %s held %d s\n", controller_physical_names[shotButton], CONTROLLER_SCREENSHOT_HOLD_MS / 1000);
        if (captureHook) captureHook();   /* the capture button's own path (screenshot.h screenshot_request) */
    }
}

/* The settings panel: auto, Xbox, PlayStation or Switch; the held buttons are read again at once. */
int runtime_gamepad_type_set(int type) {
    if (type < GAMEPAD_TYPE_AUTO || type >= GAMEPAD_TYPE_COUNT) return atomic_load(&controllerType);
    if (type == atomic_load(&controllerType)) return type;
    atomic_store(&controllerType, type);
    setting_write("controller-type.txt", gamepad_type_name(type), "controller type");
    fprintf(stderr, "[totk-input] controller type: %s (settings)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the panel and the overlay (main thread): the picked type; *detected = what auto takes the first connected
   controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

/* The left Joy-Con of a pair for the corner box (shared/runtime/hud_box.h): not read from HID reports here, so unknown. */
int runtime_gamepad_battery_left_percent(void) { return -1; }
/* For the overlay (main thread): the first controller's battery as a whole percent, -1 none or unknown. */
int runtime_gamepad_battery_percent(void) {
    for (GCController *controller in GCController.controllers)
        if (controller.battery && controller.battery.batteryState != GCDeviceBatteryStateUnknown)
            return (int)lroundf(controller.battery.batteryLevel * 100.0f);
    return -1;
#elif defined(GAME_ORI)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
static _Atomic int gamepadTypeOverride;   /* 0=auto, 1=Xbox, 2=PlayStation, 3=Switch */
static _Atomic int gamepadBgEvents;

void runtime_gamepad_type_set(int type) {
    if (type < 0 || type > 3) type = 0;
    atomic_store(&gamepadTypeOverride, type);
}
int runtime_gamepad_type_get(void) { return atomic_load(&gamepadTypeOverride); }
void runtime_gamepad_background_set(int on) {
    atomic_store(&gamepadBgEvents, on ? 1 : 0);
    dispatch_async(dispatch_get_main_queue(), ^{
        GCController.shouldMonitorBackgroundEvents = on ? YES : NO;
    });
}
void runtime_gamepad_detected_name(char *out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    for (GCController *c in GCController.controllers) {
        if (!c.extendedGamepad) continue;
        const char *name = c.vendorName.UTF8String ?: c.productCategory.UTF8String;
        if (name && *name) { snprintf(out, cap, "%s", name); return; }
    }
}

static int gamepad_names_playstation(const char *text) {
    if (!text) return 0;
    return strcasestr(text, "playstation") || strcasestr(text, "dualsense") ||
           strcasestr(text, "dualshock") || strcasestr(text, "sony");
}

#endif
static int face_by_position(GCController *controller) {
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
    int ov = atomic_load(&gamepadTypeOverride);
    const char *cat = controller.productCategory.UTF8String;
    const char *ven = controller.vendorName.UTF8String;
    int is_nintendo = gamepad_names_nintendo(cat) || gamepad_names_nintendo(ven);
    if (ov == 1) return 0;                    /* Xbox: match A/B/X/Y labels (Xbox A->A, B->B, X->X, Y->Y) */
    if (ov == 2 || ov == 3) return is_nintendo ? 0 : 1;   /* PlayStation / Switch physical positions (right->A, bottom->B) */
    /* Auto: respect explicit TOTK_FACE_BUTTONS if set; otherwise Xbox & Nintendo match A/B/X/Y labels, PlayStation uses physical positions. */
    const char *e = getenv("TOTK_FACE_BUTTONS");
    if (e && !strcmp(e, "label")) return 0;
    if (e && !strcmp(e, "position")) return 1;
    if (is_nintendo) return 0;
    if (gamepad_names_playstation(cat) || gamepad_names_playstation(ven)) return 1;
    return 0;
#else
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
#endif
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

/* An overlay (the cheat panel, frontend.m) may take the controllers: the hook sees the held and newly pressed buttons
   (left stick up / down as bits 16 / 17) and returns 1 to keep them from the game. Buttons still held when it lets go
   stay hidden from the game until released, so the button that closed the overlay does not also act in the game. */
static int (*overlayHook)(uint64_t held, uint64_t pressed);
static uint64_t overlayPrev, overlaySwallow, overlayHeld;   // overlayHeld: buttons down while the overlay had them
static int overlayActive;
void runtime_gamepad_set_overlay(int (*hook)(uint64_t held, uint64_t pressed)) { overlayHook = hook; }
static void refresh_gamepads(void) {   // on the main queue (controller value handlers and notifications)
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
    int moving = next.lx || next.ly;
    physicalPrev = physical;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    if (overlayHook) {   /* the cheat panel reads the physical buttons (a remap cannot lock it out); while it has them the game gets none */
        uint64_t seen = physical | (next.ly > 16384 ? 1ULL << 16 : 0) | (next.ly < -16384 ? 1ULL << 17 : 0);
        int take = overlayHook(seen, seen & ~overlayPrev);
        overlayPrev = seen;
        if (overlayActive && !take) overlaySwallow = next.buttons & overlayHeld;
        overlayActive = take;
        if (take) { overlayHeld = next.buttons; next = (RuntimeGamepadState){.connected = next.connected}; }
        overlaySwallow &= next.buttons;
        next.buttons &= ~overlaySwallow;
    }
    pthread_mutex_lock(&gamepadLock);
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    pthread_mutex_unlock(&gamepadLock);
#elif defined(GAME_TOMODACHI)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static uint64_t gamepad_buttons(GCExtendedGamepad *pad) {
    uint64_t buttons = 0;
    if (pad.buttonA.isPressed) buttons |= 1ULL << 0;
    if (pad.buttonB.isPressed) buttons |= 1ULL << 1;
    if (pad.buttonX.isPressed) buttons |= 1ULL << 2;
    if (pad.buttonY.isPressed) buttons |= 1ULL << 3;
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    return buttons;
}

/* The older, non-extended profile: face buttons, shoulders, triggers and the d-pad (no thumbsticks). Most macOS
   controllers expose GCExtendedGamepad, but a few cheap / legacy pads only expose GCGamepad; map what exists. */
static uint64_t gamepad_buttons_legacy(GCGamepad *pad) {
    uint64_t buttons = 0;
    if (pad.buttonA.isPressed) buttons |= 1ULL << 0;
    if (pad.buttonB.isPressed) buttons |= 1ULL << 1;
    if (pad.buttonX.isPressed) buttons |= 1ULL << 2;
    if (pad.buttonY.isPressed) buttons |= 1ULL << 3;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    return buttons;
}

/* TOTK_GAMEPAD_SWAP_ABXY=1: swap the face buttons (A<->B, X<->Y) for users who prefer the opposite layout. */
static int gamepad_swap_abxy_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("TOTK_GAMEPAD_SWAP_ABXY"); on = e && atoi(e); } return on; }
static uint64_t gamepad_swap_abxy(uint64_t b) {
    if (!gamepad_swap_abxy_on()) return b;
    uint64_t r = b & ~0xFULL;
    if (b & 1) r |= 2; if (b & 2) r |= 1; if (b & 4) r |= 8; if (b & 8) r |= 4;
    return r;
}

static int gamepad_log_on(void) { static int on = -1; if (on < 0) on = getenv("TOTK_GAMEPAD_LOG") != NULL; return on; }

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (pad) {
            next.connected = 1;
            uint64_t buttons=gamepad_buttons(pad);
            next.buttons |= runtime_title_physical_buttons?runtime_title_physical_buttons(buttons,controller.productCategory.UTF8String,controller.vendorName.UTF8String):buttons;
            next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
            next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
            next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
            next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
        } else if (controller.gamepad) {
            next.connected = 1;
            uint64_t buttons=gamepad_buttons_legacy(controller.gamepad);
            next.buttons |= runtime_title_physical_buttons?runtime_title_physical_buttons(buttons,controller.productCategory.UTF8String,controller.vendorName.UTF8String):buttons;
        }
    }
    uint64_t phone = 0;
    phone_merge(0, &next, &phone);
    next.buttons |= (phone & ~15ULL) | ((phone & 5) << 1) | ((phone & 10) >> 1);
    next.buttons = gamepad_swap_abxy(next.buttons);
    pthread_mutex_lock(&gamepadLock);
    uint64_t prev = gamepadState.buttons;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    /* Sticks change continuously; log them only after a sizeable move (and the return to centre), so a pad test
       shows the actual axis values without flooding the log. */
    static RuntimeGamepadState logged;
    int stick_moved = abs(next.lx - logged.lx) > 8000 || abs(next.ly - logged.ly) > 8000 ||
                      abs(next.rx - logged.rx) > 8000 || abs(next.ry - logged.ry) > 8000;
    if (gamepad_log_on() && (next.buttons != prev || next.connected != gamepadState.connected || stick_moved)) {
        fprintf(stderr, "[totk-input] gamepad state: connected=%d buttons=%#llx lx=%d ly=%d rx=%d ry=%d\n",
                next.connected, (unsigned long long)next.buttons, next.lx, next.ly, next.rx, next.ry);
        logged = next;
    }
    gamepadState = next;
    pthread_mutex_unlock(&gamepadLock);
    if(runtime_title_gamepad_event)runtime_title_gamepad_event(next);
#elif defined(GAME_UNICORN)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
    int moving = next.lx || next.ly;
    physicalPrev = physical;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    pthread_mutex_lock(&gamepadLock);
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    pthread_mutex_unlock(&gamepadLock);
#elif defined(GAME_WONDER)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static RuntimeGamepadState textPad;
static uint64_t textEdges;
static _Atomic int textCapture;       /* gamepadLock: 1 UI owns input, 2 wait for release, 0 game */
static BOOL started;
static _Atomic int settingsShortcutEnabled;
static int settingsShortcutDown, settingsShortcutPending;
/* The chord opens the settings panel only once it has been held for a second (user 2026-10-27): L2 + R2 + L3 is also
   ZL + ZR + L3 in the game, pressed together for a moment while sneaking with the bow. Held still, the controller sends
   no events, so the panel's 60 Hz timer (runtime_gamepad_settings_requested) decides when the second is up. */
#define SETTINGS_HOLD_NS 1000000000ULL
static uint64_t settingsChordSince;
static int settingsChordFired;
#define SETTINGS_CHORD ((1ull << 8) | (1ull << 9) | (1ull << 4))
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static __weak GCController *rawLeftController, *rawRightController;
static SwitchLeftFallback rawLeft, rawRight;
/* The HID stick fallback's reach (gamepad_layout.h gamepad_hid_reach), X and Y of each stick: a Switch Pro Controller's sticks
   stop at about 0.68-0.83 of the 12-bit range, so without it the fallback gave 64-79 % of a full push (#2417, as
   shared/runtime/gamepad_core.h). Reset with the fallback. */
static GamepadHidReach rawLeftReach[2], rawRightReach[2];
static uint64_t gamepadRawLeftAt, gamepadRawRightAt;
static int32_t gamepadNativeLx, gamepadNativeLy, gamepadNativeRx, gamepadNativeRy;   /* the sticks as GameController reads them */
static void refresh_gamepads(void);

/* Called on the main run loop by the already-open Switch HID motion stream. */
void runtime_gamepad_switch_left(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawLeftController != controller) { rawLeft = (SwitchLeftFallback){0}; memset(rawLeftReach, 0, sizeof rawLeftReach); }
    rawLeftController = controller;
    switch_left_feed(&rawLeft, x, y, runtime_now_ns());
    refresh_gamepads();
}
void runtime_gamepad_switch_right(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawRightController != controller) { rawRight = (SwitchLeftFallback){0}; memset(rawRightReach, 0, sizeof rawRightReach); }
    rawRightController = controller;
    switch_left_feed(&rawRight, x, y, runtime_now_ns());
    refresh_gamepads();
}

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

/* Settings the keys change (6: controller type, 7: mouse mode), one word each in a file next to controls.txt
   (TOTK_CONTROLS; a run without it, such as a test, neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], temp[4200];
    if (!setting_path(name, path, sizeof path)) return;
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s\n", word) > 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

/* The same one-word files for the rest of the runtime: 1 with the file's text in word as written (the caller drops the
   blanks around the word), 0 when there is no such file or no settings folder (a run without TOTK_CONTROLS). */
int runtime_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    return setting_read(name, word, size, path, sizeof path);
}
/* ... and saves one, as controller-type.txt is saved (the settings panel's controller rows). */
void runtime_setting_save(const char *name, const char *word, const char *what) { setting_write(name, word, what); }

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), in the Mac settings panel, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

static void save_controller_type(int type) { setting_write("controller-type.txt", gamepad_type_name(type), "controller type"); }

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    /* ZL / ZR: GameController counts a DualSense trigger as pressed from its first step of travel (value > 0, 1/255) and
       released at 0, with no chatter in between and nothing from a finger resting on it (measured over Bluetooth on macOS
       27.2, 2026-10-27), so a threshold of our own could only make the bow draw later. */
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

#if TARGET_OS_OSX
/* ---- Generic HID pads macOS will not hand to GameController ----

   GameController only adopts a fixed set of controller families, so a generic USB pad (a Switch-style clone, a DirectInput
   pad from a budget brand) is invisible to it: GCController.controllers stays empty and none of the code below ever runs.
   The HID stack still sees such a pad, and the kernel marks it, per device, with GameControllerSupportedHIDDevice = No.

   This backend opens exactly those devices - present and false, never absent - so a controller GameController already
   handles is not read twice, and feeds the same physical button bits and stick values as the GameController path. From
   there the player's layout file (controller_map.h) applies unchanged, so face buttons, modes and remapping work the same.

   Usages come from the pad's own descriptor, so nothing here is specific to one model: button usages 1-15, the hat switch,
   and the X/Y/Z/Rz axes. A pad whose buttons sit elsewhere simply leaves those bits unused. */
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static IOHIDManagerRef hidManager;
static IOHIDDeviceRef hidDevice;
static BOOL hidRefreshPending;
static unsigned char hidButtons[16];          /* usage 1..15, 1 = pressed */
static int hidHat = 8;                        /* 0 N, 1 NE, 2 E ... 7 NW; 8 centred */
static float hidX, hidY, hidZ, hidRz;         /* -1..1, 0 centred */

/* Axes and the hat are scaled from the element's own logical range (after PR #190): pads report 8-bit sticks (0..255),
   16-bit ones (0..65535 or -32768..32767) or a hat numbered from 1. A range the descriptor leaves empty counts as 0..255. */
static float hid_axis(IOHIDElementRef element, int v) {
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element);
    if (hi <= lo) { lo = 0; hi = 255; }
    float f = (float)(v - lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}
static int hid_hat(IOHIDElementRef element, int v) {   /* 8 positions (or 4, every other one); outside the range: centred */
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element), n = hi - lo + 1;
    if (v < lo || v > hi || (n != 8 && n != 4)) return 8;
    return (int)(v - lo) * (n == 4 ? 2 : 1);
}

/* The same physical bits gamepad_buttons() produces, so the layout file cannot tell the two sources apart. */
static void hid_pad_compute(void) {
    /* The usages are Switch-style: B at the bottom (1), A on the right (2), Y on the left (4), X at the top (5). Those are
       positions, so they go in as GameController's buttonA (bottom), buttonB (right), buttonX (left), buttonY (top) and
       are always taken by position, whatever the maker's name says. */
    uint64_t buttons = gamepad_face_positions(hidButtons[1], hidButtons[2], hidButtons[4], hidButtons[5], 1);
    if (hidButtons[14]) buttons |= 1ULL << 4;    /* l3 */
    if (hidButtons[15]) buttons |= 1ULL << 5;    /* r3 */
    if (hidButtons[7]) buttons |= 1ULL << 6;     /* l1 */
    if (hidButtons[8]) buttons |= 1ULL << 7;     /* r1 */
    if (hidButtons[9]) buttons |= 1ULL << 8;     /* l2 = ZL */
    if (hidButtons[10]) buttons |= 1ULL << 9;    /* r2 = ZR */
    if (hidButtons[12]) buttons |= 1ULL << 10;   /* menu = plus (start) */
    if (hidButtons[11]) buttons |= 1ULL << 11;   /* view = minus (select) */
    switch (hidHat) {
    case 0: buttons |= 1ULL << 13; break;
    case 1: buttons |= (1ULL << 13) | (1ULL << 14); break;
    case 2: buttons |= 1ULL << 14; break;
    case 3: buttons |= (1ULL << 14) | (1ULL << 15); break;
    case 4: buttons |= 1ULL << 15; break;
    case 5: buttons |= (1ULL << 15) | (1ULL << 12); break;
    case 6: buttons |= 1ULL << 12; break;
    case 7: buttons |= (1ULL << 12) | (1ULL << 13); break;
    default: break;
    }
    hidPad.present = 1;
    hidPad.buttons = buttons;
    hidPad.lx = stick_axis(hidX);
    hidPad.ly = stick_axis(-hidY);    /* HID Y grows downwards, the game's grows upwards */
    hidPad.rx = stick_axis(hidZ);
    hidPad.ry = stick_axis(-hidRz);
}

static void hid_value(void *context, IOReturn result, void *sender, IOHIDValueRef value) {
    (void)context; (void)result; (void)sender;
    IOHIDElementRef element = IOHIDValueGetElement(value);
    uint32_t page = IOHIDElementGetUsagePage(element), usage = IOHIDElementGetUsage(element);
    int v = (int)IOHIDValueGetIntegerValue(value);
    if (page == kHIDPage_Button && usage >= 1 && usage <= 15) {
        hidButtons[usage] = (unsigned char)(v != 0);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
        hidHat = hid_hat(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
        hidX = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
        hidY = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Z) {
        hidZ = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rz) {
        hidRz = hid_axis(element, v);
    } else {
        return;
    }
    hid_pad_compute();
    /* One report delivers a value per element: coalesce them into one refresh on the next run loop turn. */
    if (!hidRefreshPending) {
        hidRefreshPending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ hidRefreshPending = NO; refresh_gamepads(); });
    }
}

static void hid_pad_reset(void) {
    memset(hidButtons, 0, sizeof hidButtons);
    hidHat = 8;
    hidX = hidY = hidZ = hidRz = 0;
    hidPad = (HIDPadState){0};
}

static void hid_pad_detach(void) {
    if (!hidDevice) return;
    IOHIDDeviceUnscheduleFromRunLoop(hidDevice, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hidDevice, kIOHIDOptionsTypeNone);
    CFRelease(hidDevice);
    hidDevice = NULL;
    hid_pad_reset();
    fprintf(stderr, "[totk-input] HID gamepad disconnected\n");
    refresh_gamepads();
}

static void hid_pad_attach(IOHIDDeviceRef device) {
    if (hidDevice) return;
    /* Absent means GameController may well own it; only a definite No says the pad is unreachable otherwise. The flag also
       reads No on pads GameController does adopt (a Bluetooth Switch Pro Controller), so Nintendo, Sony and Microsoft
       devices are left to it. */
    CFTypeRef vendorId = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
    int vid = 0;
    if (vendorId && CFGetTypeID(vendorId) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)vendorId, kCFNumberIntType, &vid);
    if (vid == 0x057e || vid == 0x054c || vid == 0x045e) return;
    CFTypeRef supported = IOHIDDeviceGetProperty(device, CFSTR("GameControllerSupportedHIDDevice"));
    if (!supported || CFGetTypeID(supported) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)supported)) return;
    if (IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) != kIOReturnSuccess) return;

    hidDevice = (IOHIDDeviceRef)CFRetain(device);
    const char *name = NULL, *manufacturer = NULL;
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product && CFGetTypeID(product) == CFStringGetTypeID()) {
        name = [(__bridge NSString *)product UTF8String];
    }
    CFTypeRef vendor = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDManufacturerKey));
    if (vendor && CFGetTypeID(vendor) == CFStringGetTypeID()) {
        manufacturer = [(__bridge NSString *)vendor UTF8String];
    }
    hid_pad_reset();
    IOHIDDeviceRegisterInputValueCallback(device, hid_value, NULL);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    hidPad.present = 1;
    fprintf(stderr, "[totk-input] HID gamepad connected: %s (%s)\n", name ? name : "unknown", manufacturer ? manufacturer : "unknown");
    refresh_gamepads();
}

static void hid_matched(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)sender;
    if (result == kIOReturnSuccess) hid_pad_attach(device);
}

static void hid_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)result; (void)sender;
    if (hidDevice && CFEqual(hidDevice, device)) hid_pad_detach();
}

static void hid_pad_start(void) {
    if (hidManager) return;
    hid_pad_reset();
    hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hidManager) return;
    NSArray *matches = @[
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_GamePad) },
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Joystick) },
    ];
    IOHIDManagerSetDeviceMatchingMultiple(hidManager, (__bridge CFArrayRef)matches);
    IOHIDManagerRegisterDeviceMatchingCallback(hidManager, hid_matched, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(hidManager, hid_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDManagerOpen(hidManager, kIOHIDOptionsTypeNone);
}

#else
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static void hid_pad_start(void) {}
#endif

/* ---- Mouse mode (Mac, the settings panel; in mouse.txt) ----
   The window (runtime/frontend.m) holds the pointer while mouse mode is on and the window has the keyboard, and sends
   the mouse's buttons and movement here. Buttons are physical buttons 17-21 of the controller layout (controller_map.h:
   left attack, right draw the bow with left to shoot, middle target), so controls.txt can change them. Movement goes to
   runtime/mouse_look.h, ticked every 10 ms by a timer while mouse mode is on: the right stick (the stronger of it and a
   controller's) and, unless TOTK_MOUSE_GYRO=0 or the game has no six-axis device (TOTK_GYRO=0), the gyro, which the
   mouse then has to itself (runtime_motion_mouse). Settings: TOTK_MOUSE_SENSITIVITY 1-100 (50), TOTK_MOUSE_INVERT_Y=1,
   TOTK_MOUSE_COUNTERWEIGHT, TOTK_MOUSE_DECAY, TOTK_MOUSE_MIN_DECAY 0-100 (20, 18, 6). */
static _Atomic int mouseMode;
static unsigned mouseButtons;                  /* main thread; bit i = mouse button i (0 left, 1 right, 2 middle, 3, 4) */
static MouseLook mouseLook;                    /* gamepadLock */
static MouseLookSettings mouseSettings;        /* gamepadLock */
static int32_t mouseRX, mouseRY;               /* gamepadLock; the stick shown by the last tick */
static int mouseGyro;                          /* the mouse feeds the gyro in this mouse mode */
static dispatch_source_t mouseTimer;
static int mouseTicksByHand;                   /* tests/mouse/probe.m drives mouse_tick itself */
static void (*mouseHook)(void);                /* the window: mouse mode changed */

static void mouse_tick(void) {
    double gyro[3], acc[3]; int32_t rx, ry;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_tick(&mouseLook, &mouseSettings, &rx, &ry, gyro, acc);
    mouseRX = rx; mouseRY = ry;
    int feed = mouseGyro;
    pthread_mutex_unlock(&gamepadLock);
    if (feed) runtime_motion_feed_mouse(acc, gyro, runtime_now_ns());
}

static void mouse_apply(int on) {   /* start or stop the ticks and the gyro takeover */
    if (on) {
        const char *g = getenv("TOTK_MOUSE_GYRO");
        MouseLookSettings settings = mouse_look_settings(getenv("TOTK_MOUSE_SENSITIVITY"), getenv("TOTK_MOUSE_INVERT_Y"),
                                                         getenv("TOTK_MOUSE_COUNTERWEIGHT"), getenv("TOTK_MOUSE_DECAY"), getenv("TOTK_MOUSE_MIN_DECAY"));
        int gyro = runtime_gyro_enabled() && !(g && !strcmp(g, "0"));
        pthread_mutex_lock(&gamepadLock);
        mouseSettings = settings; mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = gyro;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(gyro);
        fprintf(stderr, "[totk-input] mouse mode on: sensitivity %d%s, counterweight %d, decay %d, minimum decay %d, gyro %s\n",
                settings.sensitivity, settings.invert_y ? " (Y inverted)" : "", settings.counterweight, settings.decay, settings.min_decay,
                gyro ? "from the mouse" : "not from the mouse");
        if (!mouseTicksByHand && !mouseTimer) {
            mouseTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_queue_create("totk.mouse", DISPATCH_QUEUE_SERIAL));
            dispatch_source_set_timer(mouseTimer, dispatch_time(DISPATCH_TIME_NOW, MOUSE_LOOK_TICK_NS), MOUSE_LOOK_TICK_NS, 1000000);
            dispatch_source_set_event_handler(mouseTimer, ^{ mouse_tick(); });
            dispatch_resume(mouseTimer);
        }
    } else {
        if (mouseTimer) { dispatch_source_cancel(mouseTimer); mouseTimer = nil; }
        pthread_mutex_lock(&gamepadLock);
        mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = 0;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(0);
        fprintf(stderr, "[totk-input] mouse mode off\n");
    }
    if (mouseHook) dispatch_async(dispatch_get_main_queue(), ^{ mouseHook(); });
}

static void load_mouse_mode(void) {
    char path[4096], word[16] = {0};
    if (!setting_read("mouse.txt", word, sizeof word, path, sizeof path)) return;
    int on = !strcmp(word, "on\n") || !strcmp(word, "on");
    if (!on && strcmp(word, "off\n") && strcmp(word, "off")) fprintf(stderr, "[totk-input] %s: not on or off; mouse mode off\n", path);
    if (on != atomic_load(&mouseMode)) { atomic_store(&mouseMode, on); mouse_apply(on); }
}

int runtime_mouse_enabled(void) { return atomic_load(&mouseMode); }
void runtime_mouse_set_hook(void (*hook)(void)) { mouseHook = hook; }

/* The settings panel (key 1, frontend.m). */
int runtime_mouse_set(int on) {
    on = !!on;
    if (on == atomic_load(&mouseMode)) return on;
    atomic_store(&mouseMode, on);
    setting_write("mouse.txt", on ? "on" : "off", "mouse mode");
    if (!on) dispatch_async(dispatch_get_main_queue(), ^{ runtime_mouse_release(); });
    mouse_apply(on);
    return on;
}

void runtime_mouse_move(double dx, double dy) {   /* the window, while it holds the pointer */
    if (!atomic_load(&mouseMode)) return;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_move(&mouseLook, dx, dy, &mouseSettings);
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_mouse_button(int button, int down) {   /* main thread */
    if (button < 0 || button >= CONTROLLER_MOUSE_BUTTONS || (down && !atomic_load(&mouseMode))) return;
    unsigned bit = 1u << button, next = down ? mouseButtons | bit : mouseButtons & ~bit;
    if (next == mouseButtons) return;
    mouseButtons = next;
    refresh_gamepads();
}

void runtime_mouse_release(void) {   /* main thread: the window let the pointer go (focus lost, text entry, mouse mode off) */
    pthread_mutex_lock(&gamepadLock);
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
    if (mouseButtons) { mouseButtons = 0; refresh_gamepads(); }
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = (uint64_t)mouseButtons << CONTROLLER_MOUSE_FIRST;
    phone_merge(0, &next, &physical);
    int32_t nativeLx = 0, nativeLy = 0, nativeRx = 0, nativeRy = 0;
    uint64_t rawAt = 0, rawRightAt = 0;
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
        nativeLx = stronger_axis(nativeLx, stick_axis(lx));
        nativeLy = stronger_axis(nativeLy, stick_axis(ly));
        int wasActive = rawLeft.active;
        float rawX, rawY;
        if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &rawX, &rawY)) {
            lx = gamepad_hid_reach(&rawLeftReach[0], rawX); ly = gamepad_hid_reach(&rawLeftReach[1], rawY);   /* the stick's reach (#2417) */
            rawAt = rawLeft.at;
            if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
        }
        next.lx = stronger_axis(next.lx, stick_axis(lx));
        next.ly = stronger_axis(next.ly, stick_axis(ly));
        float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
        nativeRx = stronger_axis(nativeRx, stick_axis(rx));
        nativeRy = stronger_axis(nativeRy, stick_axis(ry));
        int rightWasActive = rawRight.active;
        float rawRX, rawRY;
        if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rawRX, &rawRY)) {
            rx = gamepad_hid_reach(&rawRightReach[0], rawRX); ry = gamepad_hid_reach(&rawRightReach[1], rawRY);
            rawRightAt = rawRight.at;
            if (!rightWasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero; using live HID input\n");
        }
        next.rx = stronger_axis(next.rx, stick_axis(rx));
        next.ry = stronger_axis(next.ry, stick_axis(ry));
    }
    if (hidPad.present) {
        next.connected = 1;
        physical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
    }
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
    int moving = next.lx || next.ly;
    physicalPrev = physical;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
        if (!textCapture && !(settingsShortcutEnabled && (physical & SETTINGS_CHORD) == SETTINGS_CHORD) && kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
            if (!textCapture && !(settingsShortcutEnabled && (physical & SETTINGS_CHORD) == SETTINGS_CHORD) && (edges & bit)) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    pthread_mutex_lock(&gamepadLock);
    int chord = settingsShortcutEnabled && (physical & SETTINGS_CHORD) == SETTINGS_CHORD;
    if (chord && !settingsShortcutDown) { settingsChordSince = now; settingsChordFired = 0; }   /* the game keeps it until the second is up */
    settingsShortcutDown = chord;
    textEdges |= (physical & 0x1ffffu) & ~textPad.buttons;
    textPad = next; textPad.buttons = physical & 0x1ffffu;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    gamepadRawLeftAt = rawAt; gamepadRawRightAt = rawRightAt;
    gamepadNativeLx = nativeLx; gamepadNativeLy = nativeLy; gamepadNativeRx = nativeRx; gamepadNativeRy = nativeRy;
    pthread_mutex_unlock(&gamepadLock);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Two physical seats remain stable through hotplug. The shared sample also includes any extra pads,
   for single-player and for the settings panel's physical (unmapped) controls. */
enum { EXTRA_PADS = 2 };
typedef struct {
    RuntimeGamepadState native;
    int32_t lx, ly, rx, ry;                 /* Switch HID fallback, while its report is fresh */
    uint64_t leftAt, rightAt;
    uint64_t rawButtons, buttonsAt;
} PadSample;
typedef struct {
    uint64_t physicalPrev, buttons, pressedEdges, buttonsAt;
    uint64_t nativePhysical, nativeButtons;
    uint64_t tapUntil[CONTROLLER_BUTTONS];
    int toggleOn[CONTROLLER_BUTTONS], toggleMoved[CONTROLLER_BUTTONS];
} PadMapping;
static PadSample samples[3], shared;        /* gamepadLock: two seats, extra pads, and their combined physical state */
static PadMapping mappings[2];              /* gamepadLock */
static int twoPlayers;                      /* only the guest's controller support applet selects 2P */
static NSMutableArray<GCController *> *controllers;    /* main queue, in connection order */
static GCController *seats[2];
static NSArray<GCController *> *feedbackControllers;   /* main queue */
static int hidSeat = -1;
static uint64_t textEdges;
static RuntimeGamepadState touchState;
static void update_feedback_controllers(void);

#include "gamepad_game.h"   /* this game's hooks: mouse mode, the stick reach */
#include "gamepad_core.h"   /* the shared plumbing (shared/runtime) */

static RuntimeGamepadState pad_state(const PadSample *s);

static int settings_chord_held(void) {    /* gamepadLock held */
    uint64_t trigger = settings_trigger();
    if (!twoPlayers) return settings_trigger_down(pad_state(&shared).buttons, trigger);
    return settings_trigger_down(pad_state(&samples[0]).buttons, trigger) || settings_trigger_down(pad_state(&samples[1]).buttons, trigger);
}

static void gamepad_mapping_reset(void) {   /* main thread: every seat's taps and toggles */
    pthread_mutex_lock(&gamepadLock);
    memset(mappings, 0, sizeof mappings);
    pthread_mutex_unlock(&gamepadLock);
}

static void forget_seat(int seat) {      /* physical disconnect: discard the pad's pulses, keep other input sources */
    if (seat < 0) return;
    pthread_mutex_lock(&gamepadLock);
    if (twoPlayers) mappings[seat] = (PadMapping){0};
    pthread_mutex_unlock(&gamepadLock);
}

/* A stick axis (0 lx, 1 ly, 2 rx, 3 ry) through the worn stick's reach (gamepad_game.h), then the dead zone. */
static int32_t reach_axis(int axis, float value) { return stick_axis(gamepad_game_stick(axis, value)); }

static void merge_pad(RuntimeGamepadState *out, const RuntimeGamepadState *pad) {
    out->connected |= pad->connected;
    out->buttons |= pad->buttons;
    out->lx = stronger_axis(out->lx, pad->lx); out->ly = stronger_axis(out->ly, pad->ly);
    out->rx = stronger_axis(out->rx, pad->rx); out->ry = stronger_axis(out->ry, pad->ry);
}

static void merge_sample(PadSample *out, const PadSample *pad) {
    merge_pad(&out->native, &pad->native);
    if (pad->leftAt) { out->leftAt = pad->leftAt; out->lx = pad->lx; out->ly = pad->ly; }
    if (pad->rightAt) { out->rightAt = pad->rightAt; out->rx = pad->rx; out->ry = pad->ry; }
    if (pad->buttonsAt) { out->buttonsAt = pad->buttonsAt; out->rawButtons = pad->rawButtons; }
}

static PadSample combined_sample(const PadSample pads[3]) {
    PadSample combined = pads[0];
    merge_sample(&combined, &pads[1]);
    merge_sample(&combined, &pads[EXTRA_PADS]);
    return combined;
}

static PadSample sample_controller(GCController *controller) {
    GCExtendedGamepad *pad = controller.extendedGamepad;
    int byPos = face_by_position(controller);
    uint64_t padPhysical = gamepad_buttons(pad, byPos);
    float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
    float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
    PadSample s = {.native = {.connected = 1, .buttons = padPhysical,
        .lx = reach_axis(0, lx), .ly = reach_axis(1, ly), .rx = reach_axis(2, rx), .ry = reach_axis(3, ry)}};
    int btnWasActive = rawButtons.active;
    uint64_t rawBtnPhysical = 0;
    if (controller == rawButtonsController &&
        switch_buttons_get(&rawButtons, padPhysical, byPos, runtime_now_ns(), &rawBtnPhysical)) {
        s.buttonsAt = rawButtons.at;
        s.rawButtons = rawBtnPhysical;
        if (!btnWasActive) fprintf(stderr, "[totk-input] Switch buttons: native button events stopped; using live HID input\n");
    }
    int wasActive = rawLeft.active;
    if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &lx, &ly)) {
        s.leftAt = rawLeft.at;   /* the stick's reach first (#2417, gamepad_core.h rawLeftReach) */
        s.lx = reach_axis(0, gamepad_hid_reach(&rawLeftReach[0], lx)); s.ly = reach_axis(1, gamepad_hid_reach(&rawLeftReach[1], ly));
        if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
    }
    wasActive = rawRight.active;
    if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rx, &ry)) {
        s.rightAt = rawRight.at;
        s.rx = reach_axis(2, gamepad_hid_reach(&rawRightReach[0], rx)); s.ry = reach_axis(3, gamepad_hid_reach(&rawRightReach[1], ry));
        if (!wasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero; using live HID input\n");
    }
    return s;
}

static RuntimeGamepadState pad_state_at(const PadSample *s, uint64_t now) {
    RuntimeGamepadState out = s->native;
    if (switch_buttons_is_fresh(s->buttonsAt, now)) {
        out.buttons |= s->rawButtons;
    }
    if (s->leftAt && now >= s->leftAt && now - s->leftAt <= 250000000ULL) {
        out.lx = stronger_axis(out.lx, s->lx); out.ly = stronger_axis(out.ly, s->ly);
    }
    if (s->rightAt && now >= s->rightAt && now - s->rightAt <= 250000000ULL) {
        out.rx = stronger_axis(out.rx, s->rx); out.ry = stronger_axis(out.ry, s->ry);
    }
    return out;
}
static RuntimeGamepadState pad_state(const PadSample *s) { return pad_state_at(s, runtime_now_ns()); }

/* gamepadLock held. In single-player the physical inputs are combined before applying the layout,
   just as for one controller. In two-player mode each seat has its own edges, taps and toggles. */
static void map_buttons_at(PadMapping *map, const PadSample *source, uint64_t now) {
    if (map->buttonsAt && !switch_buttons_is_fresh(map->buttonsAt, now)) {
        uint64_t hidOnlyButtons = map->buttons & ~map->nativeButtons;
        uint64_t hidOnlyPhys = map->physicalPrev & ~map->nativePhysical;
        map->pressedEdges &= ~hidOnlyButtons;
        map->buttons = map->nativeButtons;
        map->physicalPrev &= ~hidOnlyPhys;
        map->buttonsAt = 0;
    }
    RuntimeGamepadState next = pad_state_at(source, now);
    uint64_t physical = next.buttons;
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
#elif defined(GAME_XC3)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static RuntimeGamepadState textPad;
static uint64_t textEdges;
static _Atomic int textCapture;       /* gamepadLock: 1 UI owns input, 2 wait for release, 0 game */
static BOOL started;
static _Atomic int settingsShortcutEnabled;
static int settingsShortcutDown, settingsShortcutPending;
/* The controller's way to the settings panel (user 2026-10-29): L3 and R3 pressed together by default, or one button the
   player picks in the key bindings (the touchpad, say), kept in controller-settings.txt. It opens or closes the panel as
   soon as it is all down; from there the game gets no controller input until everything is released. A picked button
   drives nothing in the game. (Until 2026-10-29: L2 + R2 + L3 held for a second, user 2026-10-27.) */
#define SETTINGS_CHORD ((1ull << 4) | (1ull << 5))
static _Atomic int settingsButton = CONTROLLER_SETTINGS_CHORD;   /* physical button (controller_map.h), -1 the chord, -2 none */
static inline int settings_trigger_down(uint64_t buttons, uint64_t trigger) { return trigger != 0 && (buttons & trigger) == trigger; }
static uint64_t settings_trigger(void) {
    int b = atomic_load(&settingsButton);
    return b >= 0 ? 1ull << b : b == CONTROLLER_SETTINGS_CHORD ? SETTINGS_CHORD : 0;
}
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static __weak GCController *rawLeftController, *rawRightController;
static SwitchLeftFallback rawLeft, rawRight;
/* The HID stick fallback's reach (gamepad_layout.h gamepad_hid_reach), X and Y of each stick: a Switch Pro Controller's sticks
   stop at about 0.68-0.83 of the 12-bit range, so without it the fallback gave 64-79 % of a full push (#2417, as
   shared/runtime/gamepad_core.h). Reset with the fallback. */
static GamepadHidReach rawLeftReach[2], rawRightReach[2];
static uint64_t gamepadRawLeftAt, gamepadRawRightAt;
static int32_t gamepadNativeLx, gamepadNativeLy, gamepadNativeRx, gamepadNativeRy;   /* the sticks as GameController reads them */
static void refresh_gamepads(void);

/* Called on the main run loop by the already-open Switch HID motion stream. */
void runtime_gamepad_switch_left(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawLeftController != controller) { rawLeft = (SwitchLeftFallback){0}; memset(rawLeftReach, 0, sizeof rawLeftReach); }
    rawLeftController = controller;
    switch_left_feed(&rawLeft, x, y, runtime_now_ns());
    refresh_gamepads();
}
void runtime_gamepad_switch_right(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawRightController != controller) { rawRight = (SwitchLeftFallback){0}; memset(rawRightReach, 0, sizeof rawRightReach); }
    rawRightController = controller;
    switch_left_feed(&rawRight, x, y, runtime_now_ns());
    refresh_gamepads();
}

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

/* Settings the keys change (6: controller type, 7: mouse mode), one word each in a file next to controls.txt
   (TOTK_CONTROLS; a run without it, such as a test, neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}
/* A setting both games share (user 2026-10-29: the FPS graph, "改成两个游戏共用"): the folder above the game's own, on the
   Mac Application Support/MacNativeGames next to TOTK/ and BotW/. Without such a folder (controls.txt has no parent
   folder) there is none and the default holds. */
static int shared_setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    if (!slash) return 0;
    const char *up = slash;
    while (up > controls && up[-1] != '/') up--;
    if (up <= controls) return 0;
    int n = snprintf(out, size, "%.*s%s", (int)(up - controls), controls, name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void file_write(const char *path, const char *text, const char *what) {   /* whole or not at all */
    char temp[4200];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s", text) >= 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], text[16384];
    if (!setting_path(name, path, sizeof path)) return;
    size_t n = strlen(word);
    snprintf(text, sizeof text, "%s%s", word, n && word[n - 1] == '\n' ? "" : "\n");
    file_write(path, text, what);
}

/* The same one-word files for the rest of the runtime: 1 with the file's text in word as written (the caller drops the
   blanks around the word), 0 when there is no such file or no settings folder (a run without TOTK_CONTROLS). */
int runtime_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    return setting_read(name, word, size, path, sizeof path);
}
/* ... and saves one, as controller-type.txt is saved (the settings panel's controller rows). */
void runtime_setting_save(const char *name, const char *word, const char *what) { setting_write(name, word, what); }
/* The same for a setting both games share (shared_setting_path). */
int runtime_shared_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    if (!shared_setting_path(name, path, sizeof path)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}
void runtime_shared_setting_save(const char *name, const char *word, const char *what) {
    char path[4096], text[64];
    if (!shared_setting_path(name, path, sizeof path)) return;
    snprintf(text, sizeof text, "%s\n", word);
    file_write(path, text, what);
}
/* ... or removes it: the default again (the settings panel's resets). */
void runtime_setting_remove(const char *name) {
    char path[4096];
    if (setting_path(name, path, sizeof path)) unlink(path);
}

/* The settings panel's key bindings (main thread, as refresh_gamepads): the layout in force, a new one (saved in the
   TOTK_CONTROLS file with only what differs from the default), or the default (the file removed). */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes) {
    memcpy(map, controllerMap, sizeof controllerMap); memcpy(modes, controllerModes, sizeof controllerModes);
}
static void controller_map_changed(void) {
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
#if defined(GAME_LM3)
    pthread_mutex_lock(&gamepadLock);
    screenshotHold = (ControllerHold){0};
    pthread_mutex_unlock(&gamepadLock);
#endif
    refresh_gamepads();
}
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes) {
    memcpy(controllerMap, map, sizeof controllerMap); memcpy(controllerModes, modes, sizeof controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS"); char text[8192];
    if (path && *path && controller_map_format(controllerMap, controllerModes, text, sizeof text) > 0) file_write(path, text, "controller layout");
    fprintf(stderr, "[totk-input] controller layout: changed in the settings panel\n");
}
void runtime_controller_map_reset(void) {
    controller_map_default(controllerMap, controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS");
    if (path && *path) unlink(path);
    fprintf(stderr, "[totk-input] controller layout: default (reset)\n");
}

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), in the Mac settings panel, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

static void save_controller_type(int type) { setting_write("controller-type.txt", gamepad_type_name(type), "controller type"); }

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    /* ZL / ZR: GameController counts a DualSense trigger as pressed from its first step of travel (value > 0, 1/255) and
       released at 0, with no chatter in between and nothing from a finger resting on it (measured over Bluetooth on macOS
       27.2, 2026-10-27), so a threshold of our own could only make the bow draw later. */
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

#if TARGET_OS_OSX
/* ---- Generic HID pads macOS will not hand to GameController ----

   GameController only adopts a fixed set of controller families, so a generic USB pad (a Switch-style clone, a DirectInput
   pad from a budget brand) is invisible to it: GCController.controllers stays empty and none of the code below ever runs.
   The HID stack still sees such a pad, and the kernel marks it, per device, with GameControllerSupportedHIDDevice = No.

   This backend opens exactly those devices - present and false, never absent - so a controller GameController already
   handles is not read twice, and feeds the same physical button bits and stick values as the GameController path. From
   there the player's layout file (controller_map.h) applies unchanged, so face buttons, modes and remapping work the same.

   Usages come from the pad's own descriptor, so nothing here is specific to one model: button usages 1-15, the hat switch,
   and the X/Y/Z/Rz axes. A pad whose buttons sit elsewhere simply leaves those bits unused. */
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static IOHIDManagerRef hidManager;
static IOHIDDeviceRef hidDevice;
static BOOL hidRefreshPending;
static unsigned char hidButtons[16];          /* usage 1..15, 1 = pressed */
static int hidHat = 8;                        /* 0 N, 1 NE, 2 E ... 7 NW; 8 centred */
static float hidX, hidY, hidZ, hidRz;         /* -1..1, 0 centred */

/* Axes and the hat are scaled from the element's own logical range (after PR #190): pads report 8-bit sticks (0..255),
   16-bit ones (0..65535 or -32768..32767) or a hat numbered from 1. A range the descriptor leaves empty counts as 0..255. */
static float hid_axis(IOHIDElementRef element, int v) {
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element);
    if (hi <= lo) { lo = 0; hi = 255; }
    float f = (float)(v - lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}
static int hid_hat(IOHIDElementRef element, int v) {   /* 8 positions (or 4, every other one); outside the range: centred */
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element), n = hi - lo + 1;
    if (v < lo || v > hi || (n != 8 && n != 4)) return 8;
    return (int)(v - lo) * (n == 4 ? 2 : 1);
}

/* The same physical bits gamepad_buttons() produces, so the layout file cannot tell the two sources apart. */
static void hid_pad_compute(void) {
    /* The usages are Switch-style: B at the bottom (1), A on the right (2), Y on the left (4), X at the top (5). Those are
       positions, so they go in as GameController's buttonA (bottom), buttonB (right), buttonX (left), buttonY (top) and
       are always taken by position, whatever the maker's name says. */
    uint64_t buttons = gamepad_face_positions(hidButtons[1], hidButtons[2], hidButtons[4], hidButtons[5], 1);
    if (hidButtons[14]) buttons |= 1ULL << 4;    /* l3 */
    if (hidButtons[15]) buttons |= 1ULL << 5;    /* r3 */
    if (hidButtons[7]) buttons |= 1ULL << 6;     /* l1 */
    if (hidButtons[8]) buttons |= 1ULL << 7;     /* r1 */
    if (hidButtons[9]) buttons |= 1ULL << 8;     /* l2 = ZL */
    if (hidButtons[10]) buttons |= 1ULL << 9;    /* r2 = ZR */
    if (hidButtons[12]) buttons |= 1ULL << 10;   /* menu = plus (start) */
    if (hidButtons[11]) buttons |= 1ULL << 11;   /* view = minus (select) */
    switch (hidHat) {
    case 0: buttons |= 1ULL << 13; break;
    case 1: buttons |= (1ULL << 13) | (1ULL << 14); break;
    case 2: buttons |= 1ULL << 14; break;
    case 3: buttons |= (1ULL << 14) | (1ULL << 15); break;
    case 4: buttons |= 1ULL << 15; break;
    case 5: buttons |= (1ULL << 15) | (1ULL << 12); break;
    case 6: buttons |= 1ULL << 12; break;
    case 7: buttons |= (1ULL << 12) | (1ULL << 13); break;
    default: break;
    }
    hidPad.present = 1;
    hidPad.buttons = buttons;
    hidPad.lx = stick_axis(hidX);
    hidPad.ly = stick_axis(-hidY);    /* HID Y grows downwards, the game's grows upwards */
    hidPad.rx = stick_axis(hidZ);
    hidPad.ry = stick_axis(-hidRz);
}

static void hid_value(void *context, IOReturn result, void *sender, IOHIDValueRef value) {
    (void)context; (void)result; (void)sender;
    IOHIDElementRef element = IOHIDValueGetElement(value);
    uint32_t page = IOHIDElementGetUsagePage(element), usage = IOHIDElementGetUsage(element);
    int v = (int)IOHIDValueGetIntegerValue(value);
    if (page == kHIDPage_Button && usage >= 1 && usage <= 15) {
        hidButtons[usage] = (unsigned char)(v != 0);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
        hidHat = hid_hat(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
        hidX = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
        hidY = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Z) {
        hidZ = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rz) {
        hidRz = hid_axis(element, v);
    } else {
        return;
    }
    hid_pad_compute();
    /* One report delivers a value per element: coalesce them into one refresh on the next run loop turn. */
    if (!hidRefreshPending) {
        hidRefreshPending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ hidRefreshPending = NO; refresh_gamepads(); });
    }
}

static void hid_pad_reset(void) {
    memset(hidButtons, 0, sizeof hidButtons);
    hidHat = 8;
    hidX = hidY = hidZ = hidRz = 0;
    hidPad = (HIDPadState){0};
}

static void hid_pad_detach(void) {
    if (!hidDevice) return;
    IOHIDDeviceUnscheduleFromRunLoop(hidDevice, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hidDevice, kIOHIDOptionsTypeNone);
    CFRelease(hidDevice);
    hidDevice = NULL;
    hid_pad_reset();
    fprintf(stderr, "[totk-input] HID gamepad disconnected\n");
    refresh_gamepads();
}

static void hid_pad_attach(IOHIDDeviceRef device) {
    if (hidDevice) return;
    /* Absent means GameController may well own it; only a definite No says the pad is unreachable otherwise. The flag also
       reads No on pads GameController does adopt (a Bluetooth Switch Pro Controller), so Nintendo, Sony and Microsoft
       devices are left to it. */
    CFTypeRef vendorId = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
    int vid = 0;
    if (vendorId && CFGetTypeID(vendorId) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)vendorId, kCFNumberIntType, &vid);
    if (vid == 0x057e || vid == 0x054c || vid == 0x045e) return;
    CFTypeRef supported = IOHIDDeviceGetProperty(device, CFSTR("GameControllerSupportedHIDDevice"));
    if (!supported || CFGetTypeID(supported) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)supported)) return;
    if (IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) != kIOReturnSuccess) return;

    hidDevice = (IOHIDDeviceRef)CFRetain(device);
    const char *name = NULL, *manufacturer = NULL;
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product && CFGetTypeID(product) == CFStringGetTypeID()) {
        name = [(__bridge NSString *)product UTF8String];
    }
    CFTypeRef vendor = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDManufacturerKey));
    if (vendor && CFGetTypeID(vendor) == CFStringGetTypeID()) {
        manufacturer = [(__bridge NSString *)vendor UTF8String];
    }
    hid_pad_reset();
    IOHIDDeviceRegisterInputValueCallback(device, hid_value, NULL);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    hidPad.present = 1;
    fprintf(stderr, "[totk-input] HID gamepad connected: %s (%s)\n", name ? name : "unknown", manufacturer ? manufacturer : "unknown");
    refresh_gamepads();
}

static void hid_matched(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)sender;
    if (result == kIOReturnSuccess) hid_pad_attach(device);
}

static void hid_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)result; (void)sender;
    if (hidDevice && CFEqual(hidDevice, device)) hid_pad_detach();
}

static void hid_pad_start(void) {
    if (hidManager) return;
    hid_pad_reset();
    hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hidManager) return;
    NSArray *matches = @[
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_GamePad) },
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Joystick) },
    ];
    IOHIDManagerSetDeviceMatchingMultiple(hidManager, (__bridge CFArrayRef)matches);
    IOHIDManagerRegisterDeviceMatchingCallback(hidManager, hid_matched, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(hidManager, hid_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDManagerOpen(hidManager, kIOHIDOptionsTypeNone);
}

#else
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static void hid_pad_start(void) {}
#endif

/* ---- Mouse mode (Mac, the settings panel; in mouse.txt) ----
   The window (runtime/frontend.m) holds the pointer while mouse mode is on and the window has the keyboard, and sends
   the mouse's buttons and movement here. Buttons go to the keyboard and mouse layout (runtime/input.c, keyboard_map.h:
   left attack, right draw the bow with left to shoot, middle lock on), which the settings panel's key bindings change;
   they are also physical buttons 17-21 of the controller layout, for mouse lines in controls.txt. Movement goes to
   runtime/mouse_look.h, ticked every 10 ms by a timer while mouse mode is on: the right stick (the stronger of it and a
   controller's) and, unless TOTK_MOUSE_GYRO=0 or the game has no six-axis device (TOTK_GYRO=0), the gyro, which the
   mouse then has to itself (runtime_motion_mouse). Settings: TOTK_MOUSE_SENSITIVITY 1-100 (50; else the settings
   panel's, in mouse-sensitivity.txt), TOTK_MOUSE_INVERT_Y=1,
   TOTK_MOUSE_COUNTERWEIGHT, TOTK_MOUSE_DECAY, TOTK_MOUSE_MIN_DECAY 0-100 (20, 18, 6). */
static _Atomic int mouseMode;
static unsigned mouseButtons;                  /* main thread; bit i = mouse button i (0 left, 1 right, 2 middle, 3, 4) */
static MouseLook mouseLook;                    /* gamepadLock */
static MouseLookSettings mouseSettings;        /* gamepadLock */
static int32_t mouseRX, mouseRY;               /* gamepadLock; the stick shown by the last tick */
static int mouseGyro;                          /* the mouse feeds the gyro in this mouse mode */
static dispatch_source_t mouseTimer;
static int mouseTicksByHand;                   /* tests/mouse/probe.m drives mouse_tick itself */
static void (*mouseHook)(void);                /* the window: mouse mode changed */

static void mouse_tick(void) {
    double gyro[3], acc[3]; int32_t rx, ry;
    pthread_mutex_lock(&gamepadLock);
#ifndef GAME_BOTW
    /* L held (keys or controller): the ability wheel is open and the mouse points at an ability (mouse_look.h) */
    mouse_look_point(&mouseLook, (int)(((runtime_keyboard_buttons() | gamepadState.buttons) >> 6) & 1));
#endif
    mouse_look_tick(&mouseLook, &mouseSettings, &rx, &ry, gyro, acc);
    mouseRX = rx; mouseRY = ry;
    int feed = mouseGyro;
    pthread_mutex_unlock(&gamepadLock);
    if (feed) runtime_motion_feed_mouse(acc, gyro, runtime_now_ns());
}

/* The settings panel's sensitivity row (key 1, runtime/settings_panel.h): TOTK_MOUSE_SENSITIVITY decides when set (the
   row greyed out), else mouse-sensitivity.txt, else 50. A pick is saved and applies at once, also in the middle of a turn. */
static _Atomic int mouseSensitivity;           /* 0: mouse-sensitivity.txt not read yet */
int runtime_mouse_sensitivity_locked(void) { return getenv("TOTK_MOUSE_SENSITIVITY") != NULL; }
int runtime_mouse_sensitivity(void) {
    if (runtime_mouse_sensitivity_locked()) return mouse_look_setting(getenv("TOTK_MOUSE_SENSITIVITY"), 1, 100, 50);
    int s = atomic_load(&mouseSensitivity);
    if (s) return s;
    char path[4096], word[16] = {0};
    s = 50;
    if (setting_read("mouse-sensitivity.txt", word, sizeof word, path, sizeof path)) {
        size_t n = strlen(word);
        while (n && (word[n - 1] == '\n' || word[n - 1] == '\r' || word[n - 1] == ' ' || word[n - 1] == '\t')) word[--n] = 0;
        s = mouse_look_setting(word, 1, 100, 0);
        if (!s) { fprintf(stderr, "[totk-input] %s: not a number from 1 to 100; sensitivity 50\n", path); s = 50; }
    }
    int none = 0;
    atomic_compare_exchange_strong(&mouseSensitivity, &none, s);
    return atomic_load(&mouseSensitivity);
}
void runtime_mouse_sensitivity_set(int sensitivity) {
    if (runtime_mouse_sensitivity_locked() || sensitivity < 1 || sensitivity > 100) return;
    atomic_store(&mouseSensitivity, sensitivity);
    char word[8];
    snprintf(word, sizeof word, "%d", sensitivity);
    setting_write("mouse-sensitivity.txt", word, "mouse sensitivity");
    pthread_mutex_lock(&gamepadLock);
    mouseSettings.sensitivity = sensitivity;
    pthread_mutex_unlock(&gamepadLock);
    fprintf(stderr, "[totk-input] mouse sensitivity %d (settings)\n", sensitivity);
}

static void mouse_apply(int on) {   /* start or stop the ticks and the gyro takeover */
    if (on) {
        const char *g = getenv("TOTK_MOUSE_GYRO");
        MouseLookSettings settings = mouse_look_settings(NULL, getenv("TOTK_MOUSE_INVERT_Y"),
                                                         getenv("TOTK_MOUSE_COUNTERWEIGHT"), getenv("TOTK_MOUSE_DECAY"), getenv("TOTK_MOUSE_MIN_DECAY"));
        settings.sensitivity = runtime_mouse_sensitivity();
        int gyro = runtime_gyro_enabled() && !(g && !strcmp(g, "0"));
        pthread_mutex_lock(&gamepadLock);
        mouseSettings = settings; mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = gyro;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(gyro);
        fprintf(stderr, "[totk-input] mouse mode on: sensitivity %d%s, counterweight %d, decay %d, minimum decay %d, gyro %s\n",
                settings.sensitivity, settings.invert_y ? " (Y inverted)" : "", settings.counterweight, settings.decay, settings.min_decay,
                gyro ? "from the mouse" : "not from the mouse");
        if (!mouseTicksByHand && !mouseTimer) {
            mouseTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_queue_create("totk.mouse", DISPATCH_QUEUE_SERIAL));
            dispatch_source_set_timer(mouseTimer, dispatch_time(DISPATCH_TIME_NOW, MOUSE_LOOK_TICK_NS), MOUSE_LOOK_TICK_NS, 1000000);
            dispatch_source_set_event_handler(mouseTimer, ^{ mouse_tick(); });
            dispatch_resume(mouseTimer);
        }
    } else {
        if (mouseTimer) { dispatch_source_cancel(mouseTimer); mouseTimer = nil; }
        pthread_mutex_lock(&gamepadLock);
        mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = 0;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(0);
        fprintf(stderr, "[totk-input] mouse mode off\n");
    }
    if (mouseHook) dispatch_async(dispatch_get_main_queue(), ^{ mouseHook(); });
}

static void load_mouse_mode(void) {
    char path[4096], word[16] = {0};
    if (!setting_read("mouse.txt", word, sizeof word, path, sizeof path)) return;
    int on = !strcmp(word, "on\n") || !strcmp(word, "on");
    if (!on && strcmp(word, "off\n") && strcmp(word, "off")) fprintf(stderr, "[totk-input] %s: not on or off; mouse mode off\n", path);
    if (on != atomic_load(&mouseMode)) { atomic_store(&mouseMode, on); mouse_apply(on); }
}

int runtime_mouse_enabled(void) { return atomic_load(&mouseMode); }
void runtime_mouse_set_hook(void (*hook)(void)) { mouseHook = hook; }

/* The settings panel's button (key bindings): -1 the L3 + R3 chord, -2 none ("none"), else the physical button, saved in
   controller-settings.txt by its controls.txt name; -1 removes the file. */
static void load_settings_button(void) {
    char path[4096], word[32] = {0};
    if (!setting_read("controller-settings.txt", word, sizeof word, path, sizeof path)) return;
    word[strcspn(word, " \t\r\n")] = 0;
    if (!strcasecmp(word, "none")) {
        atomic_store(&settingsButton, CONTROLLER_SETTINGS_NONE);
        fprintf(stderr, "[totk-input] settings panel button: none (%s)\n", path);
        return;
    }
    for (int i = 0; i <= CONTROLLER_SWITCH_BUTTONS; i++)   /* the controller's buttons and the touchpad, not the mouse's */
        if (!strcasecmp(word, controller_physical_names[i])) {
            atomic_store(&settingsButton, i);
            fprintf(stderr, "[totk-input] settings panel button: %s (%s)\n", controller_physical_names[i], path);
            return;
        }
    fprintf(stderr, "[totk-input] %s: not a controller button; the settings panel stays on L3 + R3\n", path);
}
int runtime_gamepad_settings_button(void) { return atomic_load(&settingsButton); }
void runtime_gamepad_settings_button_set(int physical) {
    if (physical > CONTROLLER_SWITCH_BUTTONS) return;
    if (physical < CONTROLLER_SETTINGS_NONE) physical = CONTROLLER_SETTINGS_CHORD;
    atomic_store(&settingsButton, physical);
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());
    pthread_mutex_unlock(&gamepadLock);
    if (physical == CONTROLLER_SETTINGS_CHORD) runtime_setting_remove("controller-settings.txt");
    else setting_write("controller-settings.txt", physical == CONTROLLER_SETTINGS_NONE ? "none" : controller_physical_names[physical], "settings panel button");
    fprintf(stderr, "[totk-input] settings panel button: %s\n", physical == CONTROLLER_SETTINGS_NONE ? "none" : physical == CONTROLLER_SETTINGS_CHORD ? "L3 + R3" : controller_physical_names[physical]);
    refresh_gamepads();
}

/* The settings panel (key 1, frontend.m). */
int runtime_mouse_set(int on) {
    on = !!on;
    if (on == atomic_load(&mouseMode)) return on;
    atomic_store(&mouseMode, on);
    setting_write("mouse.txt", on ? "on" : "off", "mouse mode");
    if (!on) dispatch_async(dispatch_get_main_queue(), ^{ runtime_mouse_release(); });
    mouse_apply(on);
    return on;
}

void runtime_mouse_move(double dx, double dy) {   /* the window, while it holds the pointer */
    if (!atomic_load(&mouseMode)) return;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_move(&mouseLook, dx, dy, &mouseSettings);
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_mouse_button(int button, int down) {   /* main thread */
    if (button < 0 || button >= CONTROLLER_MOUSE_BUTTONS || (down && !atomic_load(&mouseMode))) return;
    unsigned bit = 1u << button, next = down ? mouseButtons | bit : mouseButtons & ~bit;
    if (next == mouseButtons) return;
    mouseButtons = next;
    runtime_input_mouse(button, down);
    refresh_gamepads();
}

void runtime_mouse_release(void) {   /* main thread: the window let the pointer go (focus lost, text entry, mouse mode off) */
    pthread_mutex_lock(&gamepadLock);
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
    if (mouseButtons) {
        for (int i = 0; i < CONTROLLER_MOUSE_BUTTONS; i++) if (mouseButtons >> i & 1) runtime_input_mouse(i, 0);
        mouseButtons = 0; refresh_gamepads();
    }
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = (uint64_t)mouseButtons << CONTROLLER_MOUSE_FIRST;
    phone_merge(0, &next, &physical);
    int32_t nativeLx = 0, nativeLy = 0, nativeRx = 0, nativeRy = 0;
    uint64_t rawAt = 0, rawRightAt = 0;
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
        nativeLx = stronger_axis(nativeLx, stick_axis(lx));
        nativeLy = stronger_axis(nativeLy, stick_axis(ly));
        int wasActive = rawLeft.active;
        float rawX, rawY;
        if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &rawX, &rawY)) {
            lx = gamepad_hid_reach(&rawLeftReach[0], rawX); ly = gamepad_hid_reach(&rawLeftReach[1], rawY);   /* the stick's reach (#2417) */
            rawAt = rawLeft.at;
            if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
        }
        next.lx = stronger_axis(next.lx, stick_axis(lx));
        next.ly = stronger_axis(next.ly, stick_axis(ly));
        float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
        nativeRx = stronger_axis(nativeRx, stick_axis(rx));
        nativeRy = stronger_axis(nativeRy, stick_axis(ry));
        int rightWasActive = rawRight.active;
        float rawRX, rawRY;
        if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rawRX, &rawRY)) {
            rx = gamepad_hid_reach(&rawRightReach[0], rawRX); ry = gamepad_hid_reach(&rawRightReach[1], rawRY);
            rawRightAt = rawRight.at;
            if (!rightWasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero; using live HID input\n");
        }
        next.rx = stronger_axis(next.rx, stick_axis(rx));
        next.ry = stronger_axis(next.ry, stick_axis(ry));
    }
    if (hidPad.present) {
        next.connected = 1;
        physical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
    }
#elif defined(GAME_PSV)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);

/* The player's button layout (controller_map.h): PSV_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("PSV_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[psv-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[psv-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[psv-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
}

static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

/* Settings the keys change (6: controller type, 7: mouse mode), one word each in a file next to controls.txt
   (TOTK_CONTROLS; a run without it, such as a test, neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], temp[4200];
    if (!setting_path(name, path, sizeof path)) return;
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s\n", word) > 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), key 6 on the Mac, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

static void save_controller_type(int type) { setting_write("controller-type.txt", gamepad_type_name(type), "controller type"); }

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

#if TARGET_OS_OSX
/* ---- Generic HID pads macOS will not hand to GameController ----

   GameController only adopts a fixed set of controller families, so a generic USB pad (a Switch-style clone, a DirectInput
   pad from a budget brand) is invisible to it: GCController.controllers stays empty and none of the code below ever runs.
   The HID stack still sees such a pad, and the kernel marks it, per device, with GameControllerSupportedHIDDevice = No.

   This backend opens exactly those devices - present and false, never absent - so a controller GameController already
   handles is not read twice, and feeds the same physical button bits and stick values as the GameController path. From
   there the player's layout file (controller_map.h) applies unchanged, so face buttons, modes and remapping work the same.

   Usages come from the pad's own descriptor: button usages 1-15 (in the order gamepad_hid_order picks from the pad's
   name), the hat switch, and the X/Y axes with Z/Rz for the right stick, or Rx/Ry when the pad has those and no Z/Rz (a
   Switch Pro Controller's simple report). A pad whose buttons sit elsewhere simply leaves those bits unused. */
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static IOHIDManagerRef hidManager;
static IOHIDDeviceRef hidDevice;
static BOOL hidRefreshPending;
static unsigned char hidButtons[16];          /* usage 1..15, 1 = pressed */
static int hidHat = 8;                        /* 0 N, 1 NE, 2 E ... 7 NW; 8 centred */
static float hidX, hidY, hidZ, hidRz;         /* -1..1, 0 centred */
static int hidOrder;                          /* gamepad_hid_order of the attached pad */
static int hidRightRxRy;                      /* its right stick is Rx/Ry */
static GamepadHidReach hidReach[4];           /* X, Y, right X, right Y; used in the Switch Pro order */
static float hidReachLogged[4][2];

/* Axes and the hat are scaled from the element's own logical range (after PR #190): pads report 8-bit sticks (0..255),
   16-bit ones (0..65535 or -32768..32767) or a hat numbered from 1. A range the descriptor leaves empty counts as 0..255. */
static float hid_axis(IOHIDElementRef element, int v) {
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element);
    if (hi <= lo) { lo = 0; hi = 255; }
    float f = (float)(v - lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}
static int hid_hat(IOHIDElementRef element, int v) {   /* 8 positions (or 4, every other one); outside the range: centred */
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element), n = hi - lo + 1;
    if (v < lo || v > hi || (n != 8 && n != 4)) return 8;
    return (int)(v - lo) * (n == 4 ? 2 : 1);
}

/* The same physical bits gamepad_buttons() produces, so the layout file cannot tell the two sources apart. */
/* The furthest each stick direction has reached, in the log whenever one grew by 0.05 (Switch Pro order only). */
static void hid_reach_note(void) {
    int grown = 0;
    for (int a = 0; a < 4; a++)
        if (hidReach[a].neg >= hidReachLogged[a][0] + 0.05f || hidReach[a].pos >= hidReachLogged[a][1] + 0.05f) grown = 1;
    if (!grown) return;
    for (int a = 0; a < 4; a++) { hidReachLogged[a][0] = hidReach[a].neg; hidReachLogged[a][1] = hidReach[a].pos; }
    fprintf(stderr, "[totk-input] HID stick reach: left -%.2f/+%.2f, -%.2f/+%.2f; right -%.2f/+%.2f, -%.2f/+%.2f (1 = the HID range's end)\n",
            hidReach[0].neg, hidReach[0].pos, hidReach[1].neg, hidReach[1].pos, hidReach[2].neg, hidReach[2].pos, hidReach[3].neg, hidReach[3].pos);
}

static void hid_pad_compute(void) {
    /* The face buttons are Switch-style positions (B bottom, A right, Y left, X top), so they go in as GameController's
       buttonA (bottom), buttonB (right), buttonX (left), buttonY (top) and are always taken by position, whatever the
       maker's name says; which usage is which comes from gamepad_hid_order. */
    uint64_t buttons = gamepad_hid_buttons(hidButtons, hidOrder);
    switch (hidHat) {
    case 0: buttons |= 1ULL << 13; break;
    case 1: buttons |= (1ULL << 13) | (1ULL << 14); break;
    case 2: buttons |= 1ULL << 14; break;
    case 3: buttons |= (1ULL << 14) | (1ULL << 15); break;
    case 4: buttons |= 1ULL << 15; break;
    case 5: buttons |= (1ULL << 15) | (1ULL << 12); break;
    case 6: buttons |= 1ULL << 12; break;
    case 7: buttons |= (1ULL << 12) | (1ULL << 13); break;
    default: break;
    }
    float lx = hidX, ly = hidY, rx = hidZ, ry = hidRz;
    if (hidOrder == GAMEPAD_HID_SWITCH_PRO) {   /* sticks that stop short of the HID range (gamepad_hid_reach) */
        lx = gamepad_hid_reach(&hidReach[0], lx); ly = gamepad_hid_reach(&hidReach[1], ly);
        rx = gamepad_hid_reach(&hidReach[2], rx); ry = gamepad_hid_reach(&hidReach[3], ry);
        hid_reach_note();
    }
    hidPad.present = 1;
    hidPad.buttons = buttons;
    hidPad.lx = stick_axis(lx);
    hidPad.ly = stick_axis(-ly);    /* HID Y grows downwards, the game's grows upwards */
    hidPad.rx = stick_axis(rx);
    hidPad.ry = stick_axis(-ry);
}

static void hid_value(void *context, IOReturn result, void *sender, IOHIDValueRef value) {
    (void)context; (void)result; (void)sender;
    IOHIDElementRef element = IOHIDValueGetElement(value);
    uint32_t page = IOHIDElementGetUsagePage(element), usage = IOHIDElementGetUsage(element);
    int v = (int)IOHIDValueGetIntegerValue(value);
    if (page == kHIDPage_Button && usage >= 1 && usage <= 15) {
        hidButtons[usage] = (unsigned char)(v != 0);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
        hidHat = hid_hat(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
        hidX = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
        hidY = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Z) {
        hidZ = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rz) {
        hidRz = hid_axis(element, v);
    } else if (hidRightRxRy && page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rx) {
        hidZ = hid_axis(element, v);
    } else if (hidRightRxRy && page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Ry) {
        hidRz = hid_axis(element, v);
    } else {
        return;
    }
    hid_pad_compute();
    /* One report delivers a value per element: coalesce them into one refresh on the next run loop turn. */
    if (!hidRefreshPending) {
        hidRefreshPending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ hidRefreshPending = NO; refresh_gamepads(); });
    }
}

static void hid_pad_reset(void) {
    memset(hidButtons, 0, sizeof hidButtons);
    hidHat = 8;
    hidX = hidY = hidZ = hidRz = 0;
    memset(hidReach, 0, sizeof hidReach);
    memset(hidReachLogged, 0, sizeof hidReachLogged);
    hidPad = (HIDPadState){0};
}

/* 1: the pad's right stick is Rx/Ry (it has both and neither Z nor Rz). */
static int hid_right_rx_ry(IOHIDDeviceRef device) {
    CFArrayRef elements = IOHIDDeviceCopyMatchingElements(device, NULL, kIOHIDOptionsTypeNone);
    if (!elements) return 0;
    int rx = 0, ry = 0, z = 0;
    for (CFIndex i = 0; i < CFArrayGetCount(elements); i++) {
        IOHIDElementRef e = (IOHIDElementRef)CFArrayGetValueAtIndex(elements, i);
        if (IOHIDElementGetUsagePage(e) != kHIDPage_GenericDesktop) continue;
        uint32_t u = IOHIDElementGetUsage(e);
        rx |= u == kHIDUsage_GD_Rx; ry |= u == kHIDUsage_GD_Ry; z |= u == kHIDUsage_GD_Z || u == kHIDUsage_GD_Rz;
    }
    CFRelease(elements);
    return rx && ry && !z;
}

static void hid_pad_detach(void) {
    if (!hidDevice) return;
    IOHIDDeviceUnscheduleFromRunLoop(hidDevice, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hidDevice, kIOHIDOptionsTypeNone);
    CFRelease(hidDevice);
    hidDevice = NULL;
    hid_pad_reset();
    fprintf(stderr, "[totk-input] HID gamepad disconnected\n");
    refresh_gamepads();
}

/* Why a pad was not taken: HID_LEFT for good (GameController's, or another pad is in use), HID_NOT_READY may change
   (Q127: a PowerA that reconnected while Smash ran was never taken again and the log said nothing, because every early
   return here was silent; the GameController flag read No at once, so the reason is named now instead of guessed). */
enum { HID_TAKEN, HID_LEFT, HID_NOT_READY };
static int hid_pad_attach(IOHIDDeviceRef device, char *why, size_t n) {
    if (hidDevice) { snprintf(why, n, "another HID gamepad is in use"); return HID_LEFT; }
    /* Absent means GameController may well own it; only a definite No says the pad is unreachable otherwise. The flag also
       reads No on pads GameController does adopt (a Bluetooth Switch Pro Controller), so Nintendo, Sony and Microsoft
       devices are left to it. */
    CFTypeRef vendorId = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
    int vid = 0;
    if (vendorId && CFGetTypeID(vendorId) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)vendorId, kCFNumberIntType, &vid);
    if (vid == 0x057e || vid == 0x054c || vid == 0x045e) { snprintf(why, n, "vendor 0x%04x is left to GameController", vid); return HID_LEFT; }
    CFTypeRef supported = IOHIDDeviceGetProperty(device, CFSTR("GameControllerSupportedHIDDevice"));
    if (!supported) { snprintf(why, n, "GameControllerSupportedHIDDevice not set"); return HID_NOT_READY; }
    if (CFGetTypeID(supported) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)supported)) {
        snprintf(why, n, "GameController takes it"); return HID_LEFT;
    }
    IOReturn opened = IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone);
    if (opened != kIOReturnSuccess) { snprintf(why, n, "IOHIDDeviceOpen 0x%08x", opened); return HID_NOT_READY; }

    hidDevice = (IOHIDDeviceRef)CFRetain(device);
    const char *name = NULL, *manufacturer = NULL;
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product && CFGetTypeID(product) == CFStringGetTypeID()) {
        name = [(__bridge NSString *)product UTF8String];
    }
    CFTypeRef vendor = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDManufacturerKey));
    if (vendor && CFGetTypeID(vendor) == CFStringGetTypeID()) {
        manufacturer = [(__bridge NSString *)vendor UTF8String];
    }
    hid_pad_reset();
    hidOrder = gamepad_hid_order(name);
    hidRightRxRy = hid_right_rx_ry(device);
    IOHIDDeviceRegisterInputValueCallback(device, hid_value, NULL);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    hidPad.present = 1;
    fprintf(stderr, "[totk-input] HID gamepad connected: %s (%s)\n", name ? name : "unknown", manufacturer ? manufacturer : "unknown");
    fprintf(stderr, "[totk-input] HID gamepad buttons in the %s order, right stick %s", hidOrder == GAMEPAD_HID_SWITCH_PRO ?
            "Switch Pro Controller" : "generic", hidRightRxRy ? "Rx/Ry" : "Z/Rz");
    if (hidOrder == GAMEPAD_HID_SWITCH_PRO) fprintf(stderr, ", sticks scaled to their reach, full at %.0f%%", GAMEPAD_HID_FULL_AT * 100);
    fprintf(stderr, "\n");
    refresh_gamepads();
    return HID_TAKEN;
}

/* Offers a pad that appeared: one not ready yet is tried again after 0.25, 0.5, 1, 2 and 4 s, then given up; the log
   names the reason at the first try and at the last. */
enum { HID_TRIES = 6 };
static void hid_pad_offer(IOHIDDeviceRef device, int attempt) {
    char why[128] = "";
    int taken = hid_pad_attach(device, why, sizeof why);
    if (taken == HID_TAKEN) { if (attempt) fprintf(stderr, "[totk-input] HID gamepad taken at try %d\n", attempt + 1); return; }
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    const char *name = product && CFGetTypeID(product) == CFStringGetTypeID() ? [(__bridge NSString *)product UTF8String] : "unknown";
    if (taken == HID_LEFT) { fprintf(stderr, "[totk-input] HID gamepad not taken: %s: %s\n", name, why); return; }
    if (attempt + 1 >= HID_TRIES) { fprintf(stderr, "[totk-input] HID gamepad not taken: %s: %s (gave up after %d tries)\n", name, why, HID_TRIES); return; }
    if (!attempt) fprintf(stderr, "[totk-input] HID gamepad not ready: %s: %s; trying again\n", name, why);
    CFRetain(device);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.25 * (1 << attempt) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        hid_pad_offer(device, attempt + 1);
        CFRelease(device);
    });
}

static void hid_matched(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)sender;
    if (result != kIOReturnSuccess) fprintf(stderr, "[totk-input] HID gamepad matched with result 0x%08x\n", result);
    hid_pad_offer(device, 0);
}

static void hid_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)result; (void)sender;
    if (hidDevice && CFEqual(hidDevice, device)) hid_pad_detach();
}

static void hid_pad_start(void) {
    if (hidManager) return;
    hid_pad_reset();
    hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hidManager) return;
    NSArray *matches = @[
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_GamePad) },
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Joystick) },
    ];
    IOHIDManagerSetDeviceMatchingMultiple(hidManager, (__bridge CFArrayRef)matches);
    IOHIDManagerRegisterDeviceMatchingCallback(hidManager, hid_matched, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(hidManager, hid_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDManagerOpen(hidManager, kIOHIDOptionsTypeNone);
}

#else
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static void hid_pad_start(void) {}
#endif

/* ---- Mouse mode (Mac, key 7; in mouse.txt) ----
   The window (runtime/frontend.m) holds the pointer while mouse mode is on and the window has the keyboard, and sends
   the mouse's buttons and movement here. Buttons are physical buttons 17-21 of the controller layout (controller_map.h:
   left attack, right draw the bow with left to shoot, middle target), so controls.txt can change them. Movement goes to
   runtime/mouse_look.h, ticked every 10 ms by a timer while mouse mode is on: the right stick (the stronger of it and a
   controller's) and, unless TOTK_MOUSE_GYRO=0 or the game has no six-axis device (TOTK_GYRO=0), the gyro, which the
   mouse then has to itself (runtime_motion_mouse). Settings: TOTK_MOUSE_SENSITIVITY 1-100 (50), TOTK_MOUSE_INVERT_Y=1,
   TOTK_MOUSE_COUNTERWEIGHT, TOTK_MOUSE_DECAY, TOTK_MOUSE_MIN_DECAY 0-100 (20, 18, 6). */
static _Atomic int mouseMode;
static unsigned mouseButtons;                  /* main thread; bit i = mouse button i (0 left, 1 right, 2 middle, 3, 4) */
static MouseLook mouseLook;                    /* gamepadLock */
static MouseLookSettings mouseSettings;        /* gamepadLock */
static int32_t mouseRX, mouseRY;               /* gamepadLock; the stick shown by the last tick */
static int mouseGyro;                          /* the mouse feeds the gyro in this mouse mode */
static dispatch_source_t mouseTimer;
static int mouseTicksByHand;                   /* tests/mouse/probe.m drives mouse_tick itself */
static void (*mouseHook)(void);                /* the window: mouse mode changed */

static void mouse_tick(void) {
    double gyro[3], acc[3]; int32_t rx, ry;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_tick(&mouseLook, &mouseSettings, &rx, &ry, gyro, acc);
    mouseRX = rx; mouseRY = ry;
    int feed = mouseGyro;
    pthread_mutex_unlock(&gamepadLock);
    if (feed) runtime_motion_feed_mouse(acc, gyro, runtime_now_ns());
}

static void mouse_apply(int on) {   /* start or stop the ticks and the gyro takeover */
    if (on) {
        const char *g = getenv("TOTK_MOUSE_GYRO");
        MouseLookSettings settings = mouse_look_settings(getenv("TOTK_MOUSE_SENSITIVITY"), getenv("TOTK_MOUSE_INVERT_Y"),
                                                         getenv("TOTK_MOUSE_COUNTERWEIGHT"), getenv("TOTK_MOUSE_DECAY"), getenv("TOTK_MOUSE_MIN_DECAY"));
        int gyro = runtime_gyro_enabled() && !(g && !strcmp(g, "0"));
        pthread_mutex_lock(&gamepadLock);
        mouseSettings = settings; mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = gyro;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(gyro);
        fprintf(stderr, "[totk-input] mouse mode on: sensitivity %d%s, counterweight %d, decay %d, minimum decay %d, gyro %s\n",
                settings.sensitivity, settings.invert_y ? " (Y inverted)" : "", settings.counterweight, settings.decay, settings.min_decay,
                gyro ? "from the mouse" : "not from the mouse");
        if (!mouseTicksByHand && !mouseTimer) {
            mouseTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_queue_create("totk.mouse", DISPATCH_QUEUE_SERIAL));
            dispatch_source_set_timer(mouseTimer, dispatch_time(DISPATCH_TIME_NOW, MOUSE_LOOK_TICK_NS), MOUSE_LOOK_TICK_NS, 1000000);
            dispatch_source_set_event_handler(mouseTimer, ^{ mouse_tick(); });
            dispatch_resume(mouseTimer);
        }
    } else {
        if (mouseTimer) { dispatch_source_cancel(mouseTimer); mouseTimer = nil; }
        pthread_mutex_lock(&gamepadLock);
        mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = 0;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(0);
        fprintf(stderr, "[totk-input] mouse mode off\n");
    }
    if (mouseHook) dispatch_async(dispatch_get_main_queue(), ^{ mouseHook(); });
}

static void load_mouse_mode(void) {
    char path[4096], word[16] = {0};
    if (!setting_read("mouse.txt", word, sizeof word, path, sizeof path)) return;
    int on = !strcmp(word, "on\n") || !strcmp(word, "on");
    if (!on && strcmp(word, "off\n") && strcmp(word, "off")) fprintf(stderr, "[totk-input] %s: not on or off; mouse mode off\n", path);
    if (on != atomic_load(&mouseMode)) { atomic_store(&mouseMode, on); mouse_apply(on); }
}

int runtime_mouse_enabled(void) { return atomic_load(&mouseMode); }
void runtime_mouse_set_hook(void (*hook)(void)) { mouseHook = hook; }

/* Key 7 (runtime/input.c). */
int runtime_mouse_toggle(void) {
    int on = !atomic_load(&mouseMode);
    atomic_store(&mouseMode, on);
    setting_write("mouse.txt", on ? "on" : "off", "mouse mode");
    if (!on) dispatch_async(dispatch_get_main_queue(), ^{ runtime_mouse_release(); });
    mouse_apply(on);
    return on;
}

void runtime_mouse_move(double dx, double dy) {   /* the window, while it holds the pointer */
    if (!atomic_load(&mouseMode)) return;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_move(&mouseLook, dx, dy, &mouseSettings);
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_mouse_button(int button, int down) {   /* main thread */
    if (button < 0 || button >= CONTROLLER_MOUSE_BUTTONS || (down && !atomic_load(&mouseMode))) return;
    unsigned bit = 1u << button, next = down ? mouseButtons | bit : mouseButtons & ~bit;
    if (next == mouseButtons) return;
    mouseButtons = next;
    refresh_gamepads();
}

void runtime_mouse_release(void) {   /* main thread: the window let the pointer go (focus lost, text entry, mouse mode off) */
    pthread_mutex_lock(&gamepadLock);
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
    if (mouseButtons) { mouseButtons = 0; refresh_gamepads(); }
}

#if TARGET_OS_OSX
/* macOS counts the keyboard and the mouse as the user's activity, not a game controller: a player using only the
   controller got the screen saver in the middle of a fight (Q128, 28.10.; pmset listed no display-sleep assertion from
   the game). While the controller's state keeps changing, the game holds a PreventUserIdleDisplaySleep assertion; it is
   let go once the controller has been still for the Mac's own screen saver time (System Settings, read from
   com.apple.screensaver idleTime of this host; 300 s when none is set), so the screen saver then comes as it would after
   the last key press, and a Mac left alone still sleeps. A stick resting in its dead zone reads 0 and changes nothing. */
enum { AWAKE_DEFAULT_IDLE_S = 300, AWAKE_CHECK_S = 15 };
static _Atomic uint64_t awakeLastInput;   /* ns */
static _Atomic int awakeWanted;           /* set by the first input, cleared when the assertion is let go */
static IOPMAssertionID awakeAssertion;    /* main queue */
static int awakeHeld;                     /* main queue */
static int awakeIdleS;                    /* main queue: the screen saver time read when the assertion was taken */
static int awake_screen_saver_s(void) {
    CFPropertyListRef v = CFPreferencesCopyValue(CFSTR("idleTime"), CFSTR("com.apple.screensaver"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    int s = 0;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &s);
    if (v) CFRelease(v);
    return s > 0 ? s : AWAKE_DEFAULT_IDLE_S;
}
static void awake_check(void) {
    if (runtime_now_ns() - atomic_load(&awakeLastInput) < (uint64_t)awakeIdleS * 1000000000ull) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)AWAKE_CHECK_S * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ awake_check(); });
        return;
    }
    if (awakeHeld) { IOPMAssertionRelease(awakeAssertion); awakeHeld = 0; }
    atomic_store(&awakeWanted, 0);
    fprintf(stderr, "[totk-input] display may sleep again: no controller input for %d s\n", awakeIdleS);
}
static void awake_take(void) {
    awakeIdleS = awake_screen_saver_s();
    IOReturn r = IOPMAssertionCreateWithName(kIOPMAssertPreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                             CFSTR("Super Smash Bros. Ultimate: controller in use"), &awakeAssertion);
    awakeHeld = r == kIOReturnSuccess;
    if (awakeHeld) fprintf(stderr, "[totk-input] display kept awake while the controller is in use (let go after %d s without input)\n", awakeIdleS);
    else fprintf(stderr, "[totk-input] display-sleep assertion failed: 0x%08x\n", r);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)AWAKE_CHECK_S * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ awake_check(); });
}
static void awake_note_input(void) {   /* any thread */
    atomic_store(&awakeLastInput, runtime_now_ns());
    if (!atomic_exchange(&awakeWanted, 1)) dispatch_async(dispatch_get_main_queue(), ^{ awake_take(); });
}
#endif

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = (uint64_t)mouseButtons << CONTROLLER_MOUSE_FIRST;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
    if (hidPad.present) {
        next.connected = 1;
        physical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
    }
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);
#elif defined(GAME_ALC)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static RuntimeGamepadState textPad;
static uint64_t textEdges;
static _Atomic int textCapture;       /* gamepadLock: 1 UI owns input, 2 wait for release, 0 game */
static BOOL started;
static _Atomic int settingsShortcutEnabled;
static int settingsShortcutDown, settingsShortcutPending;
/* The controller's way to the settings panel (user 2026-10-29): L3 and R3 pressed together by default, or one button the
   player picks in the key bindings (the touchpad, say), kept in controller-settings.txt. It opens or closes the panel as
   soon as it is all down; from there the game gets no controller input until everything is released. A picked button
   drives nothing in the game. (Until 2026-10-29: L2 + R2 + L3 held for a second, user 2026-10-27.) */
#define SETTINGS_CHORD ((1ull << 4) | (1ull << 5))
static _Atomic int settingsButton = CONTROLLER_SETTINGS_CHORD;   /* physical button (controller_map.h), -1 the chord, -2 none */
static inline int settings_trigger_down(uint64_t buttons, uint64_t trigger) { return trigger != 0 && (buttons & trigger) == trigger; }
static uint64_t settings_trigger(void) {
    int b = atomic_load(&settingsButton);
    return b >= 0 ? 1ull << b : b == CONTROLLER_SETTINGS_CHORD ? SETTINGS_CHORD : 0;
}
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static __weak GCController *rawLeftController, *rawRightController;
static SwitchLeftFallback rawLeft, rawRight;
/* The HID stick fallback's reach (gamepad_layout.h gamepad_hid_reach), X and Y of each stick: a Switch Pro Controller's sticks
   stop at about 0.68-0.83 of the 12-bit range, so without it the fallback gave 64-79 % of a full push (#2417, as
   shared/runtime/gamepad_core.h). Reset with the fallback. */
static GamepadHidReach rawLeftReach[2], rawRightReach[2];
static uint64_t gamepadRawLeftAt, gamepadRawRightAt;
static int32_t gamepadNativeLx, gamepadNativeLy, gamepadNativeRx, gamepadNativeRy;   /* the sticks as GameController reads them */
static void refresh_gamepads(void);
#else
#if defined(GAME_KIRBY)
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
static BOOL started;
static uint16_t controllerMap[CONTROLLER_BUTTONS];
static uint8_t controllerModes[CONTROLLER_BUTTONS];
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static void refresh_gamepads(void);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Two physical seats remain stable through hotplug. The shared sample also includes any extra pads,
   for single-player and for the settings panel's physical (unmapped) controls. */
enum { EXTRA_PADS = 2 };
typedef struct {
    RuntimeGamepadState native;
    int32_t lx, ly, rx, ry;                 /* Switch HID fallback, while its report is fresh */
    uint64_t leftAt, rightAt;
    uint64_t rawButtons, buttonsAt;
} PadSample;
typedef struct {
    uint64_t physicalPrev, buttons, pressedEdges, buttonsAt;
    uint64_t nativePhysical, nativeButtons;
    uint64_t tapUntil[CONTROLLER_BUTTONS];
    int toggleOn[CONTROLLER_BUTTONS], toggleMoved[CONTROLLER_BUTTONS];
} PadMapping;
static PadSample samples[3], shared;        /* gamepadLock: two seats, extra pads, and their combined physical state */
static PadMapping mappings[2];              /* gamepadLock */
static int twoPlayers;                      /* only the guest's controller support applet selects 2P */
static NSMutableArray<GCController *> *controllers;    /* main queue, in connection order */
static GCController *seats[2];
static NSArray<GCController *> *feedbackControllers;   /* main queue */
static int hidSeat = -1;
#else
static RuntimeGamepadState gamepadState;
static uint64_t pressedEdges;
/* The settings panel (key 1, runtime/settings_panel.h) and the text entry bar read the controller here instead of the
   game: textPad and textEdges are the physical buttons (controller_map.h order, the controller's own, not the mouse's) and
   the sticks. */
static RuntimeGamepadState textPad;
#endif
static uint64_t textEdges;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
static uint64_t physicalPrev;
static uint64_t tapUntil[CONTROLLER_BUTTONS];   /* ns, for tap */
static int toggleOn[CONTROLLER_BUTTONS];        /* for toggle */
static int toggleMoved[CONTROLLER_BUTTONS];     /* the stick moved since the toggle went on */
static uint64_t gamepadRawLeftAt, gamepadRawRightAt, gamepadRawButtonsAt;
static int32_t gamepadNativeLx, gamepadNativeLy, gamepadNativeRx, gamepadNativeRy;   /* the sticks as GameController reads them */
static uint64_t gamepadNativeButtons, gamepadNativeTextButtons;   /* buttons without the Switch HID fallback */
#endif
static RuntimeGamepadState touchState;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static void update_feedback_controllers(void);
#else
enum { CONTROLLER_OWN_BUTTONS = 0x1ffff };   /* physical buttons 0-16: the controller's, not the mouse's */
#endif
#endif
#endif

#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
#elif defined(GAME_ALC)
/* Called on the main run loop by the already-open Switch HID motion stream. */
void runtime_gamepad_switch_left(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawLeftController != controller) { rawLeft = (SwitchLeftFallback){0}; memset(rawLeftReach, 0, sizeof rawLeftReach); }
    rawLeftController = controller;
    switch_left_feed(&rawLeft, x, y, runtime_now_ns());
    refresh_gamepads();
}
void runtime_gamepad_switch_right(void *source, int x, int y) {
    GCController *controller = (__bridge GCController *)source;
    if (rawRightController != controller) { rawRight = (SwitchLeftFallback){0}; memset(rawRightReach, 0, sizeof rawRightReach); }
    rawRightController = controller;
    switch_left_feed(&rawRight, x, y, runtime_now_ns());
    refresh_gamepads();
}

/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
#else
#if defined(GAME_KIRBY)
/* The player's button layout (controller_map.h): TOTK_CONTROLS names the file (the launcher: <data>/controls.txt and
   checks it first). No file: the default layout. */
static void load_controller_map(void) {
    controller_map_default(controllerMap, controllerModes);
    const char *path = getenv("TOTK_CONTROLS");
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[totk-input] controller layout: default\n"); return; }
    char text[16384]; size_t n = fread(text, 1, sizeof text - 1, f); int whole = feof(f); fclose(f);
    if (!whole) runtime_fail("controller layout file too large");
    text[n] = 0;
    const char *error = NULL; int line = controller_map_parse(text, controllerMap, controllerModes, &error);
    if (line) { fprintf(stderr, "[totk-input] %s line %d: %s\n", path, line, error); runtime_fail("controller layout file"); }
    uint16_t defaults[CONTROLLER_BUTTONS]; uint8_t defaultModes[CONTROLLER_BUTTONS]; controller_map_default(defaults, defaultModes);
    int changed = 0; for (int i = 0; i < CONTROLLER_BUTTONS; i++) changed += controllerMap[i] != defaults[i];
    fprintf(stderr, "[totk-input] controller layout: %s (%d buttons changed)\n", path, changed);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include "gamepad_game.h"   /* this game's hooks: mouse mode, the stick reach */
#else
#include "gamepad_game.h"   /* this game's hooks and switches */
#endif
#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
#include "gyro_tilt.h"        // tilt mode: the sticks as a tilted and turned controller
#endif
#include "gamepad_core.h"   /* the shared plumbing (shared/runtime) */

#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static RuntimeGamepadState pad_state(const PadSample *s);
static int settings_chord_held(void) {    /* gamepadLock held */
    uint64_t trigger = settings_trigger();
    if (!twoPlayers) return settings_trigger_down(pad_state(&shared).buttons, trigger);
    return settings_trigger_down(pad_state(&samples[0]).buttons, trigger) || settings_trigger_down(pad_state(&samples[1]).buttons, trigger);
#else
static RuntimeGamepadState text_state_locked(void);
static void expire_raw_buttons_locked(uint64_t now) {   /* gamepadLock held */
    if (!gamepadRawButtonsAt || switch_buttons_is_fresh(gamepadRawButtonsAt, now)) return;
    uint64_t hidOnly = gamepadState.buttons & ~gamepadNativeButtons;
    uint64_t hidTextOnly = textPad.buttons & ~gamepadNativeTextButtons;
    gamepadState.buttons = gamepadNativeButtons;
    textPad.buttons = gamepadNativeTextButtons;
    pressedEdges &= ~hidOnly;
    textEdges &= ~hidTextOnly;
    physicalPrev &= ~hidTextOnly;
    gamepadRawButtonsAt = 0;
}
static int settings_chord_held(void) { return settings_trigger_down(text_state_locked().buttons, settings_trigger()); }   /* gamepadLock */

static void gamepad_mapping_reset(void) {   /* main thread */
    pthread_mutex_lock(&gamepadLock);
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
    pthread_mutex_unlock(&gamepadLock);
#endif
#endif
#endif
}

#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
/* ---- Tilt mode (runtime/gyro_tilt.h; rebased from PR #1354 by @liafonx) ----
   For Breath of the Wild and Breath of the Wild NS2 motion-control puzzles on a controller without motion sensors.
   LB + LT (Switch L + ZL) pressed together turn it on and off, when gyro_tilt_allowed says so (TOTK_GYRO_EMU; by
   default only while no controller feeds real motion). While on, a 10 ms timer turns a virtual controller lying face up
   by the sticks (left: tilt, right x: turn, each about the player's axes at a speed; let go and it stays, gyro_tilt.h)
   and feeds the pose to the sensor in the mouse's place (runtime_motion_mouse); the game gets neither stick meanwhile
   (runtime/input.c). While the settings panel or a text field has the controller, the pose holds still. B (leaving the
   device) lays it flat again. Off: the sensor goes back to the mouse mode's gyro or to the controller. */
static _Atomic int tiltMode;                   /* tilt mode owns the sensor while on (runtime_motion_tilt) */
static GyroTilt tilt;                          /* tilt queue */
static uint64_t tiltLast;
static dispatch_source_t tiltTimer;
static dispatch_queue_t tiltQueue;
static GyroTiltChord tiltChord;                /* main queue (refresh_gamepads) */
static _Atomic uint64_t tiltReset;             /* B pressed: turn it back to flat from this time (0: none) */
static int tiltHoming;                         /* tilt queue: on the way back to flat */
int runtime_tilt_available(void) { return 1; }
int runtime_tilt_allowed(void) {
    return gyro_tilt_allowed(getenv("TOTK_GYRO_EMU"), runtime_gyro_enabled(), runtime_motion_controller_live());
}
int runtime_tilt_active(void) { return atomic_load(&tiltMode); }
/* The settings panel's tilt rows (runtime/settings_panel.h): tilt.txt (gyro_tilt_config) read once at the first use, a
   pick saved and in force at the next tick, also while tilt mode is on. */
static _Atomic int tiltSpeed, tiltInvert;      /* 0: tilt.txt not read yet */
static void tilt_settings_load(void) {
    if (atomic_load(&tiltSpeed)) return;
    char text[1024] = "", path[4096] = "";
    GyroTiltConfig c;
    int found = setting_read("tilt.txt", text, sizeof text, path, sizeof path), bad = gyro_tilt_config(found ? text : "", &c);
    if (bad) fprintf(stderr, "[totk-input] %s: %d line(s) not understood (speed = 60, 90, 180 or 360; invert = off, all, lx, ly or rx): kept the default for them\n", path, bad);
    int none = 0;
    if (atomic_compare_exchange_strong(&tiltSpeed, &none, c.speed)) atomic_store(&tiltInvert, c.invert);
}
static void tilt_settings_save(void) {
    GyroTiltConfig c = {atomic_load(&tiltSpeed), atomic_load(&tiltInvert)};
    char text[64];
    gyro_tilt_config_text(&c, text, sizeof text);
    setting_write("tilt.txt", text, "tilt settings");
}
int runtime_tilt_speed(void) { tilt_settings_load(); return atomic_load(&tiltSpeed); }
void runtime_tilt_speed_set(int speed) {
    if (!gyro_tilt_speed_ok(speed)) return;
    tilt_settings_load(); atomic_store(&tiltSpeed, speed); tilt_settings_save();
    fprintf(stderr, "[totk-input] tilt speed %d (settings)\n", speed);
}
int runtime_tilt_invert(void) { tilt_settings_load(); return atomic_load(&tiltInvert); }
void runtime_tilt_invert_set(int invert) {
    if (!gyro_tilt_invert_ok(invert)) return;
    tilt_settings_load(); atomic_store(&tiltInvert, invert); tilt_settings_save();
    fprintf(stderr, "[totk-input] tilt reversed: %s (settings)\n", gyro_tilt_invert_name(invert));
}
static void tilt_tick(void) {
    int32_t lx = 0, ly = 0, rx = 0;
    /* B leaves a motion-control device, and the game puts the platform back where it started; the virtual controller goes
       back to flat too, so the next entry starts level. Not at once: the game is still on the device for a few frames after
       the press and turned the platform toward a jump (owner, 2026-10-29), so the pose holds still for TILT_RESET_NS, then
       turns back with a real rate (gyro_tilt_home), never a jump the game's own pose would miss. The sticks wait meanwhile. */
    uint64_t now = runtime_now_ns();
    int holding = gyro_tilt_reset_consume(&tiltReset, now, &tiltHoming);
    pthread_mutex_lock(&gamepadLock);
    if (!atomic_load(&textCapture) && !holding && !tiltHoming) { lx = gamepadState.lx; ly = gamepadState.ly; rx = gamepadState.rx; }
    pthread_mutex_unlock(&gamepadLock);
    double dt = tiltLast && now > tiltLast && now - tiltLast < 100000000ull ? (now - tiltLast) / 1e9 : TILT_TICK_NS / 1e9, gyro[3], acc[3];
    tiltLast = now;
    RuntimeMotionState shown; double from[3][3];   /* the pose the sensor shows now (gyro_tilt_tick) */
    int have = runtime_motion_read(&shown, 1) == 1;
    if (have) for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) from[j][i] = shown.dir[i * 3 + j];
    if (tiltHoming) tiltHoming = !gyro_tilt_home(&tilt, dt, have ? (const double (*)[3])from : NULL, gyro, acc);
    else {
        int invert = atomic_load(&tiltInvert);   /* reverse tilt: one axis or all three */
        gyro_tilt_tick_at(&tilt, invert & TILT_INVERT_LX ? -lx : lx, invert & TILT_INVERT_LY ? -ly : ly, invert & TILT_INVERT_RX ? -rx : rx, atomic_load(&tiltSpeed), dt, have ? (const double (*)[3])from : NULL, gyro, acc);
    }
    if (atomic_load(&tiltMode)) runtime_motion_feed_tilt(acc, gyro, now);
}
static void tilt_toggle(const char *why) {   /* main queue */
    int on = !atomic_load(&tiltMode);
    if (on && !runtime_tilt_allowed()) {
        fprintf(stderr, "[totk-input] tilt mode (%s): not available: %s\n", why, !runtime_gyro_enabled() ? "the game has no six-axis device in this run (TOTK_GYRO / gyro.txt)"
                : "a controller with a gyro is in use or TOTK_GYRO_EMU=0 (TOTK_GYRO_EMU=1 allows it anyway)");
        return;
    }
    if (!tiltQueue) tiltQueue = dispatch_queue_create("totk.tilt", DISPATCH_QUEUE_SERIAL);
    if (on) tilt_settings_load();   /* before the first tick */
    dispatch_sync(tiltQueue, ^{
        if (on) {
            tilt = (GyroTilt){0}; tiltLast = 0; tiltHoming = 0; atomic_store(&tiltReset, 0);   /* on: flat again */
            runtime_motion_tilt(1);
            atomic_store(&tiltMode, 1);
            tiltTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, tiltQueue);
            dispatch_source_set_timer(tiltTimer, dispatch_time(DISPATCH_TIME_NOW, 0), TILT_TICK_NS, 1000000);
            dispatch_source_set_event_handler(tiltTimer, ^{ tilt_tick(); });
            dispatch_resume(tiltTimer);
        } else {
            atomic_store(&tiltMode, 0);
            if (tiltTimer) { dispatch_source_cancel(tiltTimer); tiltTimer = nil; }
            runtime_motion_tilt(0);
        }
    });
    if (on) fprintf(stderr, "[totk-input] tilt mode on (%s): the left stick tilts the controller, the right stick turns it; let go and it stays (up to %d degrees a second, reversed: %s)\n",
                    why, runtime_tilt_speed(), gyro_tilt_invert_name(runtime_tilt_invert()));
    else fprintf(stderr, "[totk-input] tilt mode off (%s)\n", why);
}
#endif

#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
    }
#elif defined(GAME_ALC)
static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

/* Settings the keys change (6: controller type, 7: mouse mode), one word each in a file next to controls.txt
   (TOTK_CONTROLS; a run without it, such as a test, neither reads nor writes them), so they hold for the next launch. */
static int setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    int dir = slash ? (int)(slash - controls) : 0;
    int n = slash ? snprintf(out, size, "%.*s/%s", dir, controls, name) : snprintf(out, size, "%s", name);
    return n > 0 && (size_t)n < size;
}
/* A setting both games share (user 2026-10-29: the FPS graph, "改成两个游戏共用"): the folder above the game's own, on the
   Mac Application Support/MacNativeGames next to TOTK/ and BotW/. Without such a folder (controls.txt has no parent
   folder) there is none and the default holds. */
static int shared_setting_path(const char *name, char *out, size_t size) {
    const char *controls = getenv("TOTK_CONTROLS");
    if (!controls || !*controls) return 0;
    const char *slash = strrchr(controls, '/');
    if (!slash) return 0;
    const char *up = slash;
    while (up > controls && up[-1] != '/') up--;
    if (up <= controls) return 0;
    int n = snprintf(out, size, "%.*s%s", (int)(up - controls), controls, name);
    return n > 0 && (size_t)n < size;
}

static int setting_read(const char *name, char *word, size_t size, char *path, size_t path_size) {   /* 1: read */
    if (!setting_path(name, path, path_size)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* never changed: the default */
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}

static void file_write(const char *path, const char *text, const char *what) {   /* whole or not at all */
    char temp[4200];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = fopen(temp, "w");
    int ok = f && fprintf(f, "%s", text) >= 0;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(temp, path)) ok = 0;
    if (!ok) { fprintf(stderr, "[totk-input] could not save the %s to %s; it holds until the game closes\n", what, path); unlink(temp); }
}

static void setting_write(const char *name, const char *word, const char *what) {
    char path[4096], text[16384];
    if (!setting_path(name, path, sizeof path)) return;
    size_t n = strlen(word);
    snprintf(text, sizeof text, "%s%s", word, n && word[n - 1] == '\n' ? "" : "\n");
    file_write(path, text, what);
}

/* The same one-word files for the rest of the runtime: 1 with the file's text in word as written (the caller drops the
   blanks around the word), 0 when there is no such file or no settings folder (a run without TOTK_CONTROLS). */
int runtime_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    return setting_read(name, word, size, path, sizeof path);
}
/* ... and saves one, as controller-type.txt is saved (the settings panel's controller rows). */
void runtime_setting_save(const char *name, const char *word, const char *what) { setting_write(name, word, what); }
/* The same for a setting both games share (shared_setting_path). */
int runtime_shared_setting_word(const char *name, char *word, size_t size) {
    char path[4096];
    if (!shared_setting_path(name, path, sizeof path)) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(word, 1, size - 1, f);
    fclose(f);
    word[n] = 0;
    return 1;
}
void runtime_shared_setting_save(const char *name, const char *word, const char *what) {
    char path[4096], text[64];
    if (!shared_setting_path(name, path, sizeof path)) return;
    snprintf(text, sizeof text, "%s\n", word);
    file_write(path, text, what);
}
/* ... or removes it: the default again (the settings panel's resets). */
void runtime_setting_remove(const char *name) {
    char path[4096];
    if (setting_path(name, path, sizeof path)) unlink(path);
}

/* The settings panel's key bindings (main thread, as refresh_gamepads): the layout in force, a new one (saved in the
   TOTK_CONTROLS file with only what differs from the default), or the default (the file removed). */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes) {
    memcpy(map, controllerMap, sizeof controllerMap); memcpy(modes, controllerModes, sizeof controllerModes);
}
static void controller_map_changed(void) {
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
#if defined(GAME_LM3)
    pthread_mutex_lock(&gamepadLock);
    screenshotHold = (ControllerHold){0};
    pthread_mutex_unlock(&gamepadLock);
#endif
    refresh_gamepads();
}
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes) {
    memcpy(controllerMap, map, sizeof controllerMap); memcpy(controllerModes, modes, sizeof controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS"); char text[8192];
    if (path && *path && controller_map_format(controllerMap, controllerModes, text, sizeof text) > 0) file_write(path, text, "controller layout");
    fprintf(stderr, "[totk-input] controller layout: changed in the settings panel\n");
}
void runtime_controller_map_reset(void) {
    controller_map_default(controllerMap, controllerModes);
    controller_map_changed();
    const char *path = getenv("TOTK_CONTROLS");
    if (path && *path) unlink(path);
    fprintf(stderr, "[totk-input] controller layout: default (reset)\n");
}

/* Controller type (gamepad_layout.h GAMEPAD_TYPE_*), in the Mac settings panel, in controller-type.txt. */
static _Atomic int controllerType = GAMEPAD_TYPE_AUTO;

static void load_controller_type(void) {
    char path[4096], word[64] = {0};
    if (!setting_read("controller-type.txt", word, sizeof word, path, sizeof path)) return;
    int type = gamepad_type_parse(word);
    if (type < 0) { fprintf(stderr, "[totk-input] %s: not a controller type (auto, xbox, playstation, switch); using auto\n", path); return; }
    atomic_store(&controllerType, type);
    fprintf(stderr, "[totk-input] controller type: %s (%s)\n", gamepad_type_name(type), path);
}

static void save_controller_type(int type) { setting_write("controller-type.txt", gamepad_type_name(type), "controller type"); }

static int face_by_position(GCController *controller) {
    return gamepad_type_face_by_position(atomic_load(&controllerType), controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    /* ZL / ZR: GameController counts a DualSense trigger as pressed from its first step of travel (value > 0, 1/255) and
       released at 0, with no chatter in between and nothing from a finger resting on it (measured over Bluetooth on macOS
       27.2, 2026-10-27), so a threshold of our own could only make the bow draw later. */
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

#if TARGET_OS_OSX
/* ---- Generic HID pads macOS will not hand to GameController ----

   GameController only adopts a fixed set of controller families, so a generic USB pad (a Switch-style clone, a DirectInput
   pad from a budget brand) is invisible to it: GCController.controllers stays empty and none of the code below ever runs.
   The HID stack still sees such a pad, and the kernel marks it, per device, with GameControllerSupportedHIDDevice = No.

   This backend opens exactly those devices - present and false, never absent - so a controller GameController already
   handles is not read twice, and feeds the same physical button bits and stick values as the GameController path. From
   there the player's layout file (controller_map.h) applies unchanged, so face buttons, modes and remapping work the same.

   Usages come from the pad's own descriptor, so nothing here is specific to one model: button usages 1-15, the hat switch,
   and the X/Y/Z/Rz axes. A pad whose buttons sit elsewhere simply leaves those bits unused. */
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static IOHIDManagerRef hidManager;
static IOHIDDeviceRef hidDevice;
static BOOL hidRefreshPending;
static unsigned char hidButtons[16];          /* usage 1..15, 1 = pressed */
static int hidHat = 8;                        /* 0 N, 1 NE, 2 E ... 7 NW; 8 centred */
static float hidX, hidY, hidZ, hidRz;         /* -1..1, 0 centred */

/* Axes and the hat are scaled from the element's own logical range (after PR #190): pads report 8-bit sticks (0..255),
   16-bit ones (0..65535 or -32768..32767) or a hat numbered from 1. A range the descriptor leaves empty counts as 0..255. */
static float hid_axis(IOHIDElementRef element, int v) {
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element);
    if (hi <= lo) { lo = 0; hi = 255; }
    float f = (float)(v - lo) / (float)(hi - lo) * 2.0f - 1.0f;
    return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}
static int hid_hat(IOHIDElementRef element, int v) {   /* 8 positions (or 4, every other one); outside the range: centred */
    CFIndex lo = IOHIDElementGetLogicalMin(element), hi = IOHIDElementGetLogicalMax(element), n = hi - lo + 1;
    if (v < lo || v > hi || (n != 8 && n != 4)) return 8;
    return (int)(v - lo) * (n == 4 ? 2 : 1);
}

/* The same physical bits gamepad_buttons() produces, so the layout file cannot tell the two sources apart. */
static void hid_pad_compute(void) {
    /* The usages are Switch-style: B at the bottom (1), A on the right (2), Y on the left (4), X at the top (5). Those are
       positions, so they go in as GameController's buttonA (bottom), buttonB (right), buttonX (left), buttonY (top) and
       are always taken by position, whatever the maker's name says. */
    uint64_t buttons = gamepad_face_positions(hidButtons[1], hidButtons[2], hidButtons[4], hidButtons[5], 1);
    if (hidButtons[14]) buttons |= 1ULL << 4;    /* l3 */
    if (hidButtons[15]) buttons |= 1ULL << 5;    /* r3 */
    if (hidButtons[7]) buttons |= 1ULL << 6;     /* l1 */
    if (hidButtons[8]) buttons |= 1ULL << 7;     /* r1 */
    if (hidButtons[9]) buttons |= 1ULL << 8;     /* l2 = ZL */
    if (hidButtons[10]) buttons |= 1ULL << 9;    /* r2 = ZR */
    if (hidButtons[12]) buttons |= 1ULL << 10;   /* menu = plus (start) */
    if (hidButtons[11]) buttons |= 1ULL << 11;   /* view = minus (select) */
    switch (hidHat) {
    case 0: buttons |= 1ULL << 13; break;
    case 1: buttons |= (1ULL << 13) | (1ULL << 14); break;
    case 2: buttons |= 1ULL << 14; break;
    case 3: buttons |= (1ULL << 14) | (1ULL << 15); break;
    case 4: buttons |= 1ULL << 15; break;
    case 5: buttons |= (1ULL << 15) | (1ULL << 12); break;
    case 6: buttons |= 1ULL << 12; break;
    case 7: buttons |= (1ULL << 12) | (1ULL << 13); break;
    default: break;
    }
    hidPad.present = 1;
    hidPad.buttons = buttons;
    hidPad.lx = stick_axis(hidX);
    hidPad.ly = stick_axis(-hidY);    /* HID Y grows downwards, the game's grows upwards */
    hidPad.rx = stick_axis(hidZ);
    hidPad.ry = stick_axis(-hidRz);
}

static void hid_value(void *context, IOReturn result, void *sender, IOHIDValueRef value) {
    (void)context; (void)result; (void)sender;
    IOHIDElementRef element = IOHIDValueGetElement(value);
    uint32_t page = IOHIDElementGetUsagePage(element), usage = IOHIDElementGetUsage(element);
    int v = (int)IOHIDValueGetIntegerValue(value);
    if (page == kHIDPage_Button && usage >= 1 && usage <= 15) {
        hidButtons[usage] = (unsigned char)(v != 0);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
        hidHat = hid_hat(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
        hidX = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
        hidY = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Z) {
        hidZ = hid_axis(element, v);
    } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Rz) {
        hidRz = hid_axis(element, v);
    } else {
        return;
    }
    hid_pad_compute();
    /* One report delivers a value per element: coalesce them into one refresh on the next run loop turn. */
    if (!hidRefreshPending) {
        hidRefreshPending = YES;
        dispatch_async(dispatch_get_main_queue(), ^{ hidRefreshPending = NO; refresh_gamepads(); });
    }
}

static void hid_pad_reset(void) {
    memset(hidButtons, 0, sizeof hidButtons);
    hidHat = 8;
    hidX = hidY = hidZ = hidRz = 0;
    hidPad = (HIDPadState){0};
}

static void hid_pad_detach(void) {
    if (!hidDevice) return;
    IOHIDDeviceUnscheduleFromRunLoop(hidDevice, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(hidDevice, kIOHIDOptionsTypeNone);
    CFRelease(hidDevice);
    hidDevice = NULL;
    hid_pad_reset();
    fprintf(stderr, "[totk-input] HID gamepad disconnected\n");
    refresh_gamepads();
}

static void hid_pad_attach(IOHIDDeviceRef device) {
    if (hidDevice) return;
    /* Absent means GameController may well own it; only a definite No says the pad is unreachable otherwise. The flag also
       reads No on pads GameController does adopt (a Bluetooth Switch Pro Controller), so Nintendo, Sony and Microsoft
       devices are left to it. */
    CFTypeRef vendorId = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDVendorIDKey));
    int vid = 0;
    if (vendorId && CFGetTypeID(vendorId) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)vendorId, kCFNumberIntType, &vid);
    if (vid == 0x057e || vid == 0x054c || vid == 0x045e) return;
    CFTypeRef supported = IOHIDDeviceGetProperty(device, CFSTR("GameControllerSupportedHIDDevice"));
    if (!supported || CFGetTypeID(supported) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)supported)) return;
    if (IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone) != kIOReturnSuccess) return;

    hidDevice = (IOHIDDeviceRef)CFRetain(device);
    const char *name = NULL, *manufacturer = NULL;
    CFTypeRef product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product && CFGetTypeID(product) == CFStringGetTypeID()) {
        name = [(__bridge NSString *)product UTF8String];
    }
    CFTypeRef vendor = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDManufacturerKey));
    if (vendor && CFGetTypeID(vendor) == CFStringGetTypeID()) {
        manufacturer = [(__bridge NSString *)vendor UTF8String];
    }
    hid_pad_reset();
    IOHIDDeviceRegisterInputValueCallback(device, hid_value, NULL);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    hidPad.present = 1;
    fprintf(stderr, "[totk-input] HID gamepad connected: %s (%s)\n", name ? name : "unknown", manufacturer ? manufacturer : "unknown");
    refresh_gamepads();
}

static void hid_matched(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)sender;
    if (result == kIOReturnSuccess) hid_pad_attach(device);
}

static void hid_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device) {
    (void)context; (void)result; (void)sender;
    if (hidDevice && CFEqual(hidDevice, device)) hid_pad_detach();
}

static void hid_pad_start(void) {
    if (hidManager) return;
    hid_pad_reset();
    hidManager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!hidManager) return;
    NSArray *matches = @[
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_GamePad) },
        @{ @kIOHIDDeviceUsagePageKey: @(kHIDPage_GenericDesktop), @kIOHIDDeviceUsageKey: @(kHIDUsage_GD_Joystick) },
    ];
    IOHIDManagerSetDeviceMatchingMultiple(hidManager, (__bridge CFArrayRef)matches);
    IOHIDManagerRegisterDeviceMatchingCallback(hidManager, hid_matched, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(hidManager, hid_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(hidManager, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    IOHIDManagerOpen(hidManager, kIOHIDOptionsTypeNone);
}

#else
typedef struct { int present; uint64_t buttons; int32_t lx, ly, rx, ry; } HIDPadState;
static HIDPadState hidPad;
static void hid_pad_start(void) {}
#endif

/* ---- Mouse mode (Mac, the settings panel; in mouse.txt) ----
   The window (runtime/frontend.m) holds the pointer while mouse mode is on and the window has the keyboard, and sends
   the mouse's buttons and movement here. Buttons go to the keyboard and mouse layout (runtime/input.c, keyboard_map.h:
   left attack, right draw the bow with left to shoot, middle lock on), which the settings panel's key bindings change;
   they are also physical buttons 17-21 of the controller layout, for mouse lines in controls.txt. Movement goes to
   runtime/mouse_look.h, ticked every 10 ms by a timer while mouse mode is on: the right stick (the stronger of it and a
   controller's) and, unless TOTK_MOUSE_GYRO=0 or the game has no six-axis device (TOTK_GYRO=0), the gyro, which the
   mouse then has to itself (runtime_motion_mouse). Settings: TOTK_MOUSE_SENSITIVITY 1-100 (50; else the settings
   panel's, in mouse-sensitivity.txt), TOTK_MOUSE_INVERT_Y=1,
   TOTK_MOUSE_COUNTERWEIGHT, TOTK_MOUSE_DECAY, TOTK_MOUSE_MIN_DECAY 0-100 (20, 18, 6). */
static _Atomic int mouseMode;
static unsigned mouseButtons;                  /* main thread; bit i = mouse button i (0 left, 1 right, 2 middle, 3, 4) */
static MouseLook mouseLook;                    /* gamepadLock */
static MouseLookSettings mouseSettings;        /* gamepadLock */
static int32_t mouseRX, mouseRY;               /* gamepadLock; the stick shown by the last tick */
static int mouseGyro;                          /* the mouse feeds the gyro in this mouse mode */
static dispatch_source_t mouseTimer;
static int mouseTicksByHand;                   /* tests/mouse/probe.m drives mouse_tick itself */
static void (*mouseHook)(void);                /* the window: mouse mode changed */

static void mouse_tick(void) {
    double gyro[3], acc[3]; int32_t rx, ry;
    pthread_mutex_lock(&gamepadLock);
#ifndef GAME_BOTW
    /* L held (keys or controller): the ability wheel is open and the mouse points at an ability (mouse_look.h) */
    mouse_look_point(&mouseLook, (int)(((runtime_keyboard_buttons() | gamepadState.buttons) >> 6) & 1));
#endif
    mouse_look_tick(&mouseLook, &mouseSettings, &rx, &ry, gyro, acc);
    mouseRX = rx; mouseRY = ry;
    int feed = mouseGyro;
    pthread_mutex_unlock(&gamepadLock);
    if (feed) runtime_motion_feed_mouse(acc, gyro, runtime_now_ns());
}

/* The settings panel's sensitivity row (key 1, runtime/settings_panel.h): TOTK_MOUSE_SENSITIVITY decides when set (the
   row greyed out), else mouse-sensitivity.txt, else 50. A pick is saved and applies at once, also in the middle of a turn. */
static _Atomic int mouseSensitivity;           /* 0: mouse-sensitivity.txt not read yet */
int runtime_mouse_sensitivity_locked(void) { return getenv("TOTK_MOUSE_SENSITIVITY") != NULL; }
int runtime_mouse_sensitivity(void) {
    if (runtime_mouse_sensitivity_locked()) return mouse_look_setting(getenv("TOTK_MOUSE_SENSITIVITY"), 1, 100, 50);
    int s = atomic_load(&mouseSensitivity);
    if (s) return s;
    char path[4096], word[16] = {0};
    s = 50;
    if (setting_read("mouse-sensitivity.txt", word, sizeof word, path, sizeof path)) {
        size_t n = strlen(word);
        while (n && (word[n - 1] == '\n' || word[n - 1] == '\r' || word[n - 1] == ' ' || word[n - 1] == '\t')) word[--n] = 0;
        s = mouse_look_setting(word, 1, 100, 0);
        if (!s) { fprintf(stderr, "[totk-input] %s: not a number from 1 to 100; sensitivity 50\n", path); s = 50; }
    }
    int none = 0;
    atomic_compare_exchange_strong(&mouseSensitivity, &none, s);
    return atomic_load(&mouseSensitivity);
}
void runtime_mouse_sensitivity_set(int sensitivity) {
    if (runtime_mouse_sensitivity_locked() || sensitivity < 1 || sensitivity > 100) return;
    atomic_store(&mouseSensitivity, sensitivity);
    char word[8];
    snprintf(word, sizeof word, "%d", sensitivity);
    setting_write("mouse-sensitivity.txt", word, "mouse sensitivity");
    pthread_mutex_lock(&gamepadLock);
    mouseSettings.sensitivity = sensitivity;
    pthread_mutex_unlock(&gamepadLock);
    fprintf(stderr, "[totk-input] mouse sensitivity %d (settings)\n", sensitivity);
}

static void mouse_apply(int on) {   /* start or stop the ticks and the gyro takeover */
    if (on) {
        const char *g = getenv("TOTK_MOUSE_GYRO");
        MouseLookSettings settings = mouse_look_settings(NULL, getenv("TOTK_MOUSE_INVERT_Y"),
                                                         getenv("TOTK_MOUSE_COUNTERWEIGHT"), getenv("TOTK_MOUSE_DECAY"), getenv("TOTK_MOUSE_MIN_DECAY"));
        settings.sensitivity = runtime_mouse_sensitivity();
        int gyro = runtime_gyro_enabled() && !(g && !strcmp(g, "0"));
        pthread_mutex_lock(&gamepadLock);
        mouseSettings = settings; mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = gyro;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(gyro);
        fprintf(stderr, "[totk-input] mouse mode on: sensitivity %d%s, counterweight %d, decay %d, minimum decay %d, gyro %s\n",
                settings.sensitivity, settings.invert_y ? " (Y inverted)" : "", settings.counterweight, settings.decay, settings.min_decay,
                gyro ? "from the mouse" : "not from the mouse");
        if (!mouseTicksByHand && !mouseTimer) {
            mouseTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_queue_create("totk.mouse", DISPATCH_QUEUE_SERIAL));
            dispatch_source_set_timer(mouseTimer, dispatch_time(DISPATCH_TIME_NOW, MOUSE_LOOK_TICK_NS), MOUSE_LOOK_TICK_NS, 1000000);
            dispatch_source_set_event_handler(mouseTimer, ^{ mouse_tick(); });
            dispatch_resume(mouseTimer);
        }
    } else {
        if (mouseTimer) { dispatch_source_cancel(mouseTimer); mouseTimer = nil; }
        pthread_mutex_lock(&gamepadLock);
        mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0; mouseGyro = 0;
        pthread_mutex_unlock(&gamepadLock);
        runtime_motion_mouse(0);
        fprintf(stderr, "[totk-input] mouse mode off\n");
    }
    if (mouseHook) dispatch_async(dispatch_get_main_queue(), ^{ mouseHook(); });
}

static void load_mouse_mode(void) {
    char path[4096], word[16] = {0};
    if (!setting_read("mouse.txt", word, sizeof word, path, sizeof path)) return;
    int on = !strcmp(word, "on\n") || !strcmp(word, "on");
    if (!on && strcmp(word, "off\n") && strcmp(word, "off")) fprintf(stderr, "[totk-input] %s: not on or off; mouse mode off\n", path);
    if (on != atomic_load(&mouseMode)) { atomic_store(&mouseMode, on); mouse_apply(on); }
}

int runtime_mouse_enabled(void) { return atomic_load(&mouseMode); }
void runtime_mouse_set_hook(void (*hook)(void)) { mouseHook = hook; }

/* The settings panel's button (key bindings): -1 the L3 + R3 chord, -2 none ("none"), else the physical button, saved in
   controller-settings.txt by its controls.txt name; -1 removes the file. */
static void load_settings_button(void) {
    char path[4096], word[32] = {0};
    if (!setting_read("controller-settings.txt", word, sizeof word, path, sizeof path)) return;
    word[strcspn(word, " \t\r\n")] = 0;
    if (!strcasecmp(word, "none")) {
        atomic_store(&settingsButton, CONTROLLER_SETTINGS_NONE);
        fprintf(stderr, "[totk-input] settings panel button: none (%s)\n", path);
        return;
    }
    for (int i = 0; i <= CONTROLLER_SWITCH_BUTTONS; i++)   /* the controller's buttons and the touchpad, not the mouse's */
        if (!strcasecmp(word, controller_physical_names[i])) {
            atomic_store(&settingsButton, i);
            fprintf(stderr, "[totk-input] settings panel button: %s (%s)\n", controller_physical_names[i], path);
            return;
        }
    fprintf(stderr, "[totk-input] %s: not a controller button; the settings panel stays on L3 + R3\n", path);
}
int runtime_gamepad_settings_button(void) { return atomic_load(&settingsButton); }
void runtime_gamepad_settings_button_set(int physical) {
    if (physical > CONTROLLER_SWITCH_BUTTONS) return;
    if (physical < CONTROLLER_SETTINGS_NONE) physical = CONTROLLER_SETTINGS_CHORD;
    atomic_store(&settingsButton, physical);
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());
    pthread_mutex_unlock(&gamepadLock);
    if (physical == CONTROLLER_SETTINGS_CHORD) runtime_setting_remove("controller-settings.txt");
    else setting_write("controller-settings.txt", physical == CONTROLLER_SETTINGS_NONE ? "none" : controller_physical_names[physical], "settings panel button");
    fprintf(stderr, "[totk-input] settings panel button: %s\n", physical == CONTROLLER_SETTINGS_NONE ? "none" : physical == CONTROLLER_SETTINGS_CHORD ? "L3 + R3" : controller_physical_names[physical]);
    refresh_gamepads();
}

/* The settings panel (key 1, frontend.m). */
int runtime_mouse_set(int on) {
    on = !!on;
    if (on == atomic_load(&mouseMode)) return on;
    atomic_store(&mouseMode, on);
    setting_write("mouse.txt", on ? "on" : "off", "mouse mode");
    if (!on) dispatch_async(dispatch_get_main_queue(), ^{ runtime_mouse_release(); });
    mouse_apply(on);
    return on;
}

void runtime_mouse_move(double dx, double dy) {   /* the window, while it holds the pointer */
    if (!atomic_load(&mouseMode)) return;
    pthread_mutex_lock(&gamepadLock);
    mouse_look_move(&mouseLook, dx, dy, &mouseSettings);
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_mouse_button(int button, int down) {   /* main thread */
    if (button < 0 || button >= CONTROLLER_MOUSE_BUTTONS || (down && !atomic_load(&mouseMode))) return;
    unsigned bit = 1u << button, next = down ? mouseButtons | bit : mouseButtons & ~bit;
    if (next == mouseButtons) return;
    mouseButtons = next;
    runtime_input_mouse(button, down);
    refresh_gamepads();
}

void runtime_mouse_release(void) {   /* main thread: the window let the pointer go (focus lost, text entry, mouse mode off) */
    pthread_mutex_lock(&gamepadLock);
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
    if (mouseButtons) {
        for (int i = 0; i < CONTROLLER_MOUSE_BUTTONS; i++) if (mouseButtons >> i & 1) runtime_input_mouse(i, 0);
        mouseButtons = 0; refresh_gamepads();
    }
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = (uint64_t)mouseButtons << CONTROLLER_MOUSE_FIRST;
    phone_merge(0, &next, &physical);
    int32_t nativeLx = 0, nativeLy = 0, nativeRx = 0, nativeRy = 0;
    uint64_t rawAt = 0, rawRightAt = 0;
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
        nativeLx = stronger_axis(nativeLx, stick_axis(lx));
        nativeLy = stronger_axis(nativeLy, stick_axis(ly));
        int wasActive = rawLeft.active;
        float rawX, rawY;
        if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &rawX, &rawY)) {
            lx = gamepad_hid_reach(&rawLeftReach[0], rawX); ly = gamepad_hid_reach(&rawLeftReach[1], rawY);   /* the stick's reach (#2417) */
            rawAt = rawLeft.at;
            if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
        }
        next.lx = stronger_axis(next.lx, stick_axis(lx));
        next.ly = stronger_axis(next.ly, stick_axis(ly));
        float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
        nativeRx = stronger_axis(nativeRx, stick_axis(rx));
        nativeRy = stronger_axis(nativeRy, stick_axis(ry));
        int rightWasActive = rawRight.active;
        float rawRX, rawRY;
        if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rawRX, &rawRY)) {
            rx = gamepad_hid_reach(&rawRightReach[0], rawRX); ry = gamepad_hid_reach(&rawRightReach[1], rawRY);
            rawRightAt = rawRight.at;
            if (!rightWasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero; using live HID input\n");
        }
        next.rx = stronger_axis(next.rx, stick_axis(rx));
        next.ry = stronger_axis(next.ry, stick_axis(ry));
    }
    if (hidPad.present) {
        next.connected = 1;
        physical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
    }
#else
#if defined(GAME_KIRBY)
static int32_t stick_axis(float value) {
    const float deadzone = 0.12f;
    float magnitude = fabsf(value);
    if (magnitude <= deadzone) return 0;
    if (magnitude > 1.0f) magnitude = 1.0f;
    int32_t result = (int32_t)((magnitude - deadzone) / (1.0f - deadzone) * 32767.0f);
    return value < 0 ? -result : result;
}

static int32_t stronger_axis(int32_t a, int32_t b) {
    return abs(b) > abs(a) ? b : a;
}

static int face_by_position(GCController *controller) {
    return gamepad_face_by_position(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
}

/* The physical buttons held, bit i = controller_physical_names[i]; the face buttons by where they sit
   (gamepad_face_positions), so one layout file means the same buttons on every controller. */
static uint64_t gamepad_buttons(GCExtendedGamepad *pad, int by_position) {
    uint64_t buttons = gamepad_face_positions(pad.buttonA.isPressed, pad.buttonB.isPressed, pad.buttonX.isPressed, pad.buttonY.isPressed, by_position);
    if (pad.leftThumbstickButton.isPressed) buttons |= 1ULL << 4;
    if (pad.rightThumbstickButton.isPressed) buttons |= 1ULL << 5;
    if (pad.leftShoulder.isPressed) buttons |= 1ULL << 6;
    if (pad.rightShoulder.isPressed) buttons |= 1ULL << 7;
    if (pad.leftTrigger.isPressed) buttons |= 1ULL << 8;
    if (pad.rightTrigger.isPressed) buttons |= 1ULL << 9;
    if (pad.buttonMenu.isPressed) buttons |= 1ULL << 10;
    if (pad.buttonOptions.isPressed) buttons |= 1ULL << 11;
    if (pad.dpad.left.isPressed) buttons |= 1ULL << 12;
    if (pad.dpad.up.isPressed) buttons |= 1ULL << 13;
    if (pad.dpad.right.isPressed) buttons |= 1ULL << 14;
    if (pad.dpad.down.isPressed) buttons |= 1ULL << 15;
    if ([pad isKindOfClass:GCDualSenseGamepad.class] && ((GCDualSenseGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    if ([pad isKindOfClass:GCDualShockGamepad.class] && ((GCDualShockGamepad *)pad).touchpadButton.isPressed) buttons |= 1ULL << 16;
    return buttons;
}

static void refresh_gamepads(void) {
    RuntimeGamepadState next = {0};
    uint64_t physical = 0;
    phone_merge(0, &next, &physical);
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        next.connected = 1;
        physical |= gamepad_buttons(pad, face_by_position(controller));
        next.lx = stronger_axis(next.lx, stick_axis(pad.leftThumbstick.xAxis.value));
        next.ly = stronger_axis(next.ly, stick_axis(pad.leftThumbstick.yAxis.value));
        next.rx = stronger_axis(next.rx, stick_axis(pad.rightThumbstick.xAxis.value));
        next.ry = stronger_axis(next.ry, stick_axis(pad.rightThumbstick.yAxis.value));
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static void gamepad_mapping_reset(void) {   /* main thread: every seat's taps and toggles */
    pthread_mutex_lock(&gamepadLock);
    memset(mappings, 0, sizeof mappings);
    pthread_mutex_unlock(&gamepadLock);
}

static void forget_seat(int seat) {      /* physical disconnect: discard the pad's pulses, keep other input sources */
    if (seat < 0) return;
    pthread_mutex_lock(&gamepadLock);
    if (twoPlayers) mappings[seat] = (PadMapping){0};
    pthread_mutex_unlock(&gamepadLock);
}

/* A stick axis (0 lx, 1 ly, 2 rx, 3 ry) through the worn stick's reach (gamepad_game.h), then the dead zone. */
static int32_t reach_axis(int axis, float value) { return stick_axis(gamepad_game_stick(axis, value)); }

static void merge_pad(RuntimeGamepadState *out, const RuntimeGamepadState *pad) {
    out->connected |= pad->connected;
    out->buttons |= pad->buttons;
    out->lx = stronger_axis(out->lx, pad->lx); out->ly = stronger_axis(out->ly, pad->ly);
    out->rx = stronger_axis(out->rx, pad->rx); out->ry = stronger_axis(out->ry, pad->ry);
}

static void merge_sample(PadSample *out, const PadSample *pad) {
    merge_pad(&out->native, &pad->native);
    if (pad->leftAt) { out->leftAt = pad->leftAt; out->lx = pad->lx; out->ly = pad->ly; }
    if (pad->rightAt) { out->rightAt = pad->rightAt; out->rx = pad->rx; out->ry = pad->ry; }
    if (pad->buttonsAt) { out->buttonsAt = pad->buttonsAt; out->rawButtons = pad->rawButtons; }
}

static PadSample combined_sample(const PadSample pads[3]) {
    PadSample combined = pads[0];
    merge_sample(&combined, &pads[1]);
    merge_sample(&combined, &pads[EXTRA_PADS]);
    return combined;
}

static PadSample sample_controller(GCController *controller) {
    GCExtendedGamepad *pad = controller.extendedGamepad;
    int byPos = face_by_position(controller);
    uint64_t padPhysical = gamepad_buttons(pad, byPos);
    float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
    float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
    PadSample s = {.native = {.connected = 1, .buttons = padPhysical,
        .lx = reach_axis(0, lx), .ly = reach_axis(1, ly), .rx = reach_axis(2, rx), .ry = reach_axis(3, ry)}};
    int btnWasActive = rawButtons.active;
    uint64_t rawBtnPhysical = 0;
    if (controller == rawButtonsController &&
        switch_buttons_get(&rawButtons, padPhysical, byPos, runtime_now_ns(), &rawBtnPhysical)) {
        s.buttonsAt = rawButtons.at;
        s.rawButtons = rawBtnPhysical;
        if (!btnWasActive) fprintf(stderr, "[totk-input] Switch buttons: native button events stopped; using live HID input\n");
    }
    int wasActive = rawLeft.active;
    if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &lx, &ly)) {
        s.leftAt = rawLeft.at;   /* the stick's reach first (#2417, gamepad_core.h rawLeftReach) */
        s.lx = reach_axis(0, gamepad_hid_reach(&rawLeftReach[0], lx)); s.ly = reach_axis(1, gamepad_hid_reach(&rawLeftReach[1], ly));
        if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero; using live HID input\n");
    }
    wasActive = rawRight.active;
    if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rx, &ry)) {
        s.rightAt = rawRight.at;
        s.rx = reach_axis(2, gamepad_hid_reach(&rawRightReach[0], rx)); s.ry = reach_axis(3, gamepad_hid_reach(&rawRightReach[1], ry));
        if (!wasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero; using live HID input\n");
#else
#if defined(GAME_OOT) && TARGET_OS_IPHONE
static _Atomic int g_oot_panel_open;
void runtime_oot_panel_open_set(int open) {
    int on = open ? 1 : 0;
    atomic_store_explicit(&g_oot_panel_open, on, memory_order_release);
    if (on) {
        pthread_mutex_lock(&gamepadLock);
        pressedEdges = 0;
        pthread_mutex_unlock(&gamepadLock);
    }
    refresh_gamepads();
}
static inline uint64_t oot_ios_filter_buttons(GCExtendedGamepad *pad, uint64_t buttons) {
    if (atomic_load_explicit(&g_oot_panel_open, memory_order_acquire)) return 0;
    if (pad.leftShoulder.isPressed && pad.rightShoulder.isPressed && pad.buttonOptions.isPressed)
        buttons &= ~((1ULL << 6) | (1ULL << 7) | (1ULL << 11));
    return buttons;
}
#endif
static void refresh_gamepads(void) {
#if TARGET_OS_OSX
    /* The raw HID fallback must obey the same focus policy as GameController. Do not latch background presses. */
    if (!atomic_load(&gamepadFocused) && !runtime_gamepad_background_enabled()) {
        switch_buttons_reset(&rawButtons);
        uint64_t trace = gamepad_game_trace_row();
        if (trace) fprintf(stderr, GAMEPAD_TRACE_TAG " %llu t=%llu refresh blocked: focused=0 background=0\n",
                           (unsigned long long)trace, (unsigned long long)runtime_now_ns());
        return;
    }
#endif
    RuntimeGamepadState next = {0};
    uint64_t physical = mouse_physical();
    phone_merge(0, &next, &physical);
#if TARGET_OS_OSX
    if (phonePads[0].connected) gamepad_game_dsu_input(phonePads[0].buttons || next.lx || next.ly || next.rx || next.ry);
#endif
    uint64_t nativePhysical = physical, baseButtons = next.buttons;
    int32_t nativeLx = 0, nativeLy = 0, nativeRx = 0, nativeRy = 0;
    uint64_t rawAt = 0, rawRightAt = 0, rawButtonsAt = 0;
    int capture = captureDown;
#if defined(GAME_OOT) && TARGET_OS_IPHONE
    int ootComboHeld = 0;
#endif
#ifdef GAMEPAD_GAME_TOUCHPAD
    GamepadTouchpad touchpad = {0};
#endif
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        int byPos = face_by_position(controller);
        uint64_t nativePadPhysical = gamepad_buttons(pad, byPos);
        uint64_t padPhysical = nativePadPhysical;
        int btnWasActive = rawButtons.active;
        uint64_t rawBtnPhysical = 0;
        if (controller == rawButtonsController &&
            switch_buttons_get(&rawButtons, padPhysical, byPos, runtime_now_ns(), &rawBtnPhysical)) {
            padPhysical |= rawBtnPhysical;
            rawButtonsAt = rawButtons.at;
            if (!btnWasActive) fprintf(stderr, "[totk-input] Switch buttons: native button events stopped; using live HID input\n");
        }
        float lx = pad.leftThumbstick.xAxis.value, ly = pad.leftThumbstick.yAxis.value;
        float rx = pad.rightThumbstick.xAxis.value, ry = pad.rightThumbstick.yAxis.value;
#if defined(GAME_OOT) && TARGET_OS_IPHONE
        if (pad.leftShoulder.isPressed && pad.rightShoulder.isPressed && pad.buttonOptions.isPressed) ootComboHeld = 1;
        padPhysical = oot_ios_filter_buttons(pad, padPhysical);
        if (atomic_load_explicit(&g_oot_panel_open, memory_order_acquire)) { lx = ly = rx = ry = 0; }
#endif
        const float axes[] = {lx, ly, rx, ry};
        gamepad_game_pad_input(controller, padPhysical, axes, atomic_load(&controllerType));
#ifdef GAMEPAD_GAME_TOUCHPAD
        gamepad_game_touchpad_sample(&touchpad, pad);
#endif
        next.connected = 1;
        physical |= padPhysical;
        nativePhysical |= nativePadPhysical;
        if (!capture && pad.buttons[GCInputButtonShare].isPressed) capture = 1;   /* the capture button (see runtime_capture_set_hook) */
        nativeLx = stronger_axis(nativeLx, stick_axis(lx));
        nativeLy = stronger_axis(nativeLy, stick_axis(ly));
        int wasActive = rawLeft.active;
        float rawX, rawY;
        if (controller == rawLeftController && switch_left_get(&rawLeft, lx, ly, runtime_now_ns(), &rawX, &rawY)) {
            lx = gamepad_hid_reach(&rawLeftReach[0], rawX); ly = gamepad_hid_reach(&rawLeftReach[1], rawY);   /* the stick's reach (#2417) */
            rawAt = rawLeft.at;
            if (!wasActive) fprintf(stderr, "[totk-input] Switch left stick: native axes stuck at zero or pointing elsewhere; using live HID input\n");
        }
        next.lx = stronger_axis(next.lx, stick_axis(lx));
        next.ly = stronger_axis(next.ly, stick_axis(ly));
        nativeRx = stronger_axis(nativeRx, stick_axis(rx));
        nativeRy = stronger_axis(nativeRy, stick_axis(ry));
        int rightWasActive = rawRight.active;
        float rawRX, rawRY;
        if (controller == rawRightController && switch_left_get(&rawRight, rx, ry, runtime_now_ns(), &rawRX, &rawRY)) {
            rx = gamepad_hid_reach(&rawRightReach[0], rawRX); ry = gamepad_hid_reach(&rawRightReach[1], rawRY);
            rawRightAt = rawRight.at;
            if (!rightWasActive) fprintf(stderr, "[totk-input] Switch right stick: native axes stuck at zero or pointing elsewhere; using live HID input\n");
        }
        next.rx = stronger_axis(next.rx, stick_axis(rx));
        next.ry = stronger_axis(next.ry, stick_axis(ry));
#endif
#endif
    }
#if defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    return s;
}

static RuntimeGamepadState pad_state_at(const PadSample *s, uint64_t now) {
    RuntimeGamepadState out = s->native;
    if (switch_buttons_is_fresh(s->buttonsAt, now)) {
        out.buttons |= s->rawButtons;
    }
    if (s->leftAt && now >= s->leftAt && now - s->leftAt <= 250000000ULL) {
        out.lx = stronger_axis(out.lx, s->lx); out.ly = stronger_axis(out.ly, s->ly);
#else
#if TARGET_OS_OSX && defined(MNG_SWITCH2_PRO)
    // Merge before tap/toggle mapping. Keep the calibrated radial dead zone from the BLE report.
    Switch2ProInput pro;
    static int homeDown;
    if (switch2_pro_read(&pro)) {
        next.connected = 1;
        physical |= pro.buttons;
        nativePhysical |= pro.buttons;
        capture |= pro.capture;
        next.lx = stronger_axis(next.lx, pro.axes[0]);
        next.ly = stronger_axis(next.ly, pro.axes[1]);
        next.rx = stronger_axis(next.rx, pro.axes[2]);
        next.ry = stronger_axis(next.ry, pro.axes[3]);
        const float axes[] = {pro.axes[0]/32767.f, pro.axes[1]/32767.f, pro.axes[2]/32767.f, pro.axes[3]/32767.f};
        gamepad_game_hid_input(pro.buttons, axes);
        if (pro.home && !homeDown) {
            pthread_mutex_lock(&gamepadLock);
            if (settingsShortcutEnabled) settingsShortcutPending = 1;
            pthread_mutex_unlock(&gamepadLock);
        }
        homeDown = pro.home;
    } else homeDown = 0;
#endif
    if (hidPad.present) {
        const float axes[] = {hidPad.lx / 32767.f, hidPad.ly / 32767.f, hidPad.rx / 32767.f, hidPad.ry / 32767.f};
        gamepad_game_hid_input(hidPad.buttons, axes);
        next.connected = 1;
        physical |= hidPad.buttons;
        nativePhysical |= hidPad.buttons;
        next.lx = stronger_axis(next.lx, hidPad.lx);
        next.ly = stronger_axis(next.ly, hidPad.ly);
        next.rx = stronger_axis(next.rx, hidPad.rx);
        next.ry = stronger_axis(next.ry, hidPad.ry);
#endif
    }
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (s->rightAt && now >= s->rightAt && now - s->rightAt <= 250000000ULL) {
        out.rx = stronger_axis(out.rx, s->rx); out.ry = stronger_axis(out.ry, s->ry);
    }
    return out;
}
static RuntimeGamepadState pad_state(const PadSample *s) { return pad_state_at(s, runtime_now_ns()); }

/* gamepadLock held. In single-player the physical inputs are combined before applying the layout,
   just as for one controller. In two-player mode each seat has its own edges, taps and toggles. */
static void map_buttons_at(PadMapping *map, const PadSample *source, uint64_t now) {
    if (map->buttonsAt && !switch_buttons_is_fresh(map->buttonsAt, now)) {
        uint64_t hidOnlyButtons = map->buttons & ~map->nativeButtons;
        uint64_t hidOnlyPhys = map->physicalPrev & ~map->nativePhysical;
        map->pressedEdges &= ~hidOnlyButtons;
        map->buttons = map->nativeButtons;
        map->physicalPrev &= ~hidOnlyPhys;
        map->buttonsAt = 0;
    }
    RuntimeGamepadState next = pad_state_at(source, now);
    uint64_t physical = next.buttons;
#else
#if TARGET_OS_OSX
    /* A DSU server's pad (dsu_client.h): its buttons (the physical order, controller_map.h) and sticks join the controllers'. */
    if (dsuInput.connected && dsuAt && runtime_now_ns() - dsuAt < 500000000ull) {
        next.connected = 1; physical |= dsuInput.buttons & CONTROLLER_OWN_BUTTONS; nativePhysical |= dsuInput.buttons & CONTROLLER_OWN_BUTTONS;   /* never the mouse's buttons (games/acnh) */
        float axes[4];
        for (int i = 0; i < 4; i++) axes[i] = (dsuInput.axes[i] - 128) / (dsuInput.axes[i] >= 128 ? 127.f : 128.f);
        next.lx = stronger_axis(next.lx, stick_axis(axes[0])); next.ly = stronger_axis(next.ly, stick_axis(axes[1]));
        next.rx = stronger_axis(next.rx, stick_axis(axes[2])); next.ry = stronger_axis(next.ry, stick_axis(axes[3]));
        gamepad_game_dsu_input(dsuInput.buttons || stick_axis(axes[0]) || stick_axis(axes[1]) || stick_axis(axes[2]) || stick_axis(axes[3]));
    }
#endif
#endif
#endif
#endif
#endif
#endif
    /* Modes work on the physical buttons, not on the mapped ones: two physical buttons may share a Switch button
       (X and L3 both running), and a mapped edge would be lost while the other one is held. */
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    uint64_t edges = physical & ~map->physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
    if (atomic_load(&settingsButton) >= 0) suppressed |= trigger;   /* a picked button is the panel's only */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
#elif defined(GAME_XC3)
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
    if (atomic_load(&settingsButton) >= 0) suppressed |= trigger;   /* a picked button is the panel's only */
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
#elif defined(GAME_ALC)
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
    if (atomic_load(&settingsButton) >= 0) suppressed |= trigger;   /* a picked button is the panel's only */
#else
#if defined(GAME_KIRBY)
    uint64_t now = runtime_now_ns(), edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    uint64_t edges = physical & ~map->physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
#else
    if (capture && !captureSeen && captureHook) captureHook();
    captureSeen = capture;
    uint64_t now = runtime_now_ns();
    pthread_mutex_lock(&gamepadLock);
    expire_raw_buttons_locked(now);
    uint64_t edges = physical & ~physicalPrev, synthetic = 0, suppressed = 0, trigger = settings_trigger();
    int shotButton = atomic_load(&screenshotButton), shotHeld = !atomic_load(&textCapture) && shotButton >= 0 && (physical >> shotButton & 1), shotFire = 0;
#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
    int tiltPressed = gyro_tilt_chord(&tiltChord, physical, edges, now) && !atomic_load(&textCapture);
#endif
#endif
    if (atomic_load(&settingsButton) >= 0) suppressed |= trigger;   /* a picked button is the panel's only */
#endif
#endif
#endif
#endif
    int moving = next.lx || next.ly;
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    map->physicalPrev = physical;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    physicalPrev = physical;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    physicalPrev = physical;
#else
#if defined(GAME_KIRBY)
    physicalPrev = physical;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    map->physicalPrev = physical;
#else
    physicalPrev = physical;
#endif
#endif
#endif
#endif
#endif
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
        uint64_t bit = 1ULL << i;
        int kind = controller_mode_kind(controllerModes[i]);
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && kind == CONTROLLER_TAP && (edges & bit)) {
            map->tapUntil[i] = now + 400000000ULL;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
#elif defined(GAME_XC3)
        if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
#elif defined(GAME_ALC)
        if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
#else
#if defined(GAME_KIRBY)
        if (kind == CONTROLLER_TAP && (edges & bit)) {
            tapUntil[i] = now + 400000000ULL;
#else
        if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && kind == CONTROLLER_TAP && (edges & bit)) {
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
            map->tapUntil[i] = now + 400000000ULL;
#else
            tapUntil[i] = now + 400000000ULL;
#endif
#endif
#endif
#endif
#endif
            /* Release the pulse even if the controller sends no further event. */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(400 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (kind == CONTROLLER_TOGGLE) {
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
            if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && (edges & bit)) { map->toggleOn[i] = !map->toggleOn[i]; map->toggleMoved[i] = moving; }
            if (map->toggleOn[i] && moving) map->toggleMoved[i] = 1;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#elif defined(GAME_XC3)
            if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && (edges & bit)) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#elif defined(GAME_ALC)
            if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && (edges & bit)) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#else
#if defined(GAME_KIRBY)
            if (edges & bit) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
            if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && (edges & bit)) { map->toggleOn[i] = !map->toggleOn[i]; map->toggleMoved[i] = moving; }
            if (map->toggleOn[i] && moving) map->toggleMoved[i] = 1;
#else
            if (!textCapture && !(settingsShortcutEnabled && settings_trigger_down(physical, trigger)) && (edges & bit)) { toggleOn[i] = !toggleOn[i]; toggleMoved[i] = moving; }
            if (toggleOn[i] && moving) toggleMoved[i] = 1;
#endif
#endif
#endif
#endif
#endif
            /* A toggle ends when the stick returns to center after moving, or the controller goes away; clicking at rest
               waits for the first move, and attacking while running does not stop it. */
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
            if (map->toggleOn[i] && ((map->toggleMoved[i] && !moving) || !next.connected)) map->toggleOn[i] = 0;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
#else
#if defined(GAME_KIRBY)
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
            if (map->toggleOn[i] && ((map->toggleMoved[i] && !moving) || !next.connected)) map->toggleOn[i] = 0;
#else
            if (toggleOn[i] && ((toggleMoved[i] && !moving) || !next.connected)) toggleOn[i] = 0;
#endif
#endif
#endif
#endif
#endif
        }
        if (kind == CONTROLLER_AIM && (physical & bit)) {
            /* Aim: the Switch button is held while drawing, released while the fire button is down (the shot), and its
               fire button does nothing else meanwhile. */
            uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
            suppressed |= fire;
            if (!(physical & fire)) synthetic |= controllerMap[i];
        }
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        int active = kind == CONTROLLER_TAP ? now < map->tapUntil[i] : kind == CONTROLLER_TOGGLE ? map->toggleOn[i] : 0;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
#else
#if defined(GAME_KIRBY)
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        int active = kind == CONTROLLER_TAP ? now < map->tapUntil[i] : kind == CONTROLLER_TOGGLE ? map->toggleOn[i] : 0;
#else
        int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
#endif
#endif
#endif
#endif
#endif
        if (active) synthetic |= controllerMap[i];
    }
    uint64_t held = physical & ~suppressed;
    for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) held &= ~(1ULL << i);
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    uint64_t buttons = controller_map_apply(controllerMap, held) | synthetic;
    int hidFresh = switch_buttons_is_fresh(source->buttonsAt, now);
    uint64_t nativePhysical = hidFresh ? source->native.buttons : physical;
    uint64_t nativeButtons = buttons;
    if (hidFresh) {
        uint64_t nativeSuppressed = atomic_load(&settingsButton) >= 0 ? trigger : 0;
        uint64_t nativeSynthetic = 0;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
            uint64_t bit = 1ULL << i;
            int kind = controller_mode_kind(controllerModes[i]);
            if (kind == CONTROLLER_AIM && (nativePhysical & bit)) {
                uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
                nativeSuppressed |= fire;
                if (!(nativePhysical & fire)) nativeSynthetic |= controllerMap[i];
            }
            int active = kind == CONTROLLER_TAP ? now < map->tapUntil[i] : kind == CONTROLLER_TOGGLE ? map->toggleOn[i] : 0;
            if (active) nativeSynthetic |= controllerMap[i];
        }
        uint64_t nativeHeld = nativePhysical & ~nativeSuppressed;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) nativeHeld &= ~(1ULL << i);
        nativeButtons = controller_map_apply(controllerMap, nativeHeld) | nativeSynthetic;
    }
    map->pressedEdges |= buttons & ~map->buttons;
    map->buttons = buttons;
    map->nativePhysical = nativePhysical;
    map->nativeButtons = nativeButtons;
    map->buttonsAt = hidFresh ? source->buttonsAt : 0;
}

static int free_seat(void) {
    for (int i = 0; i < 2; i++) if (!seats[i] && hidSeat != i) return i;
    return -1;
}

static void refresh_gamepads(void) {
    PadSample next[3] = {0};
    int capture = captureDown;
    if (!hidPad.present && hidSeat >= 0) { forget_seat(hidSeat); hidSeat = -1; }   /* the HID pad went away (gamepad_hid_pad.h) */
    for (GCController *controller in controllers) {
        int seat = controller == seats[0] ? 0 : controller == seats[1] ? 1 : free_seat();
        PadSample pad = sample_controller(controller);
        if (!capture && controller.extendedGamepad.buttons[GCInputButtonShare].isPressed) capture = 1;   /* the capture button (see runtime_capture_set_hook) */
        if (seat >= 0) {
            if (!seats[seat] && getenv("TOTK_INPUT_LOG"))
                fprintf(stderr, "[odyssey-input] seat %d: %s\n", seat + 1, (controller.vendorName ?: @"controller").UTF8String);
            seats[seat] = controller;
            next[seat] = pad;
        } else merge_sample(&next[EXTRA_PADS], &pad);
    }
    if (hidPad.present) {
        if (hidSeat < 0) hidSeat = free_seat();
        RuntimeGamepadState pad = {.connected = 1, .buttons = hidPad.buttons, .lx = hidPad.lx, .ly = hidPad.ly, .rx = hidPad.rx, .ry = hidPad.ry};
        merge_pad(&next[hidSeat >= 0 ? hidSeat : EXTRA_PADS].native, &pad);
    }
#if TARGET_OS_OSX
    /* A DSU server's pad (dsu_client.h): its buttons and sticks join the other pads that have no seat of their own. */
    if (dsuInput.connected && dsuAt && runtime_now_ns() - dsuAt < 500000000ull) {
        float axes[4];
        for (int i = 0; i < 4; i++) axes[i] = (dsuInput.axes[i] - 128) / (dsuInput.axes[i] >= 128 ? 127.f : 128.f);
        RuntimeGamepadState pad = {.connected = 1, .buttons = dsuInput.buttons,
            .lx = stick_axis(axes[0]), .ly = stick_axis(axes[1]), .rx = stick_axis(axes[2]), .ry = stick_axis(axes[3])};
        merge_pad(&next[EXTRA_PADS].native, &pad);
    }
#endif
    for (int i = 0; i < 2; i++) phone_merge(i, &next[i].native, &next[i].native.buttons);
    next[0].native.buttons |= mouse_physical();
    PadSample combined = combined_sample(next);
    if (capture && !captureSeen && captureHook) captureHook();
    captureSeen = capture;
    uint64_t now = runtime_now_ns();
    int shotButton = atomic_load(&screenshotButton), shotHeld = !atomic_load(&textCapture) && shotButton >= 0 && (pad_state_at(&combined, now).buttons >> shotButton & 1), shotFire = 0;
    pthread_mutex_lock(&gamepadLock);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    pthread_mutex_lock(&gamepadLock);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    pthread_mutex_lock(&gamepadLock);
#else
#if defined(GAME_KIRBY)
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    pthread_mutex_lock(&gamepadLock);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    uint64_t buttons = controller_map_apply(controllerMap, held) | synthetic;
    int hidFresh = switch_buttons_is_fresh(source->buttonsAt, now);
    uint64_t nativePhysical = hidFresh ? source->native.buttons : physical;
    uint64_t nativeButtons = buttons;
    if (hidFresh) {
        uint64_t nativeSuppressed = atomic_load(&settingsButton) >= 0 ? trigger : 0;
        uint64_t nativeSynthetic = 0;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
            uint64_t bit = 1ULL << i;
            int kind = controller_mode_kind(controllerModes[i]);
            if (kind == CONTROLLER_AIM && (nativePhysical & bit)) {
                uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
                nativeSuppressed |= fire;
                if (!(nativePhysical & fire)) nativeSynthetic |= controllerMap[i];
            }
            int active = kind == CONTROLLER_TAP ? now < map->tapUntil[i] : kind == CONTROLLER_TOGGLE ? map->toggleOn[i] : 0;
            if (active) nativeSynthetic |= controllerMap[i];
        }
        uint64_t nativeHeld = nativePhysical & ~nativeSuppressed;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) nativeHeld &= ~(1ULL << i);
        nativeButtons = controller_map_apply(controllerMap, nativeHeld) | nativeSynthetic;
    }
    map->pressedEdges |= buttons & ~map->buttons;
    map->buttons = buttons;
    map->nativePhysical = nativePhysical;
    map->nativeButtons = nativeButtons;
    map->buttonsAt = hidFresh ? source->buttonsAt : 0;
}

static int free_seat(void) {
    for (int i = 0; i < 2; i++) if (!seats[i] && hidSeat != i) return i;
    return -1;
}

static void refresh_gamepads(void) {
    PadSample next[3] = {0};
    int capture = captureDown;
    if (!hidPad.present && hidSeat >= 0) { forget_seat(hidSeat); hidSeat = -1; }   /* the HID pad went away (gamepad_hid_pad.h) */
    for (GCController *controller in controllers) {
        int seat = controller == seats[0] ? 0 : controller == seats[1] ? 1 : free_seat();
        PadSample pad = sample_controller(controller);
        if (!capture && controller.extendedGamepad.buttons[GCInputButtonShare].isPressed) capture = 1;   /* the capture button (see runtime_capture_set_hook) */
        if (seat >= 0) {
            if (!seats[seat] && getenv("TOTK_INPUT_LOG"))
                fprintf(stderr, "[odyssey-input] seat %d: %s\n", seat + 1, (controller.vendorName ?: @"controller").UTF8String);
            seats[seat] = controller;
            next[seat] = pad;
        } else merge_sample(&next[EXTRA_PADS], &pad);
    }
    if (hidPad.present) {
        if (hidSeat < 0) hidSeat = free_seat();
        RuntimeGamepadState pad = {.connected = 1, .buttons = hidPad.buttons, .lx = hidPad.lx, .ly = hidPad.ly, .rx = hidPad.rx, .ry = hidPad.ry};
        merge_pad(&next[hidSeat >= 0 ? hidSeat : EXTRA_PADS].native, &pad);
    }
#if TARGET_OS_OSX
    /* A DSU server's pad (dsu_client.h): its buttons and sticks join the other pads that have no seat of their own. */
    if (dsuInput.connected && dsuAt && runtime_now_ns() - dsuAt < 500000000ull) {
        float axes[4];
        for (int i = 0; i < 4; i++) axes[i] = (dsuInput.axes[i] - 128) / (dsuInput.axes[i] >= 128 ? 127.f : 128.f);
        RuntimeGamepadState pad = {.connected = 1, .buttons = dsuInput.buttons,
            .lx = stick_axis(axes[0]), .ly = stick_axis(axes[1]), .rx = stick_axis(axes[2]), .ry = stick_axis(axes[3])};
        merge_pad(&next[EXTRA_PADS].native, &pad);
    }
#endif
    for (int i = 0; i < 2; i++) phone_merge(i, &next[i].native, &next[i].native.buttons);
    next[0].native.buttons |= mouse_physical();
    PadSample combined = combined_sample(next);
    if (capture && !captureSeen && captureHook) captureHook();
    captureSeen = capture;
    uint64_t now = runtime_now_ns();
    int shotButton = atomic_load(&screenshotButton), shotHeld = !atomic_load(&textCapture) && shotButton >= 0 && (pad_state_at(&combined, now).buttons >> shotButton & 1), shotFire = 0;
    pthread_mutex_lock(&gamepadLock);
#else
    next.buttons |= controller_map_apply(controllerMap, held) | synthetic;
    uint64_t nativeButtons = next.buttons;
    if (rawButtonsAt) {
        uint64_t nativeSuppressed = atomic_load(&settingsButton) >= 0 ? trigger : 0;
        uint64_t nativeSynthetic = 0;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) {
            uint64_t bit = 1ULL << i;
            int kind = controller_mode_kind(controllerModes[i]);
            if (kind == CONTROLLER_AIM && (nativePhysical & bit)) {
                uint64_t fire = 1ULL << controller_mode_fire(controllerModes[i]);
                nativeSuppressed |= fire;
                if (!(nativePhysical & fire)) nativeSynthetic |= controllerMap[i];
            }
            int active = kind == CONTROLLER_TAP ? now < tapUntil[i] : kind == CONTROLLER_TOGGLE ? toggleOn[i] : 0;
            if (active) nativeSynthetic |= controllerMap[i];
        }
        uint64_t nativeHeld = nativePhysical & ~nativeSuppressed;
        for (int i = 0; i < CONTROLLER_BUTTONS; i++) if (controllerModes[i] != CONTROLLER_HOLD) nativeHeld &= ~(1ULL << i);
        nativeButtons = baseButtons | controller_map_apply(controllerMap, nativeHeld) | nativeSynthetic;
    }
#endif
#endif
#endif
#endif
#endif
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (shared.buttonsAt && !switch_buttons_is_fresh(shared.buttonsAt, now)) {
        textEdges &= ~((shared.rawButtons & ~shared.native.buttons) & 0x1ffffu);
        shared.buttonsAt = 0;
        shared.rawButtons = 0;
    }
    RuntimeGamepadState was = pad_state_at(&shared, now), is = pad_state_at(&combined, now);
    int changed = is.buttons != was.buttons || is.lx != was.lx || is.ly != was.ly || is.rx != was.rx || is.ry != was.ry;
    textEdges |= (is.buttons & 0x1ffffu) & ~was.buttons;
    shared = combined;
    memcpy(samples, next, sizeof samples);
    int chord = settingsShortcutEnabled && settings_chord_held();
    if (chord && !settingsShortcutDown) {
        settingsShortcutPending = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the controller, until it is released */
    }
    settingsShortcutDown = chord;
    map_buttons_at(&mappings[0], twoPlayers ? &samples[0] : &shared, now);
    if (twoPlayers) map_buttons_at(&mappings[1], &samples[1], now);
    /* The screenshot button held CONTROLLER_SCREENSHOT_HOLD_MS: one picture per hold. A button held still sends no report,
       so the refresh comes again when the time is up. What else the button does is untouched. */
    const uint64_t shotNeed = CONTROLLER_SCREENSHOT_HOLD_MS * 1000000ull;
    int shotStarted = shotHeld && !screenshotHold.down;
    screenshotHold = controller_hold_next(screenshotHold, shotHeld, now, shotNeed, &shotFire);
    uint64_t shotWait = shotStarted ? controller_hold_wait(screenshotHold, now, shotNeed) : UINT64_MAX;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
#elif defined(GAME_XC3)
    int chord = settingsShortcutEnabled && settings_trigger_down(physical, trigger);
    if (chord && !settingsShortcutDown) {
        settingsShortcutPending = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the controller, until it is released */
    }
    settingsShortcutDown = chord;
    textEdges |= (physical & 0x1ffffu) & ~textPad.buttons;
    textPad = next; textPad.buttons = physical & 0x1ffffu;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    gamepadRawLeftAt = rawAt; gamepadRawRightAt = rawRightAt;
    gamepadNativeLx = nativeLx; gamepadNativeLy = nativeLy; gamepadNativeRx = nativeRx; gamepadNativeRy = nativeRy;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    int changed = next.buttons != gamepadState.buttons || next.lx != gamepadState.lx || next.ly != gamepadState.ly ||
                  next.rx != gamepadState.rx || next.ry != gamepadState.ry;
    gamepadState = next;
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
#elif defined(GAME_ALC)
    int chord = settingsShortcutEnabled && settings_trigger_down(physical, trigger);
    if (chord && !settingsShortcutDown) {
        settingsShortcutPending = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the controller, until it is released */
    }
    settingsShortcutDown = chord;
    textEdges |= (physical & 0x1ffffu) & ~textPad.buttons;
    textPad = next; textPad.buttons = physical & 0x1ffffu;
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
    gamepadRawLeftAt = rawAt; gamepadRawRightAt = rawRightAt;
    gamepadNativeLx = nativeLx; gamepadNativeLy = nativeLy; gamepadNativeRx = nativeRx; gamepadNativeRy = nativeRy;
#else
#if defined(GAME_KIRBY)
    pressedEdges |= next.buttons & ~gamepadState.buttons;
    gamepadState = next;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (shared.buttonsAt && !switch_buttons_is_fresh(shared.buttonsAt, now)) {
        textEdges &= ~((shared.rawButtons & ~shared.native.buttons) & 0x1ffffu);
        shared.buttonsAt = 0;
        shared.rawButtons = 0;
    }
    RuntimeGamepadState was = pad_state_at(&shared, now), is = pad_state_at(&combined, now);
    int changed = is.buttons != was.buttons || is.lx != was.lx || is.ly != was.ly || is.rx != was.rx || is.ry != was.ry;
    textEdges |= (is.buttons & 0x1ffffu) & ~was.buttons;
    shared = combined;
    memcpy(samples, next, sizeof samples);
    int chord = settingsShortcutEnabled && settings_chord_held();
    if (chord && !settingsShortcutDown) {
#else
    int chord = settingsShortcutEnabled && settings_trigger_down(physical, trigger);
    void (*tap)(void) = gamepad_game_chord_tap();
    if (tap) {
        /* The game gives the chord a tap of its own (zeldaVR running: "同时 按下 l3 r3 就自动 “对准正前方”", user
           2026-10-30): tapped it does that, held 0.8 s it opens the settings. The game gets nothing from the press either way. */
        static uint64_t chordAt; static int chordLong;
        if (chord && !settingsShortcutDown) {
            chordAt = now; chordLong = 0;
            if (!textCapture) textCapture = 2;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(850 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
        }
        if (chord && !chordLong && now - chordAt >= 800000000ULL) { chordLong = 1; settingsShortcutPending = 1; }
        if (!chord && settingsShortcutDown && !chordLong) tap();
    } else if (chord && !settingsShortcutDown) {
#endif
        settingsShortcutPending = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the controller, until it is released */
    }
    settingsShortcutDown = chord;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    map_buttons_at(&mappings[0], twoPlayers ? &samples[0] : &shared, now);
    if (twoPlayers) map_buttons_at(&mappings[1], &samples[1], now);
#endif
    /* The screenshot button held CONTROLLER_SCREENSHOT_HOLD_MS: one picture per hold. A button held still sends no report,
       so the refresh comes again when the time is up. What else the button does is untouched. */
    const uint64_t shotNeed = CONTROLLER_SCREENSHOT_HOLD_MS * 1000000ull;
    int shotStarted = shotHeld && !screenshotHold.down;
    screenshotHold = controller_hold_next(screenshotHold, shotHeld, now, shotNeed, &shotFire);
    uint64_t shotWait = shotStarted ? controller_hold_wait(screenshotHold, now, shotNeed) : UINT64_MAX;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    textEdges |= (physical & CONTROLLER_OWN_BUTTONS) & ~textPad.buttons;
    textPad = next; textPad.buttons = physical & CONTROLLER_OWN_BUTTONS;
#ifdef GAMEPAD_GAME_TOUCHPAD
    gamepad_game_touchpad_update(touchpad);
#endif
    pressedEdges |= next.buttons & ~gamepadState.buttons;
#if defined(GAME_OOT) && TARGET_OS_IPHONE
    if (atomic_load_explicit(&g_oot_panel_open, memory_order_acquire)) {
        pressedEdges = 0;
    } else if (ootComboHeld) {
        uint64_t comboMapped = controller_map_apply(controllerMap, (1ULL << 6) | (1ULL << 7) | (1ULL << 11));
        pressedEdges &= ~comboMapped;
    }
#endif
#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
    int tiltCancel = !atomic_load(&textCapture) && (next.buttons & ~gamepadState.buttons & 2) != 0;   /* the game's B (Cancel) pressed, not a panel pick */
#endif
    int changed = next.buttons != gamepadState.buttons || next.lx != gamepadState.lx || next.ly != gamepadState.ly ||
                  next.rx != gamepadState.rx || next.ry != gamepadState.ry;
    gamepadState = next;
    gamepadRawLeftAt = rawAt; gamepadRawRightAt = rawRightAt; gamepadRawButtonsAt = rawButtonsAt;
    gamepadNativeLx = nativeLx; gamepadNativeLy = nativeLy; gamepadNativeRx = nativeRx; gamepadNativeRy = nativeRy;
    gamepadNativeButtons = nativeButtons; gamepadNativeTextButtons = nativePhysical & CONTROLLER_OWN_BUTTONS;
#endif
#endif
#endif
#endif
#endif
    pthread_mutex_unlock(&gamepadLock);
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (shotWait != UINT64_MAX)
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(shotWait + 20 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
    if (shotFire) {
        fprintf(stderr, "[totk-input] screenshot: %s held %d s\n", controller_physical_names[shotButton], CONTROLLER_SCREENSHOT_HOLD_MS / 1000);
        if (captureHook) captureHook();   /* the capture button's own path (screenshot.h screenshot_request) */
    }
    if (changed && combined.native.connected) awake_note_input();   /* the display stays awake while a controller is used */
}

/* Single-player offers controllers in connection order: a later pad can supply a sensor an
   earlier one lacks. In 2P only Mario's controller may drive the shared feedback backend. */
static void update_feedback_controllers(void) {
    pthread_mutex_lock(&gamepadLock);
    int split = twoPlayers;
    pthread_mutex_unlock(&gamepadLock);
    NSArray<GCController *> *targets = controllers;
    if (split) targets = seats[0] ? @[seats[0]] : @[];
    if ([targets isEqualToArray:feedbackControllers]) return;
    BOOL rebind = NO;
    for (GCController *pad in feedbackControllers) if (![targets containsObject:pad]) {
        runtime_feedback_detach(pad);
        rebind = YES;
    }
    for (GCController *pad in targets) {
        if (![feedbackControllers containsObject:pad]) rebind = YES;
        if (rebind) runtime_feedback_attach(pad);   /* restore later devices in their original order */
    }
    feedbackControllers = [targets copy];
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#if TARGET_OS_OSX
    if (changed && next.connected) awake_note_input();
#else
    (void)changed;
#endif
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    if (changed) {
        uint64_t trace = gamepad_game_trace_row();
        if (trace) fprintf(stderr, GAMEPAD_TRACE_TAG " %llu t=%llu mapped connected=%d physical=%#llx buttons=%#llx axes=%d,%d,%d,%d text_capture=%d\n",
                           (unsigned long long)trace, (unsigned long long)now, next.connected, (unsigned long long)physical,
                           (unsigned long long)next.buttons, next.lx, next.ly, next.rx, next.ry, atomic_load(&textCapture));
    }
#endif
    if (shotWait != UINT64_MAX)
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(shotWait + 20 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{ refresh_gamepads(); });
    if (shotFire) {
        fprintf(stderr, "[totk-input] screenshot: %s held %d s\n", controller_physical_names[shotButton], CONTROLLER_SCREENSHOT_HOLD_MS / 1000);
        if (captureHook) captureHook();   /* the capture button's own path (screenshot.h screenshot_request) */
    }
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (changed && combined.native.connected) awake_note_input();   /* the display stays awake while a controller is used */
}

/* Single-player offers controllers in connection order: a later pad can supply a sensor an
   earlier one lacks. In 2P only Mario's controller may drive the shared feedback backend. */
static void update_feedback_controllers(void) {
    pthread_mutex_lock(&gamepadLock);
    int split = twoPlayers;
    pthread_mutex_unlock(&gamepadLock);
    NSArray<GCController *> *targets = controllers;
    if (split) targets = seats[0] ? @[seats[0]] : @[];
    if ([targets isEqualToArray:feedbackControllers]) return;
    BOOL rebind = NO;
    for (GCController *pad in feedbackControllers) if (![targets containsObject:pad]) {
        runtime_feedback_detach(pad);
        rebind = YES;
    }
    for (GCController *pad in targets) {
        if (![feedbackControllers containsObject:pad]) rebind = YES;
        if (rebind) runtime_feedback_attach(pad);   /* restore later devices in their original order */
    }
    feedbackControllers = [targets copy];
#else
    if (changed && next.connected) awake_note_input();
#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE
    /* After the unlock: the tilt timer takes gamepadLock. The last controller gone: tilt mode ends, so the keyboard drives again. */
    if (tiltPressed) tilt_toggle("LB + LT");
    else if (!next.connected && atomic_load(&tiltMode)) tilt_toggle("controller disconnected");
    else if (atomic_load(&tiltMode) && !runtime_tilt_allowed())
        tilt_toggle("a controller with a gyro of its own is in use");   /* LB + LT is off for those too (runtime_tilt_allowed) */
    else if (tiltCancel && atomic_load(&tiltMode)) {
        uint64_t resetAt = runtime_now_ns() + TILT_RESET_NS;
        atomic_store(&tiltReset, resetAt ? resetAt : 1);
        fprintf(stderr, "[totk-input] tilt mode: B pressed, the controller turns back to flat in %.1f s\n", TILT_RESET_NS / 1e9);
    }
#endif
#endif
#endif
#endif
#endif
#endif
#endif
}

static void attach_gamepad(GCController *controller) {
    GCExtendedGamepad *pad = controller.extendedGamepad;
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    if (!pad) return;
    pad.valueChangedHandler = ^(GCExtendedGamepad *changed, GCControllerElement *element) {
        (void)changed; (void)element;
        refresh_gamepads();
    };
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    runtime_feedback_attach(controller);
#elif defined(GAME_LM3)
    if (!pad) return;
    pad.valueChangedHandler = ^(GCExtendedGamepad *changed, GCControllerElement *element) {
        (void)changed; (void)element;
        refresh_gamepads();
    };
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    /* The capture button takes this game's picture (runtime_capture_set_hook). macOS keeps a Share button for its own
       gesture -- a screenshot to the Desktop -- while a system gesture has it; asked off, the button reaches the game.
       A shortcut the player bound to it in System Settings > Game Center keeps it, and then it takes no picture. */
    GCControllerButtonInput *capture = pad.buttons[GCInputButtonShare];
    if (capture) {
        BOOL reserved = capture.isBoundToSystemGesture;
        capture.preferredSystemGestureState = GCSystemGestureStateDisabled;
        fprintf(stderr, "[totk-input] %s: the capture button (%s) saves a screenshot%s\n", (controller.vendorName ?: @"controller").UTF8String,
                capture.localizedName.UTF8String ?: "share", reserved ? "; macOS had a system gesture on it, asked off" : "");
    }
    runtime_feedback_attach(controller);
#elif defined(GAME_TOMODACHI)
    GCGamepad *legacy = pad ? nil : controller.gamepad;
    if (!pad && !legacy) {
        fprintf(stderr, "[totk-input] native controller %s (%s) has no gamepad profile (extended=%d gamepad=%d)\n",
                (controller.vendorName ?: @"unknown").UTF8String,
                (controller.productCategory ?: @"unknown").UTF8String,
                controller.extendedGamepad != nil, controller.gamepad != nil);
        return;
    }
    if (pad) {
        pad.valueChangedHandler = ^(GCExtendedGamepad *changed, GCControllerElement *element) {
            (void)changed; (void)element;
            refresh_gamepads();
        };
    } else {
        legacy.valueChangedHandler = ^(GCGamepad *changed, GCControllerElement *element) {
            (void)changed; (void)element;
            refresh_gamepads();
        };
    }
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), %s profile\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String,
            pad ? "extended" : "legacy");
    runtime_feedback_attach(controller);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (!pad || [controllers containsObject:controller]) return;
    if (!controllers) controllers = [NSMutableArray array];
    [controllers addObject:controller];
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    if (!pad) return;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    if (!pad) return;
#else
#if defined(GAME_KIRBY)
    if (!pad) return;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (!pad || [controllers containsObject:controller]) return;
    if (!controllers) controllers = [NSMutableArray array];
    [controllers addObject:controller];
#else
    if (!pad) return;
    __weak GCController *source = controller;
#endif
#endif
#endif
#endif
#endif
    pad.valueChangedHandler = ^(GCExtendedGamepad *changed, GCControllerElement *element) {
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        (void)changed; (void)element;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        (void)changed; (void)element;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
        (void)changed; (void)element;
#else
#if defined(GAME_KIRBY)
        (void)changed; (void)element;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        (void)changed; (void)element;
#else
        uint64_t trace = gamepad_game_trace_row();
        if (trace) {
            GCController *device = source;
            fprintf(stderr, GAMEPAD_TRACE_TAG " %llu t=%llu callback device=%p vendor=%s element=%s physical=%#llx axes=%g,%g,%g,%g background=%d\n",
                    (unsigned long long)trace, (unsigned long long)runtime_now_ns(), (__bridge void *)device,
                    (device.vendorName ?: @"unknown").UTF8String, (element.localizedName ?: @"unknown").UTF8String,
                    (unsigned long long)gamepad_buttons(changed, face_by_position(device)),
                    changed.leftThumbstick.xAxis.value, changed.leftThumbstick.yAxis.value,
                    changed.rightThumbstick.xAxis.value, changed.rightThumbstick.yAxis.value, runtime_gamepad_background_enabled());
        }
#endif
#endif
#endif
#endif
#endif
        refresh_gamepads();
    };
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    gamepad_attach_note(controller);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    runtime_feedback_attach(controller);
#elif defined(GAME_PSV)
    fprintf(stderr, "[psv-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    runtime_feedback_attach(controller);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    runtime_feedback_attach(controller);
#else
#if defined(GAME_KIRBY)
    fprintf(stderr, "[totk-input] native gamepad connected: %s (%s), face buttons by %s\n",
            (controller.vendorName ?: @"unknown").UTF8String,
            (controller.productCategory ?: @"unknown").UTF8String, face_by_position(controller) ? "position" : "label");
    runtime_feedback_attach(controller);
#else
    gamepad_attach_note(controller);
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    runtime_feedback_attach(controller);
#endif
#endif
#endif
#endif
#endif
#endif
    refresh_gamepads();
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    update_feedback_controllers();
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    update_feedback_controllers();
#endif
#endif
#endif
#endif
#endif
#endif
}

#if defined(GAME_MVDK)
/* Key 6 (runtime/input.c): the next type (auto -> Xbox -> PlayStation -> Switch); the held buttons are read again at once. */
int runtime_gamepad_type_cycle(void) {
    int type = gamepad_type_next(atomic_load(&controllerType));
    atomic_store(&controllerType, type);
    save_controller_type(type);
    fprintf(stderr, "[totk-input] controller type: %s (key 6)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the HUD (main thread): the picked type; *detected = what auto takes the first connected controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
#if TARGET_OS_OSX
    if (found < 0 && hidPad.present) found = GAMEPAD_TYPE_SWITCH;   /* the generic HID pads are Switch-style */
#endif
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_mouse_mode();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
    hid_pad_start();
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_LM3)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_settings_button();
    load_screenshot_button();
    dsu_start();   /* subscribe without taking motion away from native controllers */
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_TOMODACHI)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    fprintf(stderr, "[totk-input] native gamepads at start: %lu\n", (unsigned long)GCController.controllers.count);
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    /* 无线发现要等主 run loop 起来：runtime_gamepad_start 在 [NSApp run] 之前调用，直接扫可能永远扫不到。
       Wireless discovery needs the main run loop, which starts after this setup ([NSApp run]); starting the scan
       before that can make it never run. */
    dispatch_async(dispatch_get_main_queue(), ^{
        fprintf(stderr, "[totk-input] controller discovery started\n");
        [GCController startWirelessControllerDiscoveryWithCompletionHandler:^{
            NSUInteger n = GCController.controllers.count;
            fprintf(stderr, "[totk-input] controller discovery finished: %lu native gamepad(s); keyboard still works\n", (unsigned long)n);
        }];
    });
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
#elif defined(GAME_WONDER)
/* The settings panel (key 1, frontend.m): auto, Xbox, PlayStation or Switch; the held buttons are read again at once. */
int runtime_gamepad_type_set(int type) {
    if (type < GAMEPAD_TYPE_AUTO || type >= GAMEPAD_TYPE_COUNT) return atomic_load(&controllerType);
    if (type == atomic_load(&controllerType)) return type;
    atomic_store(&controllerType, type);
    save_controller_type(type);
    fprintf(stderr, "[totk-input] controller type: %s (settings)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the HUD (main thread): the picked type; *detected = what auto takes the first connected controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
#if TARGET_OS_OSX
    if (found < 0 && hidPad.present) found = GAMEPAD_TYPE_SWITCH;   /* the generic HID pads are Switch-style */
#endif
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_mouse_mode();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
    hid_pad_start();
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static void detach_gamepad(GCController *controller) {
    controller.extendedGamepad.valueChangedHandler = nil;
    [controllers removeObjectIdenticalTo:controller];
    for (int i = 0; i < 2; i++) if (seats[i] == controller) {
        forget_seat(i);
        seats[i] = nil;
    }
    gamepad_forget_raw(controller);
    refresh_gamepads();
    update_feedback_controllers();
}

int runtime_gamepad_set_players(int count) {
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_XC3)
/* The settings panel (key 1, frontend.m): auto, Xbox, PlayStation or Switch; the held buttons are read again at once. */
int runtime_gamepad_type_set(int type) {
    if (type < GAMEPAD_TYPE_AUTO || type >= GAMEPAD_TYPE_COUNT) return atomic_load(&controllerType);
    if (type == atomic_load(&controllerType)) return type;
    atomic_store(&controllerType, type);
    save_controller_type(type);
    fprintf(stderr, "[totk-input] controller type: %s (settings)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the HUD (main thread): the picked type; *detected = what auto takes the first connected controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
#if TARGET_OS_OSX
    if (found < 0 && hidPad.present) found = GAMEPAD_TYPE_SWITCH;   /* the generic HID pads are Switch-style */
#endif
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

/* For the HUD (main thread): the first controller's battery as a whole percent, -1 none or unknown. */
int runtime_gamepad_battery_percent(void) {
    for (GCController *controller in GCController.controllers)
        if (controller.battery && controller.battery.batteryState != GCDeviceBatteryStateUnknown)
            return (int)lroundf(controller.battery.batteryLevel * 100.0f);
    return -1;
}

/* Hardware keyboards (Magic Keyboard, Smart Keyboard, Bluetooth) feed the same virtual controller the Mac keyboard
   drives, with the macOS input.c key layout. iOS only: the Mac already gets the keyboard through the window
   (frontend.m keyDown/keyUp), and a second source there would fight it. Strictly additive on iOS: the GCController
   path below is untouched, the keyboard can be switched off with TOTK_KEYBOARD=off, and touch / a controller always
   remain available. */
#if TARGET_OS_IPHONE
static GCKeyboard *keyboardPad;
/* While UIKit's text field is up, the same physical keys type into it; they must not also drive the game. */
static volatile int keyboardPaused;
void runtime_keyboard_capture(int on) {
    if (on && !keyboardPaused) for (unsigned mac = 0; mac < 128; mac++) runtime_input_key(mac, 0);
    keyboardPaused = on;
}

static int mac_key_code(GCKeyCode code) {
    /* GCKeyCode values are extern const objects, not enum constants, so this cannot be a switch. */
    if (code == GCKeyCodeKeyA) return 0;           /* WASD: left stick, as on the Mac */
    if (code == GCKeyCodeKeyS) return 1;
    if (code == GCKeyCodeKeyD) return 2;
    if (code == GCKeyCodeKeyW) return 13;
    if (code == GCKeyCodeLeftArrow) return 123;    /* arrows: right stick */
    if (code == GCKeyCodeRightArrow) return 124;
    if (code == GCKeyCodeDownArrow) return 125;
    if (code == GCKeyCodeUpArrow) return 126;
    if (code == GCKeyCodeKeyF) return 3;           /* F/T/H/G: D-pad */
    if (code == GCKeyCodeKeyT) return 17;
    if (code == GCKeyCodeKeyH) return 4;
    if (code == GCKeyCodeKeyG) return 5;
    if (code == GCKeyCodeKeyJ) return 38;          /* J/K/I/U: face buttons */
    if (code == GCKeyCodeKeyK) return 40;
    if (code == GCKeyCodeKeyI) return 34;
    if (code == GCKeyCodeKeyU) return 32;
    if (code == GCKeyCodeKeyZ) return 6;           /* Z/C: stick clicks (runtime/input.c's bits 4/5) */
    if (code == GCKeyCodeKeyC) return 8;
    if (code == GCKeyCodeKeyQ) return 12;          /* Q/E: L/R */
    if (code == GCKeyCodeKeyE) return 14;
    if (code == GCKeyCodeLeftAlt || code == GCKeyCodeRightAlt) return 58;    /* Option: ZL */
    if (code == GCKeyCodeLeftShift || code == GCKeyCodeRightShift) return 56; /* Shift: ZR */
    if (code == GCKeyCodeReturnOrEnter) return 36;  /* Return: + */
    if (code == GCKeyCodeTab) return 48;            /* Tab / Esc: - */
    if (code == GCKeyCodeEscape) return 53;
    if (code == GCKeyCodeSpacebar) return 49;       /* Space: B, as on the Mac */
    return -1;
}
static void attach_keyboard(GCKeyboard *keyboard) {
    if (!keyboard) return;
    const char *mode = getenv("TOTK_KEYBOARD");
    if (mode && (!strcmp(mode, "off") || !strcmp(mode, "0"))) return;   /* "0": the Settings switch (main.m), as touch_pad.m reads it */
    keyboardPad = keyboard;
    keyboard.keyboardInput.keyChangedHandler = ^(GCKeyboardInput *input, GCControllerButtonInput *key, GCKeyCode code, BOOL pressed) {
        (void)input; (void)key;
        if (keyboardPaused) return;
        int mac = mac_key_code(code);
        if (mac >= 0) runtime_input_key((unsigned)mac, pressed);
    };
    fprintf(stderr, "[totk-input] hardware keyboard connected: %s\n", (keyboard.vendorName ?: @"keyboard").UTF8String);
}
static void detach_keyboard(GCKeyboard *keyboard) {
    if (keyboardPad == keyboard) {
        keyboard.keyboardInput.keyChangedHandler = nil;
        keyboardPad = nil;
    }
    /* Release every key on any keyboard disconnect: a held W/Space must not keep the game walking after the keyboard
       sleeps or is detached, and the notification's object is not guaranteed to be the one attached. */
    for (unsigned mac = 0; mac < 128; mac++) runtime_input_key(mac, 0);
    fprintf(stderr, "[totk-input] hardware keyboard disconnected\n");
}
#endif

void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_settings_button();
    load_mouse_mode();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
    hid_pad_start();
#if TARGET_OS_IPHONE
    [center addObserverForName:GCKeyboardDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_keyboard(notification.object); }];
    [center addObserverForName:GCKeyboardDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { detach_keyboard(notification.object); }];
    attach_keyboard(GCKeyboard.coalescedKeyboard);
#endif
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_PSV)
/* PSV_IGNORE_GAMEPAD=1 (test runs only): no controller is attached, so a controller lying on the desk or held by the
   owner does not steer a scripted run (2026-10-30: "user input (controller)" in a measurement run). */
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    { const char *e = getenv("PSV_IGNORE_GAMEPAD"); if (e && strcmp(e, "0")) { fprintf(stderr, "[psv] controllers ignored (PSV_IGNORE_GAMEPAD)\n"); return; } }
    load_controller_map();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[psv-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Key 6 (runtime/input.c): the next type (auto -> Xbox -> PlayStation -> Switch); the held buttons are read again at once. */
int runtime_gamepad_type_cycle(void) {
    int type = gamepad_type_next(atomic_load(&controllerType));
    atomic_store(&controllerType, type);
    save_controller_type(type);
    fprintf(stderr, "[totk-input] controller type: %s (key 6)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the HUD (main thread): the picked type; *detected = what auto takes the first connected controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
#if TARGET_OS_OSX
    if (found < 0 && hidPad.present) found = GAMEPAD_TYPE_SWITCH;   /* the generic HID pads are Switch-style */
#endif
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_mouse_mode();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
    hid_pad_start();
}

void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
#elif defined(GAME_ALC)
/* The settings panel (key 1, frontend.m): auto, Xbox, PlayStation or Switch; the held buttons are read again at once. */
int runtime_gamepad_type_set(int type) {
    if (type < GAMEPAD_TYPE_AUTO || type >= GAMEPAD_TYPE_COUNT) return atomic_load(&controllerType);
    if (type == atomic_load(&controllerType)) return type;
    atomic_store(&controllerType, type);
    save_controller_type(type);
    fprintf(stderr, "[totk-input] controller type: %s (settings)\n", gamepad_type_name(type));
    dispatch_async(dispatch_get_main_queue(), ^{
        for (GCController *controller in GCController.controllers)
            if (controller.extendedGamepad)
                fprintf(stderr, "[totk-input] %s: face buttons by %s\n", (controller.vendorName ?: @"unknown").UTF8String,
                        face_by_position(controller) ? "position" : "label");
        refresh_gamepads();
    });
    return type;
}

/* For the HUD (main thread): the picked type; *detected = what auto takes the first connected controller for, -1 none. */
int runtime_gamepad_type(int *detected) {
    int found = -1;
    for (GCController *controller in GCController.controllers)
        if (controller.extendedGamepad) { found = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String); break; }
#if TARGET_OS_OSX
    if (found < 0 && hidPad.present) found = GAMEPAD_TYPE_SWITCH;   /* the generic HID pads are Switch-style */
#endif
    if (detected) *detected = found;
    return atomic_load(&controllerType);
}

/* A Switch controller's battery from its own HID reports (gamepad_feedback.m): GameController reports a Joy-Con's
   level as 0 while it is charged. */
static _Atomic int hidBatteryPercent = -1, hidBatteryLeftPercent = -1;
void runtime_gamepad_hid_battery(int left, int percent) { atomic_store(left ? &hidBatteryLeftPercent : &hidBatteryPercent, percent); }
/* A paired Joy-Con set's left one, -1 none or unknown; runtime_gamepad_battery_percent is then the right one. */
int runtime_gamepad_battery_left_percent(void) { return atomic_load(&hidBatteryPercent) >= 0 ? atomic_load(&hidBatteryLeftPercent) : -1; }

/* For the HUD (main thread): the first controller's battery as a whole percent, -1 none or unknown. */
int runtime_gamepad_battery_percent(void) {
    int hid = atomic_load(&hidBatteryPercent);
    if (hid >= 0) return hid;
    if ((hid = atomic_load(&hidBatteryLeftPercent)) >= 0) return hid;   /* a left Joy-Con alone */
    for (GCController *controller in GCController.controllers)
        if (controller.battery && controller.battery.batteryState != GCDeviceBatteryStateUnknown)
            return (int)lroundf(controller.battery.batteryLevel * 100.0f);
    return -1;
}

/* Hardware keyboards (Magic Keyboard, Smart Keyboard, Bluetooth) feed the same virtual controller the Mac keyboard
   drives, with the macOS input.c key layout. iOS only: the Mac already gets the keyboard through the window
   (frontend.m keyDown/keyUp), and a second source there would fight it. Strictly additive on iOS: the GCController
   path below is untouched, the keyboard can be switched off with TOTK_KEYBOARD=off, and touch / a controller always
   remain available. */
#if TARGET_OS_IPHONE
static GCKeyboard *keyboardPad;
/* While UIKit's text field is up, the same physical keys type into it; they must not also drive the game. */
static volatile int keyboardPaused;
void runtime_keyboard_capture(int on) {
    if (on && !keyboardPaused) for (unsigned mac = 0; mac < 128; mac++) runtime_input_key(mac, 0);
    keyboardPaused = on;
}

static int mac_key_code(GCKeyCode code) {
    /* GCKeyCode values are extern const objects, not enum constants, so this cannot be a switch. */
    if (code == GCKeyCodeKeyA) return 0;           /* WASD: left stick, as on the Mac */
    if (code == GCKeyCodeKeyS) return 1;
    if (code == GCKeyCodeKeyD) return 2;
    if (code == GCKeyCodeKeyW) return 13;
    if (code == GCKeyCodeLeftArrow) return 123;    /* arrows: right stick */
    if (code == GCKeyCodeRightArrow) return 124;
    if (code == GCKeyCodeDownArrow) return 125;
    if (code == GCKeyCodeUpArrow) return 126;
    if (code == GCKeyCodeKeyF) return 3;           /* F/T/H/G: D-pad */
    if (code == GCKeyCodeKeyT) return 17;
    if (code == GCKeyCodeKeyH) return 4;
    if (code == GCKeyCodeKeyG) return 5;
    if (code == GCKeyCodeKeyJ) return 38;          /* J/K/I/U: face buttons */
    if (code == GCKeyCodeKeyK) return 40;
    if (code == GCKeyCodeKeyI) return 34;
    if (code == GCKeyCodeKeyU) return 32;
    if (code == GCKeyCodeKeyZ) return 6;           /* Z/C: stick clicks (runtime/input.c's bits 4/5) */
    if (code == GCKeyCodeKeyC) return 8;
    if (code == GCKeyCodeKeyQ) return 12;          /* Q/E: L/R */
    if (code == GCKeyCodeKeyE) return 14;
    if (code == GCKeyCodeLeftAlt || code == GCKeyCodeRightAlt) return 58;    /* Option: ZL */
    if (code == GCKeyCodeLeftShift || code == GCKeyCodeRightShift) return 56; /* Shift: ZR */
    if (code == GCKeyCodeReturnOrEnter) return 36;  /* Return: + */
    if (code == GCKeyCodeTab) return 48;            /* Tab / Esc: - */
    if (code == GCKeyCodeEscape) return 53;
    if (code == GCKeyCodeSpacebar) return 49;       /* Space: B, as on the Mac */
    return -1;
}
static void attach_keyboard(GCKeyboard *keyboard) {
    if (!keyboard) return;
    const char *mode = getenv("TOTK_KEYBOARD");
    if (mode && (!strcmp(mode, "off") || !strcmp(mode, "0"))) return;   /* "0": the Settings switch (main.m), as touch_pad.m reads it */
    keyboardPad = keyboard;
    keyboard.keyboardInput.keyChangedHandler = ^(GCKeyboardInput *input, GCControllerButtonInput *key, GCKeyCode code, BOOL pressed) {
        (void)input; (void)key;
        if (keyboardPaused) return;
        int mac = mac_key_code(code);
        if (mac >= 0) runtime_input_key((unsigned)mac, pressed);
    };
    fprintf(stderr, "[totk-input] hardware keyboard connected: %s\n", (keyboard.vendorName ?: @"keyboard").UTF8String);
}
static void detach_keyboard(GCKeyboard *keyboard) {
    if (keyboardPad == keyboard) {
        keyboard.keyboardInput.keyChangedHandler = nil;
        keyboardPad = nil;
    }
    /* Release every key on any keyboard disconnect: a held W/Space must not keep the game walking after the keyboard
       sleeps or is detached, and the notification's object is not guaranteed to be the one attached. */
    for (unsigned mac = 0; mac < 128; mac++) runtime_input_key(mac, 0);
    fprintf(stderr, "[totk-input] hardware keyboard disconnected\n");
}
#endif

void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    load_controller_type();
    load_settings_button();
    load_mouse_mode();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
    hid_pad_start();
#if TARGET_OS_IPHONE
    [center addObserverForName:GCKeyboardDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_keyboard(notification.object); }];
    [center addObserverForName:GCKeyboardDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { detach_keyboard(notification.object); }];
    attach_keyboard(GCKeyboard.coalescedKeyboard);
#endif
#else
#if defined(GAME_KIRBY)
void runtime_gamepad_start(void) {
    if (started) return;
    started = YES;
    load_controller_map();
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    [center addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) { attach_gamepad(notification.object); }];
    [center addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue
                   usingBlock:^(NSNotification *notification) {
                       GCController *controller = notification.object;
                       fprintf(stderr, "[totk-input] native gamepad disconnected: %s\n",
                               (controller.vendorName ?: @"unknown").UTF8String);
                       runtime_feedback_detach(controller);
                       refresh_gamepads();
                   }];
    for (GCController *controller in GCController.controllers) attach_gamepad(controller);
    [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil];
#else
static void detach_gamepad(GCController *controller) {
    controller.extendedGamepad.valueChangedHandler = nil;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    [controllers removeObjectIdenticalTo:controller];
    for (int i = 0; i < 2; i++) if (seats[i] == controller) {
        forget_seat(i);
        seats[i] = nil;
    }
#endif
    gamepad_forget_raw(controller);
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    runtime_feedback_detach(controller);
#endif
    refresh_gamepads();
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    update_feedback_controllers();
#endif
#endif
#endif
}

#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#else
#if defined(GAME_KIRBY)
void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    physicalPrev = 0;
    memset(tapUntil, 0, sizeof tapUntil);
    memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
int runtime_gamepad_set_players(int count) {
#else
void runtime_gamepad_clear(void) {
    runtime_feedback_quiet();
    gamepad_mapping_reset();
#endif
#endif
#endif
#endif
#endif
#endif
    pthread_mutex_lock(&gamepadLock);
#if defined(GAME_MVDK)
    gamepadState = (RuntimeGamepadState){0};
    player2State.buttons = 0; player2Edges = 0;
    gamepadRawLeftAt = 0;
    gamepadNativeLx = gamepadNativeLy = 0;
    pressedEdges = 0;
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_LM3)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0; textEdges = 0; textPad = (RuntimeGamepadState){0};
    settingsShortcutDown = settingsShortcutPending = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_WONDER)
    gamepadState = (RuntimeGamepadState){0};
    gamepadRawLeftAt = 0; gamepadRawRightAt = 0;
    gamepadNativeLx = gamepadNativeLy = 0;
    pressedEdges = 0; textEdges = 0; textPad = (RuntimeGamepadState){0};
    settingsShortcutDown = settingsShortcutPending = 0;
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    int split = count == 2 && samples[0].native.connected && samples[1].native.connected;
    if (split != twoPlayers) {
        twoPlayers = split;
        if (!split) shared = combined_sample(samples);   /* omit any input the guest cleared while split */
        memset(mappings, 0, sizeof mappings);
        uint64_t now = runtime_now_ns();
        for (int i = 0; i < 1 + split; i++) {
            const PadSample *src = split ? &samples[i] : &shared;
            mappings[i].physicalPrev = pad_state_at(src, now).buttons;   /* held across the change is not a new tap/toggle */
            map_buttons_at(&mappings[i], src, now);
        }
        dispatch_async(dispatch_get_main_queue(), ^{ update_feedback_controllers(); });
    }
    pthread_mutex_unlock(&gamepadLock);
    return 1 + split;
}

int runtime_gamepad_second_connected(void) {
    pthread_mutex_lock(&gamepadLock);
    int connected = twoPlayers && samples[1].native.connected;
    pthread_mutex_unlock(&gamepadLock);
    return connected;
}

void runtime_gamepad_clear_player(int player) {     /* -1: focus loss or shared 1P input */
    if (player != 1) runtime_feedback_quiet();
    pthread_mutex_lock(&gamepadLock);
    for (int i = 0; i < 2; i++) if (player < 0 || player == i) {
        mappings[i] = (PadMapping){0};
        samples[i] = (PadSample){.native.connected = samples[i].native.connected};
    }
    /* A single guest Npad release does not cancel physical input pending in the host settings panel. */
    if (player < 0) {
        samples[EXTRA_PADS] = (PadSample){.native.connected = samples[EXTRA_PADS].native.connected};
        shared = (PadSample){.native.connected = shared.native.connected};
        textEdges = 0;
        settingsShortcutDown = settingsShortcutPending = 0;
    }
    if (player != 1) {
        touchState = (RuntimeGamepadState){0};
        mouse_reset_locked();
    }
    pthread_mutex_unlock(&gamepadLock);
}
void runtime_gamepad_clear(void) { runtime_gamepad_clear_player(-1); }

#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_XC3)
    gamepadState = (RuntimeGamepadState){0};
    gamepadRawLeftAt = 0; gamepadRawRightAt = 0;
    gamepadNativeLx = gamepadNativeLy = 0;
    pressedEdges = 0; textEdges = 0; textPad = (RuntimeGamepadState){0};
    settingsShortcutDown = settingsShortcutPending = 0;
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#else
#if defined(GAME_BY3) || defined(GAME_XCX)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_ALC)
    gamepadState = (RuntimeGamepadState){0};
    gamepadRawLeftAt = 0; gamepadRawRightAt = 0;
    gamepadNativeLx = gamepadNativeLy = 0;
    pressedEdges = 0; textEdges = 0; textPad = (RuntimeGamepadState){0};
    settingsShortcutDown = settingsShortcutPending = 0;
    mouse_look_reset(&mouseLook); mouseRX = mouseRY = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#elif defined(GAME_DREAD)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone / iPad, ios/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#else
#if defined(GAME_KIRBY)
    gamepadState = (RuntimeGamepadState){0};
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
static RuntimeGamepadState touchState;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    int split = count == 2 && samples[0].native.connected && samples[1].native.connected;
    if (split != twoPlayers) {
        twoPlayers = split;
        if (!split) shared = combined_sample(samples);   /* omit any input the guest cleared while split */
        memset(mappings, 0, sizeof mappings);
        uint64_t now = runtime_now_ns();
        for (int i = 0; i < 1 + split; i++) {
            const PadSample *src = split ? &samples[i] : &shared;
            mappings[i].physicalPrev = pad_state_at(src, now).buttons;   /* held across the change is not a new tap/toggle */
            map_buttons_at(&mappings[i], src, now);
        }
        dispatch_async(dispatch_get_main_queue(), ^{ update_feedback_controllers(); });
    }
    pthread_mutex_unlock(&gamepadLock);
    return 1 + split;
}

int runtime_gamepad_second_connected(void) {
    pthread_mutex_lock(&gamepadLock);
    int connected = twoPlayers && samples[1].native.connected;
    pthread_mutex_unlock(&gamepadLock);
    return connected;
}

void runtime_gamepad_clear_player(int player) {     /* -1: focus loss or shared 1P input */
    if (player != 1) runtime_feedback_quiet();
    pthread_mutex_lock(&gamepadLock);
    for (int i = 0; i < 2; i++) if (player < 0 || player == i) {
        mappings[i] = (PadMapping){0};
        samples[i] = (PadSample){.native.connected = samples[i].native.connected};
    }
    /* A single guest Npad release does not cancel physical input pending in the host settings panel. */
    if (player < 0) {
        samples[EXTRA_PADS] = (PadSample){.native.connected = samples[EXTRA_PADS].native.connected};
        shared = (PadSample){.native.connected = shared.native.connected};
        textEdges = 0;
        settingsShortcutDown = settingsShortcutPending = 0;
    }
    if (player != 1) {
        touchState = (RuntimeGamepadState){0};
        mouse_reset_locked();
    }
#else
    physicalPrev &= ~(textPad.buttons & ~gamepadNativeTextButtons);
    gamepadState = (RuntimeGamepadState){0};
    gamepadRawLeftAt = 0; gamepadRawRightAt = 0; gamepadRawButtonsAt = 0;
    gamepadNativeLx = gamepadNativeLy = gamepadNativeRx = gamepadNativeRy = 0;
    gamepadNativeButtons = gamepadNativeTextButtons = 0;
    pressedEdges = 0; textEdges = 0; textPad = (RuntimeGamepadState){0};
    settingsShortcutDown = settingsShortcutPending = 0;
    captureDown = captureSeen = 0;   /* a button held at focus loss must not shoot on the way back */
    screenshotHold = (ControllerHold){0};   /* nor finish a screenshot hold */
#ifdef GAMEPAD_GAME_TOUCHPAD
    gamepad_game_touchpad_clear();   /* focus or UI capture changed, the device is still attached */
#endif
    mouse_reset_locked();
#endif
    pthread_mutex_unlock(&gamepadLock);
}
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
void runtime_gamepad_clear(void) { runtime_gamepad_clear_player(-1); }
#endif

#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
/* On-screen touch controls (iPhone, ios/app/Sources/touch_controls.m) feed a second state merged with the physical
   controllers: buttons are OR-ed (a tap shorter than one game frame is latched like a controller press), each stick
   axis takes the stronger value. */
#endif
#endif
#endif
#endif
#endif
#endif
void runtime_touch_pad_set(const RuntimeGamepadState *s) {
    pthread_mutex_lock(&gamepadLock);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    pressedEdges |= s->buttons & ~touchState.buttons;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    mappings[0].pressedEdges |= s->buttons & ~touchState.buttons;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    pressedEdges |= s->buttons & ~touchState.buttons;
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    pressedEdges |= s->buttons & ~touchState.buttons;
#else
#if defined(GAME_KIRBY)
    pressedEdges |= s->buttons & ~touchState.buttons;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    mappings[0].pressedEdges |= s->buttons & ~touchState.buttons;
#else
    pressedEdges |= s->buttons & ~touchState.buttons;
#endif
#endif
#endif
#endif
#endif
#endif
    touchState = *s;
    pthread_mutex_unlock(&gamepadLock);
}

#if defined(GAME_MVDK)
void runtime_gamepad_read_player2(RuntimeGamepadState *out) {   /* runtime/input.c: controller No. 2 */
    pthread_mutex_lock(&gamepadLock);
    *out = player2State; out->buttons |= player2Edges; player2Edges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_gamepad_player2_connected(void) { pthread_mutex_lock(&gamepadLock); int c = player2State.connected; pthread_mutex_unlock(&gamepadLock); return c; }

void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        out->lx = gamepadNativeLx; out->ly = gamepadNativeLy;
    }
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    out->rx = stronger_axis(out->rx, mouseRX); out->ry = stronger_axis(out->ry, mouseRY);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_LM3)
/* Cheats: the held buttons without consuming the press edges the game's next read still has to see. */
uint64_t runtime_gamepad_held(void) {
    pthread_mutex_lock(&gamepadLock);
    uint64_t b = gamepadState.buttons | touchState.buttons;
    pthread_mutex_unlock(&gamepadLock);
    return b;
}
/* The settings panel's controller shortcut (settings_controller_start: on while the window lives; off while a box waits
   for a controller button, which may be the shortcut's). */
void runtime_gamepad_settings_enable(int enabled) {
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutEnabled = !!enabled;
    settingsShortcutPending = 0;
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());   /* one held through this waits for a new press */
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_gamepad_settings_requested(void) {
    pthread_mutex_lock(&gamepadLock);
    int requested = settingsShortcutPending; settingsShortcutPending = 0;
    pthread_mutex_unlock(&gamepadLock);
    return requested;
}
/* 1: the panel or the text entry bar owns the controller (the game reads a released one); 0: back to the game once
   everything is released. */
void runtime_gamepad_text_capture(int on) {
    pthread_mutex_lock(&gamepadLock);
    textCapture = on ? 1 : 2;
    textEdges = pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
    /* UI actions must not start gameplay tap/toggle bindings. */
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
    refresh_gamepads();
}
/* The physical buttons (controller_map.h order) held or pressed since the last read, and the sticks, for the panel. */
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = textPad; out->buttons |= textEdges; textEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    if (textCapture) {
        if (textCapture == 2 && !textPad.buttons && !textPad.lx && !textPad.ly && !textPad.rx && !textPad.ry) textCapture = 0;
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_ORI)
/* Cheats: the held buttons without consuming the press edges the game's next read still has to see. */
uint64_t runtime_gamepad_held(void) {
    pthread_mutex_lock(&gamepadLock);
    uint64_t b = gamepadState.buttons | touchState.buttons;
    pthread_mutex_unlock(&gamepadLock);
    return b;
}
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_WONDER)
void runtime_gamepad_settings_enable(int enabled) {
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutEnabled = !!enabled;
    settingsShortcutPending = 0;
    settingsShortcutDown = (textPad.buttons & SETTINGS_CHORD) == SETTINGS_CHORD;
    settingsChordSince = runtime_now_ns(); settingsChordFired = 0;   /* a chord held through this counts from now */
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_gamepad_settings_requested(void) {
    pthread_mutex_lock(&gamepadLock);
    int requested = settingsShortcutPending; settingsShortcutPending = 0;
    uint64_t now = runtime_now_ns();
    if (settingsShortcutEnabled && settingsShortcutDown && !settingsChordFired && now >= settingsChordSince && now - settingsChordSince >= SETTINGS_HOLD_NS) {
        settingsChordFired = requested = 1;
        if (!textCapture) textCapture = 2;   /* from here the game no longer gets the chord, until it is released */
    }
    pthread_mutex_unlock(&gamepadLock);
    return requested;
}
void runtime_gamepad_text_capture(int on) {
    pthread_mutex_lock(&gamepadLock);
    textCapture = on ? 1 : 2;
    textEdges = pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
    /* UI actions must not start persistent gameplay tap/toggle bindings. */
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
    refresh_gamepads();
}
int runtime_gamepad_game_input(void) { return !atomic_load(&textCapture); }   /* the bow thread (gamepad_feedback.m) */
/* Keep the Switch HID fallback's expiry identical for the UI and the game. gamepadLock held. */
static RuntimeGamepadState text_state_locked(void) {
    RuntimeGamepadState state = textPad;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        state.lx = gamepadNativeLx; state.ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the right stick's HID fallback too (after PR #844) */
        state.rx = gamepadNativeRx; state.ry = gamepadNativeRy;
    }
    return state;
}
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = text_state_locked(); out->buttons |= textEdges; textEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        out->lx = gamepadNativeLx; out->ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the HID reports stopped: GameController's right stick */
        out->rx = gamepadNativeRx; out->ry = gamepadNativeRy;
    }
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    out->rx = stronger_axis(out->rx, mouseRX); out->ry = stronger_axis(out->ry, mouseRY);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    if (textCapture) {
        RuntimeGamepadState held = text_state_locked();
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry)
            textCapture = 0;
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
    pthread_mutex_unlock(&gamepadLock);
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
void runtime_gamepad_text_capture(int on) {
    pthread_mutex_lock(&gamepadLock);
    textCapture = on ? 1 : 2;
    textEdges = 0;
    memset(mappings, 0, sizeof mappings);
    pthread_mutex_unlock(&gamepadLock);
    refresh_gamepads();
}
/* Keep the Switch HID fallback's expiry identical for the UI and the game. gamepadLock held. */
static RuntimeGamepadState text_state_locked(void) {
    uint64_t now = runtime_now_ns();
    if (shared.buttonsAt && !switch_buttons_is_fresh(shared.buttonsAt, now)) {
        textEdges &= ~((shared.rawButtons & ~shared.native.buttons) & 0x1ffffu);
        shared.buttonsAt = 0;
        shared.rawButtons = 0;
    }
    RuntimeGamepadState state = pad_state_at(&shared, now);
    state.buttons &= 0x1ffffu;
    return state;
}
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = text_state_locked(); out->buttons |= textEdges; textEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
void runtime_gamepad_read_player(int player, RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    const PadSample *src = twoPlayers ? &samples[player] : &shared;
    uint64_t now = runtime_now_ns();
    *out = pad_state_at(src, now);
    if (mappings[player].buttonsAt && !switch_buttons_is_fresh(mappings[player].buttonsAt, now)) {
        map_buttons_at(&mappings[player], src, now);
    }
    out->buttons = mappings[player].buttons | mappings[player].pressedEdges;
    mappings[player].pressedEdges = 0;
    if (player == 0) {
        merge_pad(out, &touchState);
        mouse_stick_merge_locked(out);
    }
    if (textCapture) {
        RuntimeGamepadState held = text_state_locked();
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry) {
            textCapture = 0;
            mappings[0].pressedEdges = mappings[1].pressedEdges = 0;
        }
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
    pthread_mutex_unlock(&gamepadLock);
}

void runtime_gamepad_read(RuntimeGamepadState *out) { runtime_gamepad_read_player(0, out); }
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_XC3)
void runtime_gamepad_settings_enable(int enabled) {
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutEnabled = !!enabled;
    settingsShortcutPending = 0;
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());   /* one held through this waits for a new press */
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_gamepad_settings_requested(void) {
    pthread_mutex_lock(&gamepadLock);
    int requested = settingsShortcutPending; settingsShortcutPending = 0;
    pthread_mutex_unlock(&gamepadLock);
    return requested;
}
void runtime_gamepad_text_capture(int on) {
    pthread_mutex_lock(&gamepadLock);
    textCapture = on ? 1 : 2;
    textEdges = pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
    /* UI actions must not start persistent gameplay tap/toggle bindings. */
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
    refresh_gamepads();
}
int runtime_gamepad_game_input(void) { return !atomic_load(&textCapture); }   /* the bow thread (gamepad_feedback.m) */
/* Keep the Switch HID fallback's expiry identical for the UI and the game. gamepadLock held. */
static RuntimeGamepadState text_state_locked(void) {
    RuntimeGamepadState state = textPad;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        state.lx = gamepadNativeLx; state.ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the right stick's HID fallback too (after PR #844) */
        state.rx = gamepadNativeRx; state.ry = gamepadNativeRy;
    }
    return state;
}
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = text_state_locked(); out->buttons |= textEdges; textEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        out->lx = gamepadNativeLx; out->ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the HID reports stopped: GameController's right stick */
        out->rx = gamepadNativeRx; out->ry = gamepadNativeRy;
    }
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    out->rx = stronger_axis(out->rx, mouseRX); out->ry = stronger_axis(out->ry, mouseRY);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    if (textCapture) {
        RuntimeGamepadState held = text_state_locked();
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry)
            textCapture = 0;
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    out->rx = stronger_axis(out->rx, mouseRX); out->ry = stronger_axis(out->ry, mouseRY);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#else
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
void runtime_gamepad_read(RuntimeGamepadState *out) {
#elif defined(GAME_ALC)
void runtime_gamepad_settings_enable(int enabled) {
    pthread_mutex_lock(&gamepadLock);
    settingsShortcutEnabled = !!enabled;
    settingsShortcutPending = 0;
    settingsShortcutDown = settings_trigger_down(textPad.buttons, settings_trigger());   /* one held through this waits for a new press */
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_gamepad_settings_requested(void) {
    pthread_mutex_lock(&gamepadLock);
    int requested = settingsShortcutPending; settingsShortcutPending = 0;
    pthread_mutex_unlock(&gamepadLock);
    return requested;
}
void runtime_gamepad_text_capture(int on) {
#else
#if defined(GAME_KIRBY)
void runtime_gamepad_read(RuntimeGamepadState *out) {
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
/* 1: the panel or the text entry bar owns the controller (the game reads a released one); 0: back to the game once
   everything is released. */
#endif
void runtime_gamepad_text_capture(int on) {
#endif
#endif
    pthread_mutex_lock(&gamepadLock);
#if defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
#elif defined(GAME_ALC)
    textCapture = on ? 1 : 2;
    textEdges = pressedEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
    /* UI actions must not start persistent gameplay tap/toggle bindings. */
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn);
    memset(toggleMoved, 0, sizeof toggleMoved);
    refresh_gamepads();
}
int runtime_gamepad_game_input(void) { return !atomic_load(&textCapture); }   /* the bow thread (gamepad_feedback.m) */
/* Keep the Switch HID fallback's expiry identical for the UI and the game. gamepadLock held. */
static RuntimeGamepadState text_state_locked(void) {
    RuntimeGamepadState state = textPad;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        state.lx = gamepadNativeLx; state.ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the right stick's HID fallback too (after PR #844) */
        state.rx = gamepadNativeRx; state.ry = gamepadNativeRy;
    }
    return state;
}
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = text_state_locked(); out->buttons |= textEdges; textEdges = 0;
    pthread_mutex_unlock(&gamepadLock);
}
void runtime_gamepad_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = gamepadState;
    if (gamepadRawLeftAt && runtime_now_ns() - gamepadRawLeftAt > 250000000ULL) {
        out->lx = gamepadNativeLx; out->ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && runtime_now_ns() - gamepadRawRightAt > 250000000ULL) {   /* the HID reports stopped: GameController's right stick */
        out->rx = gamepadNativeRx; out->ry = gamepadNativeRy;
    }
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    out->rx = stronger_axis(out->rx, mouseRX); out->ry = stronger_axis(out->ry, mouseRY);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
    if (textCapture) {
        RuntimeGamepadState held = text_state_locked();
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry)
            textCapture = 0;
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
    pthread_mutex_unlock(&gamepadLock);
}
#else
#if defined(GAME_KIRBY)
    *out = gamepadState;
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    if (touchState.connected) out->connected = 1;
    pressedEdges = 0;
#else
    textCapture = on ? 1 : 2;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    textEdges = 0;
    memset(mappings, 0, sizeof mappings);
#else
    textEdges = pressedEdges = 0;
    /* UI actions must not start persistent gameplay tap/toggle bindings. */
    memset(tapUntil, 0, sizeof tapUntil); memset(toggleOn, 0, sizeof toggleOn); memset(toggleMoved, 0, sizeof toggleMoved);
#endif
    pthread_mutex_unlock(&gamepadLock);
    refresh_gamepads();
}
/* Keep the Switch HID fallback's expiry identical for the UI and the game. gamepadLock held. */
static RuntimeGamepadState text_state_locked(void) {
    uint64_t now = runtime_now_ns();
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (shared.buttonsAt && !switch_buttons_is_fresh(shared.buttonsAt, now)) {
        textEdges &= ~((shared.rawButtons & ~shared.native.buttons) & 0x1ffffu);
        shared.buttonsAt = 0;
        shared.rawButtons = 0;
    }
    RuntimeGamepadState state = pad_state_at(&shared, now);
    state.buttons &= 0x1ffffu;
#else
    expire_raw_buttons_locked(now);
    RuntimeGamepadState state = textPad;
    if (gamepadRawLeftAt && (now < gamepadRawLeftAt || now - gamepadRawLeftAt > 250000000ULL)) {
        state.lx = gamepadNativeLx; state.ly = gamepadNativeLy;
    }
    if (gamepadRawRightAt && (now < gamepadRawRightAt || now - gamepadRawRightAt > 250000000ULL)) {   /* the right stick's HID fallback too (after PR #844) */
        state.rx = gamepadNativeRx; state.ry = gamepadNativeRy;
    }
#endif
    return state;
}
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
/* The physical buttons (controller_map.h order) held or pressed since the last read, and the sticks, for the panel. */
#endif
void runtime_gamepad_text_read(RuntimeGamepadState *out) {
    pthread_mutex_lock(&gamepadLock);
    *out = text_state_locked(); out->buttons |= textEdges; textEdges = 0;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    gamepad_game_merge(out, 1);   /* the settings panel and the text keyboard: the game's other pads by name (zeldaVR's Quest) */
#endif
    pthread_mutex_unlock(&gamepadLock);
}
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
void runtime_gamepad_read_player(int player, RuntimeGamepadState *out) {
#else
void runtime_gamepad_read(RuntimeGamepadState *out) {
#endif
    pthread_mutex_lock(&gamepadLock);
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    const PadSample *src = twoPlayers ? &samples[player] : &shared;
    uint64_t now = runtime_now_ns();
    *out = pad_state_at(src, now);
    if (mappings[player].buttonsAt && !switch_buttons_is_fresh(mappings[player].buttonsAt, now)) {
        map_buttons_at(&mappings[player], src, now);
    }
    out->buttons = mappings[player].buttons | mappings[player].pressedEdges;
    mappings[player].pressedEdges = 0;
    if (player == 0) {
        merge_pad(out, &touchState);
        mouse_stick_merge_locked(out);
#else
    uint64_t now = runtime_now_ns();
    expire_raw_buttons_locked(now);
    *out = gamepadState;
    if (gamepadRawLeftAt && (now < gamepadRawLeftAt || now - gamepadRawLeftAt > 250000000ULL)) {
        out->lx = gamepadNativeLx; out->ly = gamepadNativeLy;
#endif
    }
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    if (gamepadRawRightAt && (now < gamepadRawRightAt || now - gamepadRawRightAt > 250000000ULL)) {   /* the HID reports stopped: GameController's right stick */
        out->rx = gamepadNativeRx; out->ry = gamepadNativeRy;
    }
    out->buttons |= touchState.buttons | pressedEdges;
    out->lx = stronger_axis(out->lx, touchState.lx); out->ly = stronger_axis(out->ly, touchState.ly);
    out->rx = stronger_axis(out->rx, touchState.rx); out->ry = stronger_axis(out->ry, touchState.ry);
    mouse_stick_merge_locked(out);
    if (touchState.connected) out->connected = 1;
    gamepad_game_merge(out, 0);   /* the game's other pads, merged like the touch screen (zeldaVR's Quest 3 controllers) */
    pressedEdges = 0;
#endif
    if (textCapture) {
        RuntimeGamepadState held = text_state_locked();
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry) {
#else
        if (textCapture == 2 && !held.buttons && !held.lx && !held.ly && !held.rx && !held.ry)
#endif
            textCapture = 0;
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
            mappings[0].pressedEdges = mappings[1].pressedEdges = 0;
        }
#endif
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
#if defined(GAME_OOT) && TARGET_OS_IPHONE
    if (atomic_load_explicit(&g_oot_panel_open, memory_order_acquire)) {
        *out = (RuntimeGamepadState){.connected = out->connected};
    }
#endif
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
    uint64_t trace = gamepad_game_trace_row();
    if (trace) fprintf(stderr, GAMEPAD_TRACE_TAG " %llu t=%llu read connected=%d buttons=%#llx axes=%d,%d,%d,%d text_capture=%d\n",
                       (unsigned long long)trace, (unsigned long long)runtime_now_ns(), out->connected, (unsigned long long)out->buttons,
                       out->lx, out->ly, out->rx, out->ry, atomic_load(&textCapture));
#endif
#endif
    pthread_mutex_unlock(&gamepadLock);
}
#if defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)

void runtime_gamepad_read(RuntimeGamepadState *out) { runtime_gamepad_read_player(0, out); }
#endif
#endif
#endif
#endif
#endif
#endif
