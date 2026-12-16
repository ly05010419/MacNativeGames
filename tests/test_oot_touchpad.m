/* Exercise the note wait and gamepad merge with a synthetic action and surface. */
#import <GameController/GameController.h>
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <assert.h>
#include <stdatomic.h>
#include "runtime.h"
#include "controller_map.h"
#include "gamepad_layout.h"
#include "oot_vr_hooks.h"

static uint32_t action[9];
static uint64_t now = 1000000000;
static uint64_t oot_vr_now(void) { return now; }
static int oot_vr_safe_read(uintptr_t at, void *out, size_t size) {
    if (at < (uintptr_t)action || at + size > (uintptr_t)action + sizeof action) return 0;
    memcpy(out, (void *)at, size);
    return 1;
}
/* The VR inventory check stays off. */
static _Atomic int oot_scene_opt[7];
static uint8_t *oot_vr_base;
enum { OOT_POUCH_MANAGER_SLOT = 0, OOT_POUCH_COUNT = 0 };
#include "oot_vr_ocarina.h"
static void wait_for(unsigned kind) {
    oot_hook_regs r = {0};
    r.x[0] = (uintptr_t)action;
    action[6] = 2;
    action[8] = kind;
    oot_ocarina_tick(&r);
}

static pthread_mutex_t gamepadLock = PTHREAD_MUTEX_INITIALIZER;
static RuntimeGamepadState gamepadState;
static int capture;
static uint64_t keyboard;
int runtime_gamepad_game_input(void) { return !capture; }
uint64_t runtime_keyboard_buttons(void) { return keyboard; }
#include "gamepad_game.h"

static BOOL chinese;
static NSString *settings_text(const char *zh, const char *en) { return @(chinese ? zh : en); }
#include "oot_touchpad_guide.h"

enum { A = 1, B = 2, X = 4, Y = 8, L = 64, R = 128, ZL = 256, UP = 8192 };
static void touch(float x, float y) { gamepad_game_touchpad_update((GamepadTouchpad){1, 0, x, y}); }
static uint64_t read_pad(uint64_t physical, int panel) {
    RuntimeGamepadState pad = {.buttons = physical};
    gamepad_game_merge(&pad, panel);
    return pad.buttons;
}

static void check_map(NSSize size) {
    OotTouchpadMap *map = [[OotTouchpadMap alloc] initWithFrame:(NSRect){NSZeroPoint, size}];
    const float x[] = {0, -.68f, 0, .72f, -.5f, .5f};
    const float y[] = {0, .5f, .5f, .5f, -.5f, -.5f};
    NSArray *names = @[@"", @"B4", @"D5", @"A4", @"D4", @"F4"];
    NSArray *symbols = @[@"", @"□", @"△", @"○", @"L1", @"R1"];
    const int buttons[] = {-1, 2, 3, 1, 6, 7};
    uint16_t mapping[CONTROLLER_BUTTONS]; uint8_t modes[CONTROLLER_BUTTONS];
    controller_map_default(mapping, modes);
    capture = 1;
    for (int z = OOT_NO_NOTE+1; z < OOT_NOTE_COUNT; z++) {
        touch(x[z], y[z]);
        RuntimeOotTouchpadPreview p = runtime_oot_touchpad_preview();
        [map showTouch:p];
        assert(p.zone == z && p.x == x[z] && p.y == y[z]);
        assert(!map.contact.hidden && NSPointInRect(map.contact.position, oot_note_box(map.padBounds, z)));
        assert([map.reading containsString:names[z]] && [map.accessibilityLabel containsString:symbols[z]]);
        assert([@(oot_notes[z].symbol) isEqualToString:symbols[z]] && oot_notes[z].button == buttons[z]);
        OotTouchpad note = {0};
        oot_touch_sample(&note, x[z], y[z], 1);
        assert(oot_touch_read(&note, 1, 0) == mapping[buttons[z]]);
        assert(read_pad(0, 0) == 0);  /* silent while Settings captures input */
    }
    touch(.7f, .5f); [map showTouch:runtime_oot_touchpad_preview()];
    CGPoint old = map.contact.position;
    map.needsDisplay = NO;
    touch(.9f, .8f); [map showTouch:runtime_oot_touchpad_preview()];
    assert(map.contact.position.x > old.x && map.contact.position.y > old.y && !map.needsDisplay);
    touch(.32f, .5f); [map showTouch:runtime_oot_touchpad_preview()];
    assert(map.zone == OOT_A4 && map.contact.position.x < NSMaxX(oot_note_box(map.padBounds, OOT_D5)));  /* hysteresis */
    touch(0, 0); [map showTouch:runtime_oot_touchpad_preview()];
    assert(map.contact.hidden && !map.zone);
    gamepad_game_touchpad_update((GamepadTouchpad){0});
    [map showTouch:runtime_oot_touchpad_preview()];
    assert(map.contact.hidden && map.zone == -1);
    NSString *guide = oot_fingering(&oot_songs[0]);
    assert([guide containsString:chinese ? @"左上" : @"Top left"] && [guide containsString:@"□"]);
    assert([guide containsString:chinese ? @"中上" : @"Top middle"] && [guide containsString:@"△"]);
    assert([guide containsString:chinese ? @"右上" : @"Top right"] && [guide containsString:@"○"]);
    assert([guide hasSuffix:@"× 2"]);
    NSArray *scores = @[@"← ↑ → ← ↑ →", @"↑ ← → ↑ ← →", @"↓ → ← ↓ → ←",
                        @"→ ↓ ↑ → ↓ ↑", @"→ A ↓ → A ↓", @"A ↓ ↑ A ↓ ↑"];
    assert(scores.count == sizeof oot_songs / sizeof *oot_songs);
    for (NSUInteger i = 0; i < scores.count; i++)
        assert([oot_score(&oot_songs[i]) isEqualToString:scores[i]]);
    capture = 0;
}

int main(void) {
    assert(!oot_ocarina_calc() && !runtime_oot_note_wait());
    wait_for(13); assert(!runtime_oot_note_wait());   /* dialogue */
    wait_for(2); assert(runtime_oot_note_wait());     /* lesson */
    now += 150000000;
    assert(!runtime_oot_note_wait());   /* wait no longer being updated */
    assert(runtime_oot_touchpad_enabled() && runtime_oot_touchpad_preview().zone == -1);
    GamepadTouchpad sample = {0};
    gamepad_game_touchpad_sample(&sample, (GCExtendedGamepad *)[NSObject new]);  /* non-DualSense profile */
    gamepad_game_touchpad_update(sample);
    assert(!runtime_oot_touchpad_active() && runtime_oot_touchpad_preview().zone == -1);
    touch(0, 0); assert(runtime_oot_touchpad_active() && runtime_oot_touchpad_preview().zone == 0);  /* connected, no finger */
    touch(-.6f, .5f); assert(read_pad(0, 0) == 0);
    wait_for(1);
    touch(-.5f, .6f); assert(read_pad(0, 0) == 0);   /* resting before the wait */
    touch(0, 0);
    touch(-.7f, -.6f); assert(read_pad(0, 0) == L && read_pad(0, 0) == L);
    touch(.02f, -.5f); assert(read_pad(0, 0) == L);   /* lower half seam */
    touch(.75f, -.5f); assert(read_pad(0, 0) == R);
    touch(.75f, .02f); assert(read_pad(0, 0) == R);   /* horizontal seam */
    touch(.75f, .6f); assert(read_pad(0, 0) == A);     /* circle at top right */
    touch(.31f, .6f); assert(read_pad(0, 0) == A);
    touch(0, .6f); assert(read_pad(0, 0) == X);
    touch(-.37f, .6f); assert(read_pad(0, 0) == X);
    touch(-.7f, .6f); assert(read_pad(UP, 0) == (Y | UP));
    touch(0, 0); assert(read_pad(0, 0) == 0);
    touch(-.35f, .6f); touch(0, 0);   /* a short tap */
    assert(read_pad(0, 1) == 0 && read_pad(0, 0) == Y && read_pad(0, 0) == 0);
    for (int repeat = 0; repeat < 2; repeat++) {
        touch(-.7f, .5f); assert(read_pad(0, 0) == Y);
        touch(0, .5f); assert(read_pad(0, 0) == X);
        touch(.7f, .5f); assert(read_pad(0, 0) == A);
        touch(0, 0); assert(read_pad(0, 0) == 0);
    }
    touch(-1, -1); touch(1, 1); assert(read_pad(0, 0) == A);
    action[8] = 13; /* the same running action is already a dialogue before its next tick */
    assert(read_pad(0, 0) == 0);
    wait_for(1); assert(read_pad(0, 0) == 0);   /* a held finger must not re-arm */
    touch(0, 0); touch(1, 1); assert(read_pad(0, 0) == A);
    action[6] = 0; assert(read_pad(0, 0) == 0);   /* action ended before timeout */
    wait_for(1); assert(read_pad(0, 0) == 0);
    touch(0, 0); touch(.6f, .6f);
    assert(read_pad(B, 0) == B && read_pad(0, 0) == 0);
    touch(0, 0); touch(.6f, .6f); assert(read_pad(ZL, 0) == ZL);
    touch(0, 0); touch(.6f, .6f); assert(read_pad(L, 0) == L);
    keyboard = R; touch(0, 0); touch(.6f, .6f); assert(read_pad(0, 0) == 0);
    keyboard = 0; touch(0, 0); capture = 1;
    touch(.1f, -.6f); assert(runtime_oot_touchpad_preview().zone == OOT_F4 && read_pad(0, 0) == 0);
    capture = 0; assert(read_pad(0, 0) == 0);
    touch(0, 0); touch(.6f, .6f);
    gamepad_game_touchpad_update((GamepadTouchpad){1, 1, .6f, .6f});
    assert(read_pad(0, 0) == 0);
    touch(0, 0); touch(.6f, .6f);
    runtime_oot_touchpad_set(0); assert(!runtime_oot_touchpad_active() && read_pad(0, 0) == 0);
    runtime_oot_touchpad_set(1); assert(runtime_oot_touchpad_active() && read_pad(0, 0) == 0);
    touch(0, 0); touch(.6f, .6f);
    gamepad_game_touchpad_clear();   /* focus loss */
    assert(read_pad(0, 0) == 0 && runtime_oot_touchpad_preview().zone == 0);
    touch(.6f, .6f);
    assert(read_pad(0, 0) == 0);   /* returning to the window with the same finger down */
    gamepad_game_touchpad_clear();
    touch(0, 0); touch(.6f, .6f); assert(read_pad(0, 0) == A);
    gamepad_game_touchpad_update((GamepadTouchpad){0});   /* unplug */
    assert(read_pad(0, 0) == 0 && !runtime_oot_touchpad_active() && runtime_oot_touchpad_preview().zone == -1);
    touch(.6f, .6f); assert(read_pad(0, 0) == A);   /* fresh contact on a new controller */
    @autoreleasepool {
        chinese = YES; check_map(NSMakeSize(712, 154));
        chinese = NO; check_map(NSMakeSize(572, 102));
    }
    return 0;
}
