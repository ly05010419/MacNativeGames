/* Ocarina of Time's own part of the controller input: the hooks the shared runtime/gamepad.m and gamepad_core.h call
   (shared/README.md). Included once, by gamepad.m, after its state (gamepadState) and before gamepad_core.h. */
#ifndef OOT_GAMEPAD_GAME_H
#define OOT_GAMEPAD_GAME_H
#if TARGET_OS_OSX
#include "gamepad_prompts.h"
#include "oot_touchpad.h"

/* Sample the first contact across the connected DualSenses on the main
   queue. The physical click stays with controls.txt and screenshot hold. */
#define GAMEPAD_GAME_TOUCHPAD 1
typedef struct { int connected, click; float x, y; } GamepadTouchpad;
static inline void gamepad_game_touchpad_sample(GamepadTouchpad *t, GCExtendedGamepad *pad) {
    if (t->x || t->y || ![pad isKindOfClass:GCDualSenseGamepad.class]) return;
    GCDualSenseGamepad *ds = (GCDualSenseGamepad *)pad;
    *t = (GamepadTouchpad){ 1, ds.touchpadButton.isPressed, ds.touchpadPrimary.xAxis.value, ds.touchpadPrimary.yAxis.value };
}

/* gamepadLock protects the contact, its short tap and the settings preview.
   The note-wait hook only needs the two flags, never the controller lock. */
static OotTouchpad ootTouch;
static _Atomic int ootTouchConnected, ootTouchEnabled = 1;
int runtime_oot_touchpad_active(void) { return ootTouchConnected && ootTouchEnabled; }
static inline void gamepad_game_touchpad_clear(void) {
    /* Losing focus cancels the note. The same held finger must lift before playing again. */
    ootTouch = (OotTouchpad){ .blocked = ootTouch.down || ootTouch.blocked };
}
static inline void gamepad_game_touchpad_update(GamepadTouchpad t) {
    atomic_store_explicit(&ootTouchConnected, t.connected, memory_order_relaxed);
    if (!t.connected) { ootTouch = (OotTouchpad){0}; return; }
    if (!t.x && !t.y && !ootTouch.down && !ootTouch.pending && !ootTouch.blocked) return;
    int playing = ootTouchEnabled && !t.click && runtime_gamepad_game_input() &&
                  (t.x || t.y || ootTouch.pending) && runtime_oot_note_wait();
    oot_touch_sample(&ootTouch, t.x, t.y, playing);
}
void runtime_oot_touchpad_set(int on) {
    pthread_mutex_lock(&gamepadLock);
    ootTouchEnabled = !!on;
    ootTouch.pending = 0;
    if (ootTouch.down) ootTouch.blocked = 1;
    pthread_mutex_unlock(&gamepadLock);
}
int runtime_oot_touchpad_enabled(void) { return ootTouchEnabled; }
RuntimeOotTouchpadPreview runtime_oot_touchpad_preview(void) {
    pthread_mutex_lock(&gamepadLock);
    RuntimeOotTouchpadPreview preview = {ootTouchConnected ? ootTouch.down : -1, ootTouch.x, ootTouch.y};
    pthread_mutex_unlock(&gamepadLock);
    return preview;
}
#endif

/* Mouse mode (the settings panel, mouse.txt): the mouse turns the camera and aims the gyro; its buttons are physical
   buttons 17-21 (mouse lines in controls.txt). */
#define GAMEPAD_MOUSE_MODE 1

/* Pointing while L is held, as in the copy of games/totk's gamepad.m this game had (there it is Tears of the Kingdom's
   ability wheel): the mouse then moves a stick that stays where it is put instead of turning the camera (mouse_look.h). */
#define GAMEPAD_GAME_POINTING 1
static inline int gamepad_game_mouse_points(void) { return (int)(((runtime_keyboard_buttons() | gamepadState.buttons) >> 6) & 1); }

/* zeldaVR's linkage (zeldaVR/gfx/totk_vr.m, linked but not enabled for this title): it sets these while VR runs. */
#define GAMEPAD_GAME_VR 1
void (*runtime_vr_recenter)(void);   /* the L3 + R3 tap recentres the headset */
int (*runtime_vr_pad)(int plain, uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry);   /* the VR thread's controllers */
static inline void (*gamepad_game_chord_tap(void))(void) { return __atomic_load_n(&runtime_vr_recenter, __ATOMIC_ACQUIRE); }
static inline void gamepad_game_merge(RuntimeGamepadState *out, int plain) {
    uint64_t vb; int32_t vlx, vly, vrx, vry;
    int (*pad)(int, uint64_t *, int32_t *, int32_t *, int32_t *, int32_t *) = __atomic_load_n(&runtime_vr_pad, __ATOMIC_ACQUIRE);
    if (pad && pad(plain, &vb, &vlx, &vly, &vrx, &vry)) {
        out->buttons |= vb; out->connected = 1;
        if (abs(vlx) > abs(out->lx)) out->lx = vlx;
        if (abs(vly) > abs(out->ly)) out->ly = vly;
        if (abs(vrx) > abs(out->rx)) out->rx = vrx;
        if (abs(vry) > abs(out->ry)) out->ry = vry;
    }
#if TARGET_OS_OSX
    if (!plain && (ootTouch.down || ootTouch.pending)) {
        int playing = ootTouchEnabled && runtime_gamepad_game_input() && runtime_oot_note_wait();
        out->buttons |= oot_touch_read(&ootTouch, playing, out->buttons | runtime_keyboard_buttons());
    }
#endif
}

/* The input trace (OOT_INPUT_TRACE=1 or "flag input_trace 1", runtime/input.c, docs/gpu-profiling.md): bounded lines at
   each step from GameController to the game's read; diagnostics only. */
#define GAMEPAD_GAME_TRACE 1
#define GAMEPAD_TRACE_TAG "[oot-input-trace]"
static inline uint64_t gamepad_game_trace_row(void) { return runtime_input_trace_next(); }
#endif
