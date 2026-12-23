/* Included by gamepad.m. Keep the phone on the physical side of controls.txt:
   the existing mapping, tap edges, capture and focus rules apply to it too. */
#ifndef MNG_PHONE_INPUT_H
#define MNG_PHONE_INPUT_H
#include <stdint.h>

/* A complete sample is six bytes: physical buttons (little endian, south, east,
   west, north, L3 ... down), then signed LX, LY, RX, RY, positive Y up.
   NULL releases the seat. Called on the main queue like refresh_gamepads. */
void runtime_phone_pad_set(int seat, const uint8_t *sample);

/* Only games with six-axis source arbitration supply a motion callback. */
typedef void (*MNGPhoneMotion)(const uint8_t *);
MNGPhoneMotion runtime_phone_motion(void);

/* The Mac feedback code holds both grip amplitudes even with no physical
   controller. A browser only has one motor and can vary duration, not gain. */
uint8_t runtime_phone_rumble(void);

#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY) || defined(GAME_MVDK) || \
    defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#define MNG_PHONE_SEATS 2
#else
#define MNG_PHONE_SEATS 1
#endif
#endif

/* Some AppKit tests include frontend.m and then gamepad.m in the same
   translation unit. Keep the implementation guards independent of the API. */
#if defined(MNG_PHONE_FEEDBACK) && !defined(MNG_PHONE_FEEDBACK_IMPL)
#define MNG_PHONE_FEEDBACK_IMPL
uint8_t runtime_phone_rumble(void) {
    if (!runtime_rumble_enabled()) return 0;
    pthread_mutex_lock(&wantLock);
    uint64_t now = runtime_now_ns();
    float peak = 0;
    for (int i = 0; i < 2; ++i) {
        if (!wantAt[i] || now - wantAt[i] >= RUMBLE_STALE_MS * 1000000ull) continue;
        float level = intensity_of(want[i]);
        if (level > peak) peak = level;
    }
    pthread_mutex_unlock(&wantLock);
    return peak > 0.02f ? (uint8_t)(12 + 68 * peak) : 0;
}
#endif

#if defined(MNG_PHONE_GAMEPAD) && !defined(MNG_PHONE_GAMEPAD_IMPL)
#define MNG_PHONE_GAMEPAD_IMPL
static MNGPhoneMotion phoneMotionHandler;
MNGPhoneMotion runtime_phone_motion(void) { return phoneMotionHandler; }
static void refresh_gamepads(void);
static int32_t stick_axis(float);
static int32_t stronger_axis(int32_t, int32_t);
static RuntimeGamepadState phonePads[MNG_PHONE_SEATS];

void runtime_phone_pad_set(int seat, const uint8_t *sample) {
    if ((unsigned)seat >= MNG_PHONE_SEATS) return;
    RuntimeGamepadState pad = {0};
    if (sample) {
        pad.connected = 1;
        pad.buttons = sample[0] | (sample[1] << 8);
        pad.lx = stick_axis((int8_t)sample[2] / 127.f);
        pad.ly = stick_axis((int8_t)sample[3] / 127.f);
        pad.rx = stick_axis((int8_t)sample[4] / 127.f);
        pad.ry = stick_axis((int8_t)sample[5] / 127.f);
    }
    phonePads[seat] = pad;
    refresh_gamepads();
}

static void phone_merge(int seat, RuntimeGamepadState *next, uint64_t *physical) {
    const RuntimeGamepadState *pad = &phonePads[seat];
    if (!pad->connected) return;
    next->connected = 1;
    *physical |= pad->buttons;
    next->lx = stronger_axis(next->lx, pad->lx);
    next->ly = stronger_axis(next->ly, pad->ly);
    next->rx = stronger_axis(next->rx, pad->rx);
    next->ry = stronger_axis(next->ry, pad->ry);
}
#endif
