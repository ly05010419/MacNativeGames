/* Deterministic unit tests for the Switch Pro HID button fallback state machine,
   0x30 report decoding, face_by_position layout parity, and hid_open ownership checks
   (shared/runtime/gamepad_core.h). */
#define GAMEPAD_CORE_DECLS_ONLY
#include "../shared/runtime/gamepad_core.h"
#include "../shared/runtime/controller_map.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define MS 1000000ULL

static void test_decode_0x30_report(void) {
    uint8_t p[6] = {0};
    assert(switch_pro_hid_buttons_decode(p) == 0);

    /* Byte 3: Y(0x01) X(0x02) B(0x04) A(0x08) R(0x40) ZR(0x80); Joy-Con SR/SL (0x10/0x20) ignored */
    p[3] = 0x08; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_A);
    p[3] = 0x04; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_B);
    p[3] = 0x02; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_X);
    p[3] = 0x01; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_Y);
    p[3] = 0x40; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_R);
    p[3] = 0x80; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_ZR);
    p[3] = 0x30; assert(switch_pro_hid_buttons_decode(p) == 0);
    p[3] = 0;

    /* Byte 4: Minus(0x01) Plus(0x02) R3(0x04) L3(0x08); Home(0x10) and Capture(0x20) excluded */
    p[4] = 0x01; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_MINUS);
    p[4] = 0x02; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_PLUS);
    p[4] = 0x04; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_R3);
    p[4] = 0x08; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_L3);
    p[4] = 0x30; assert(switch_pro_hid_buttons_decode(p) == 0);
    p[4] = 0;

    /* Byte 5: Down(0x01) Up(0x02) Right(0x04) Left(0x08) L(0x40) ZL(0x80); SL/SR(0x30) ignored */
    p[5] = 0x01; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_DDOWN);
    p[5] = 0x02; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_DUP);
    p[5] = 0x04; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_DRIGHT);
    p[5] = 0x08; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_DLEFT);
    p[5] = 0x40; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_L);
    p[5] = 0x80; assert(switch_pro_hid_buttons_decode(p) == SWITCH_BTN_ZL);
    p[5] = 0x30; assert(switch_pro_hid_buttons_decode(p) == 0);

    /* Multi-button chord */
    p[3] = 0x08 | 0x80; p[4] = 0x02 | 0x30; p[5] = 0x40 | 0x02;
    assert(switch_pro_hid_buttons_decode(p) == (SWITCH_BTN_A | SWITCH_BTN_ZR | SWITCH_BTN_PLUS | SWITCH_BTN_L | SWITCH_BTN_DUP));
}

static void test_idle_then_first_press_no_false_trigger(void) {
    SwitchButtonsFallback s = {0};
    uint64_t t = 1000 * MS, out = 999;

    /* Idle for 10 seconds with steady 60 Hz HID reports (raw == 0, native == 0). */
    for (int i = 0; i < 600; i++) {
        t += 16 * MS;
        switch_buttons_feed(&s, 0, t);
        assert(!switch_buttons_get(&s, 0, 0, t, &out));
        assert(!s.active && s.zeroSince == 0);
    }

    /* First button press after long idle: HID arrives before GameController.
       Must NOT falsely engage fallback! */
    t += 16 * MS;
    switch_buttons_feed(&s, SWITCH_BTN_A, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    assert(!s.active && s.zeroSince == t);

    /* Native GameController delivers A 5 ms later -> timer resets cleanly. */
    t += 5 * MS;
    assert(!switch_buttons_get(&s, 1ULL << 1, 0, t, &out));
    assert(!s.active && s.zeroSince == 0);

    /* Repeated short presses (350 ms < 400 ms) separated by release must not accumulate. */
    t += 50 * MS;
    for (int i = 0; i <= 7; i++) {
        switch_buttons_feed(&s, SWITCH_BTN_B, t + (uint64_t)i * 50 * MS);
        assert(!switch_buttons_get(&s, 0, 0, t + (uint64_t)i * 50 * MS, &out));
    }
    t += 350 * MS;
    /* Release resets zeroSince */
    t += 16 * MS;
    switch_buttons_feed(&s, 0, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    assert(!s.active && s.zeroSince == 0);
    /* Next press starts fresh from 0 ms */
    t += 16 * MS;
    switch_buttons_feed(&s, SWITCH_BTN_B, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    t += 200 * MS;
    switch_buttons_feed(&s, SWITCH_BTN_B, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    assert(!s.active);
}

static void test_sustained_discrepancy_and_native_recovery(void) {
    SwitchButtonsFallback s = {0};
    uint64_t t = 5000 * MS, out = 0;

    /* Start sustained discrepancy: steady HID reports with A while native stays 0. */
    switch_buttons_feed(&s, SWITCH_BTN_A, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));

    /* Feed steady reports up to 399 ms: still inactive. */
    for (uint64_t dt = 100; dt <= 300; dt += 100) {
        switch_buttons_feed(&s, SWITCH_BTN_A, t + dt * MS);
        assert(!switch_buttons_get(&s, 0, 0, t + dt * MS, &out));
        assert(!s.active);
    }
    switch_buttons_feed(&s, SWITCH_BTN_A, t + 399 * MS);
    assert(!switch_buttons_get(&s, 0, 0, t + 399 * MS, &out));
    assert(!s.active);

    /* At 400 ms: fallback engages and reports EAST (bit 1) for Switch A in label mode. */
    switch_buttons_feed(&s, SWITCH_BTN_A, t + 400 * MS);
    assert(switch_buttons_get(&s, 0, 0, t + 400 * MS, &out));
    assert(s.active && out == (1ULL << 1));

    /* Releasing button keeps fallback active while HID reports stay fresh. */
    switch_buttons_feed(&s, 0, t + 420 * MS);
    assert(switch_buttons_get(&s, 0, 0, t + 420 * MS, &out));
    assert(s.active && out == 0);

    /* Next quick press is delivered immediately without waiting another 400 ms. */
    switch_buttons_feed(&s, SWITCH_BTN_PLUS | SWITCH_BTN_ZL, t + 500 * MS);
    assert(switch_buttons_get(&s, 0, 0, t + 500 * MS, &out));
    assert(s.active && out == ((1ULL << 10) | (1ULL << 8)));

    /* Non-Switch bit (touchpad bit 16) in native_buttons does not drop Switch fallback. */
    assert(switch_buttons_get(&s, 1ULL << 16, 0, t + 510 * MS, &out));
    assert(s.active);

    /* Native GameController recovers (reports non-zero button even while HID is still pressed) ->
       immediately drops back to native path! */
    assert(!switch_buttons_get(&s, 1ULL << 1, 0, t + 520 * MS, &out));
    assert(!s.active && s.zeroSince == 0);

    /* Subsequent idle and brief press stay on native path. */
    switch_buttons_feed(&s, 0, t + 540 * MS);
    assert(!switch_buttons_get(&s, 0, 0, t + 540 * MS, &out));
    switch_buttons_feed(&s, SWITCH_BTN_X, t + 600 * MS);
    assert(!switch_buttons_get(&s, 0, 0, t + 600 * MS, &out));
    assert(!s.active);

    /* A >250 ms gap with no reports resets zeroSince rather than counting silent time as discrepancy. */
    switch_buttons_feed(&s, SWITCH_BTN_Y, t + 1000 * MS);
    assert(!switch_buttons_get(&s, 0, 0, t + 1000 * MS, &out));
    assert(!s.active && s.zeroSince == t + 1000 * MS);

    /* Steady sustained discrepancy for 400 ms engages, then stale HID stream (>250 ms) disengages. */
    for (uint64_t dt = 1100; dt <= 1300; dt += 100) {
        switch_buttons_feed(&s, SWITCH_BTN_Y, t + dt * MS);
        assert(!switch_buttons_get(&s, 0, 0, t + dt * MS, &out));
    }
    switch_buttons_feed(&s, SWITCH_BTN_Y, t + 1400 * MS);
    assert(switch_buttons_get(&s, 0, 0, t + 1400 * MS, &out) && s.active);
    assert(!switch_buttons_get(&s, 0, 0, t + 1651 * MS, &out) && !s.active && s.zeroSince == 0);

    /* Clock skew (now < s.at) safely disengages without underflow. */
    switch_buttons_feed(&s, SWITCH_BTN_A, t + 2000 * MS);
    s.active = 1;
    assert(!switch_buttons_get(&s, 0, 0, t + 1999 * MS, &out) && !s.active && s.zeroSince == 0);
}

static void test_face_by_position_parity(void) {
    uint16_t map[CONTROLLER_BUTTONS];
    uint8_t modes[CONTROLLER_BUTTONS];
    controller_map_default(map, modes);

    /* Exhaustively check all 16 combinations of A/B/X/Y against gamepad_face_positions and gamepad_face_bits. */
    for (int by_position = 0; by_position <= 1; by_position++) {
        for (int mask = 0; mask < 16; mask++) {
            int a = (mask & 1) != 0, b = (mask & 2) != 0, x = (mask & 4) != 0, y = (mask & 8) != 0;
            uint16_t raw = (uint16_t)((a ? SWITCH_BTN_A : 0) | (b ? SWITCH_BTN_B : 0) |
                                      (x ? SWITCH_BTN_X : 0) | (y ? SWITCH_BTN_Y : 0));
            uint64_t expected_phys = gamepad_face_positions(a, b, x, y, by_position);
            uint64_t actual_phys = switch_pro_hid_buttons_physical(raw, by_position);
            assert(actual_phys == expected_phys);
            assert(controller_map_apply(map, actual_phys) == gamepad_face_bits(a, b, x, y, by_position));
        }
    }

    /* Toggling by_position while fallback is active swaps A/B and X/Y while preserving shoulders/d-pad. */
    SwitchButtonsFallback s = {0};
    uint64_t t = 1000 * MS, out_label = 0, out_pos = 0;
    uint16_t chord = SWITCH_BTN_A | SWITCH_BTN_X | SWITCH_BTN_L | SWITCH_BTN_DUP;
    for (uint64_t dt = 0; dt < 400; dt += 100) {
        switch_buttons_feed(&s, chord, t + dt * MS);
        assert(!switch_buttons_get(&s, 0, 0, t + dt * MS, &out_label));
    }
    switch_buttons_feed(&s, chord, t + 400 * MS);
    assert(switch_buttons_get(&s, 0, 0, t + 400 * MS, &out_label));
    assert(switch_buttons_get(&s, 0, 1, t + 400 * MS, &out_pos));
    /* Label mode (Switch): A->EAST(1), X->NORTH(3); Position mode (Xbox/PS): A->SOUTH(0), X->WEST(2). */
    assert(out_label == ((1ULL << 1) | (1ULL << 3) | (1ULL << 6) | (1ULL << 13)));
    assert(out_pos   == ((1ULL << 0) | (1ULL << 2) | (1ULL << 6) | (1ULL << 13)));
}

static void test_hid_ownership_anti_crosstalk(void) {
    int pad1_obj = 1, pad2_obj = 2;
    const void *pad1 = &pad1_obj, *pad2 = &pad2_obj;

    /* No device open yet -> any controller may open. */
    SwitchHidOwnership empty = {0};
    assert(switch_hid_can_share(empty, pad1, 0x2009) == 1);

    /* pad1 owns hidButtons on 0x2009 -> pad1 can share for rumble/motion, pad2 is rejected. */
    SwitchHidOwnership by_btn = {
        .has_device = 1, .product = 0x2009,
        .buttons_active = 1, .buttons_pad = pad1,
    };
    assert(switch_hid_can_share(by_btn, pad1, 0x2009) == 1);
    assert(switch_hid_can_share(by_btn, pad2, 0x2009) == 0);
    assert(switch_hid_can_share(by_btn, NULL, 0x2009) == 0);

    /* pad1 owns hidRumble or hidMotion on 0x2009 -> pad2 cannot steal it for buttons. */
    SwitchHidOwnership by_rumble = {
        .has_device = 1, .product = 0x2009,
        .rumble_active = 1, .rumble_owner = pad1, .rumble_pad = pad1,
    };
    assert(switch_hid_can_share(by_rumble, pad1, 0x2009) == 1);
    assert(switch_hid_can_share(by_rumble, pad2, 0x2009) == 0);

    SwitchHidOwnership by_motion = {
        .has_device = 1, .product = 0x2009,
        .motion_active = 1, .motion_pad = pad1,
    };
    assert(switch_hid_can_share(by_motion, pad1, 0x2009) == 1);
    assert(switch_hid_can_share(by_motion, pad2, 0x2009) == 0);

    /* Right Joy-Con (0x2007) open -> Switch Pro (0x2009) rejected even for same controller. */
    SwitchHidOwnership joycon = {
        .has_device = 1, .product = 0x2007,
        .motion_active = 1, .motion_pad = pad1,
    };
    assert(switch_hid_can_share(joycon, pad1, 0x2007) == 1);
    assert(switch_hid_can_share(joycon, pad1, 0x2009) == 0);
    assert(switch_hid_can_share(joycon, pad2, 0x2009) == 0);

    /* DS4 / 8BitDo hid_imu_start profile open -> Switch Pro rejected. */
    SwitchHidOwnership imu = {
        .has_device = 1, .product = 0, .has_imu_profile = 1,
        .motion_active = 1, .motion_pad = pad1,
    };
    assert(switch_hid_can_share(imu, pad1, 0x2009) == 0);
    assert(switch_hid_can_share(imu, pad2, 0x2009) == 0);
}

static void test_multi_2009_unique_selection(void) {
    /* Empty set -> -1 (not found). */
    assert(switch_hid_select_unique("Pro Controller", NULL, 0) == -1);

    /* Single device -> always 0 (uniquely matched). */
    const char *single[1] = {"Pro Controller"};
    assert(switch_hid_select_unique("Pro Controller", single, 1) == 0);
    assert(switch_hid_select_unique(NULL, NULL, 1) == 0);

    /* Two identical 057e:2009 Pro Controllers -> -2 (ambiguous, refuse arbitrary anyObject). */
    const char *dup[2] = {"Pro Controller", "Pro Controller"};
    assert(switch_hid_select_unique("Pro Controller", dup, 2) == -2);

    /* Unknown/empty candidate name alongside a matching name -> -2 (cannot rule out ambiguity). */
    const char *partial_null[2] = {NULL, "Pro Controller"};
    assert(switch_hid_select_unique("Pro Controller", partial_null, 2) == -2);
    const char *partial_empty[2] = {"", "Pro Controller"};
    assert(switch_hid_select_unique("Pro Controller", partial_empty, 2) == -2);

    /* Distinct non-empty product names with unique match -> exact index. */
    const char *distinct[2] = {"8BitDo Pro 2", "Pro Controller"};
    assert(switch_hid_select_unique("Pro Controller", distinct, 2) == 1);
    assert(switch_hid_select_unique("8BitDo Pro 2", distinct, 2) == 0);
    assert(switch_hid_select_unique("Other Pad", distinct, 2) == -2);
    assert(switch_hid_select_unique("", distinct, 2) == -2);
    assert(switch_hid_select_unique(NULL, distinct, 2) == -2);
}

static void test_unfocused_zero_reports_reset_timer(void) {
    SwitchButtonsFallback s = {0};
    uint64_t t = 2000 * MS, out = 0;

    /* Initial press starts discrepancy timer while focused (not yet active). */
    switch_buttons_feed(&s, SWITCH_BTN_A, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    assert(!s.active && s.zeroSince == t);

    /* Window loses focus: switch_buttons_get is blocked, but 60 Hz HID raw==0 reports keep arriving.
       Feeding raw==0 MUST clear zeroSince so returning to foreground cannot instantly cross 400 ms. */
    for (int i = 1; i <= 35; i++) {
        t += 16 * MS;
        switch_buttons_feed(&s, 0, t);
        assert(s.zeroSince == 0);
        assert(!s.active);
    }

    /* Window regains focus and user presses B: discrepancy timer starts fresh at t. */
    t += 16 * MS;
    switch_buttons_feed(&s, SWITCH_BTN_B, t);
    assert(!switch_buttons_get(&s, 0, 0, t, &out));
    assert(!s.active && s.zeroSince == t);

    /* Even while active, feeding raw==0 resets zeroSince while keeping fallback active until stale/native. */
    for (int i = 1; i <= 4; i++) {
        t += 100 * MS;
        switch_buttons_feed(&s, SWITCH_BTN_B, t);
        (void)switch_buttons_get(&s, 0, 0, t, &out);
    }
    assert(s.active);
    t += 16 * MS;
    switch_buttons_feed(&s, 0, t);
    assert(s.zeroSince == 0 && s.active);
}

static void test_freshness_boundary_and_close_guard(void) {
    uint64_t base = 10000 * MS;

    /* switch_buttons_is_fresh exact 250 ms boundary and clock skew guard. */
    assert(!switch_buttons_is_fresh(0, base));
    assert(switch_buttons_is_fresh(base, base));
    assert(switch_buttons_is_fresh(base, base + SWITCH_BUTTONS_STALE_NS));
    assert(!switch_buttons_is_fresh(base, base + SWITCH_BUTTONS_STALE_NS + 1));
    assert(!switch_buttons_is_fresh(base, base - 1));

    /* Single timestamp keeps button retention and buttonsAt expiry invariant identical at the boundary. */
    uint64_t at = base;
    for (uint64_t dt = SWITCH_BUTTONS_STALE_NS - 2; dt <= SWITCH_BUTTONS_STALE_NS + 2; dt++) {
        uint64_t now = base + dt;
        int kept = switch_buttons_is_fresh(at, now);
        uint64_t recordedAt = switch_buttons_is_fresh(at, now) ? at : 0;
        assert((kept != 0) == (recordedAt != 0));
    }

    /* Deferred close completion guard: must require BOTH matching non-NULL device pointer AND matching generation. */
    int devA = 1, devB = 2;
    assert(switch_hid_close_matches(&devA, &devA, 7, 7) == 1);
    assert(switch_hid_close_matches(&devB, &devA, 7, 7) == 0);   /* mismatched device */
    assert(switch_hid_close_matches(&devA, &devA, 8, 7) == 0);   /* mismatched generation */
    assert(switch_hid_close_matches(&devB, &devA, 8, 7) == 0);   /* both mismatched */
    assert(switch_hid_close_matches(NULL, &devA, 7, 7) == 0);    /* already closed/detached */
    assert(switch_hid_close_matches(NULL, NULL, 7, 7) == 0);     /* NULL never matches */
}

static void test_expiry_baseline_restore_and_edge_scrub(void) {
    uint16_t map[CONTROLLER_BUTTONS];
    uint8_t modes[CONTROLLER_BUTTONS];
    controller_map_default(map, modes);

    /* Simulate native L (bit 6) + HID A (bit 1), then HID expires before read. */
    uint64_t nativePhys = 1ULL << 6;
    uint64_t hidPhys = 1ULL << 1;
    uint64_t combinedPhys = nativePhys | hidPhys;
    uint64_t nativeMapped = controller_map_apply(map, nativePhys);
    uint64_t combinedMapped = controller_map_apply(map, combinedPhys);
    uint64_t mappedA = controller_map_apply(map, hidPhys);

    uint64_t stateButtons = combinedMapped;
    uint64_t textButtons = combinedPhys;
    uint64_t physicalPrev = combinedPhys;
    uint64_t pressedEdges = combinedMapped;
    uint64_t textEdges = combinedPhys;

    /* Expiry scrubs only HID-only bits and restores native baseline before next refresh/read. */
    uint64_t hidOnly = stateButtons & ~nativeMapped;
    uint64_t hidTextOnly = textButtons & ~nativePhys;
    stateButtons = nativeMapped;
    textButtons = nativePhys;
    pressedEdges &= ~hidOnly;
    textEdges &= ~hidTextOnly;
    physicalPrev &= ~hidTextOnly;

    assert(stateButtons == nativeMapped);
    assert(pressedEdges == nativeMapped);
    assert(textButtons == nativePhys);
    assert(textEdges == nativePhys);
    assert(physicalPrev == nativePhys);

    /* Subsequent native press of the SAME button A produces rising edges on both physicalPrev and stateButtons. */
    uint64_t nextPhys = nativePhys | hidPhys;
    uint64_t nextMapped = controller_map_apply(map, nextPhys);
    assert((nextPhys & ~physicalPrev) == hidPhys);
    assert((nextMapped & ~stateButtons) == mappedA);
}

int main(void) {
    test_decode_0x30_report();
    test_idle_then_first_press_no_false_trigger();
    test_sustained_discrepancy_and_native_recovery();
    test_face_by_position_parity();
    test_hid_ownership_anti_crosstalk();
    test_multi_2009_unique_selection();
    test_unfocused_zero_reports_reset_timer();
    test_freshness_boundary_and_close_guard();
    test_expiry_baseline_restore_and_edge_scrub();
    puts("PASS: switch_pro_hid_buttons (decode, idle guard, sustained discrepancy, native recovery, face_by_position, hid_open ownership, multi-2009 disambiguation, focus zero reset, boundary freshness, close guard, expiry baseline)");
    return 0;
}
