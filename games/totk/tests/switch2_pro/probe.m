/* Route a decoded Pro report through Zelda's real controller map without starting Bluetooth. */
#define main background_probe_main
#include "../gamepad_background/probe.m"
#undef main
#include "../../runtime/switch2_pro.m"

float runtime_rumble_gain(void) { return 1; }
void switch2_pro_motion(const float a[3], const float g[3], uint64_t ns) { (void)a; (void)g; (void)ns; }
static dispatch_semaphore_t scanned;
int runtime_amiibo_next(void) { dispatch_semaphore_signal(scanned); return 1; }

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 2) return 2;
    setenv("TOTK_CONTROLS", argv[1], 1);
    unsetenv("DM_SW2");
    load_controller_map();
    CHECK(switch2_pro_enabled());
    runtime_setting_save("switch2-pro.txt", "0", "Switch 2 Pro Controller");
    CHECK(!switch2_pro_enabled());
    setenv("DM_SW2", "1", 1);
    CHECK(switch2_pro_enabled());
    unsetenv("DM_SW2");
    runtime_setting_remove("switch2-pro.txt");
    CHECK(switch2_pro_enabled());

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
    runtime_gamepad_read(&out);
    CHECK(!out.buttons && !out.lx && !out.ry);
    return 0;
} }
