/* Route a decoded Pro report through Zelda's real controller map without starting Bluetooth. */
#define main background_probe_main
#include "../gamepad_background/probe.m"
#undef main
#include "../../runtime/switch2_pro.m"

float runtime_rumble_gain(void) { return 1; }
void switch2_pro_motion(const float a[3], const float g[3], uint64_t ns) { (void)a; (void)g; (void)ns; }
static dispatch_semaphore_t scanned;
int runtime_amiibo_next(void) { dispatch_semaphore_signal(scanned); return 1; }
int runtime_front_amiibo_picker_active(void) { return 0; }

// Byte 7 carries the two back buttons. All four stick axes are centered.
static void rear_report(S2Session *session, uint8_t rear) {
    static uint32_t clock;
    uint8_t bytes[63] = {0};
    clock += 15;
    memcpy(bytes, &clock, sizeof clock);
    bytes[7] = rear;
    bytes[11] = bytes[14] = 8;
    bytes[12] = bytes[15] = 128;
    [session report:[NSData dataWithBytes:bytes length:sizeof bytes]];
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 2) return 2;
    setenv("TOTK_CONTROLS", argv[1], 1);
    unsetenv("DM_SW2");
    load_controller_map();
    CHECK(!switch2_pro_enabled());
    runtime_setting_save("switch2-pro.txt", "1", "Switch 2 Pro Controller");
    CHECK(switch2_pro_enabled());
    setenv("DM_SW2", "1", 1);
    CHECK(switch2_pro_enabled());
    unsetenv("DM_SW2");
    runtime_setting_remove("switch2-pro.txt");
    CHECK(!switch2_pro_enabled());

    refresh_input = refresh_gamepads;
    accept_input = switch2_accept_input;
    set_connected(1);
    runtime_gamepad_settings_enable(1);
    current = (Switch2ProInput){.buttons = 1, .axes = {12345, 0, 0, -23456}, .home = 1};
    refresh_gamepads();
    RuntimeGamepadState out;
    runtime_gamepad_read(&out);
    CHECK(out.connected && out.buttons && out.lx == 12345 && out.ry == -23456);
    CHECK(runtime_gamepad_settings_requested());
    refresh_gamepads();
    CHECK(!runtime_gamepad_settings_requested());
    current = (Switch2ProInput){0};
    refresh_gamepads();
    runtime_gamepad_read(&out);

    scanned = dispatch_semaphore_create(0);
    runtime_gamepad_amiibo_button_set(0);
    current.buttons = 1;
    refresh_gamepads();
    runtime_gamepad_read(&out);
    CHECK(!out.buttons);
    CHECK(!dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
    set_connected(0);

    S2Session *session = [[S2Session alloc] initWith:nil use:S2_ADV_WAKE];
    [session attachPad];
    const int buttons[] = {SWITCH2_PRO_GL, SWITCH2_PRO_GR};
    const uint8_t masks[] = {2, 1};
    for (int i = 0; i < 2; i++) {
        runtime_gamepad_amiibo_button_set(buttons[i]);
        char word[16];
        CHECK(runtime_setting_word("controller-amiibo.txt", word, sizeof word));
        CHECK(!strcmp(word, i ? "gr\n" : "gl\n"));
        atomic_store(&amiiboButton, -1);
        load_amiibo_button();
        CHECK(runtime_gamepad_amiibo_button() == buttons[i]);
        rear_report(session, masks[1-i]);
        CHECK(dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, 50000000)));
        rear_report(session, 3);
        CHECK(!dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
        rear_report(session, masks[i]);
        rear_report(session, masks[i]);
        runtime_gamepad_read(&out);
        CHECK(!out.buttons && !runtime_gamepad_settings_requested());
        CHECK(dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, 50000000)));
        rear_report(session, 0);
        rear_report(session, masks[i]);
        CHECK(!dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
        rear_report(session, 0);
    }
    runtime_gamepad_amiibo_button_set(-1);
    rear_report(session, 3);
    CHECK(dispatch_semaphore_wait(scanned, dispatch_time(DISPATCH_TIME_NOW, 50000000)));
    [session teardown];
    runtime_gamepad_read(&out);
    CHECK(!out.buttons && !out.lx && !out.ry);
    return 0;
} }
