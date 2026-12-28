// Offline integration test. No CBCentralManager or radio is needed.
// Breath of the Wild Mac build defines: xcrun clang -std=c11 -DGAME_TOTK_RT=1 -DGAME_BOTW=1 -DGAME_BOTW190=1 -DMNG_SWITCH2_PRO=1 -fobjc-arc -Wno-deprecated-declarations
// tests/switch2_pro/test_switch2_pro_botw.m -framework Foundation -framework CoreBluetooth -framework IOBluetooth -o <test>
#include <assert.h>
#import "../../games/totk/runtime/switch2_pro.m"
#include "../../games/totk/runtime/controller_map.h"

static int reads, liveChanges, motionCount, focus = 1, saved;
int runtime_gyro_enabled(void) { return 1; }
uint64_t runtime_now_ns(void) { static uint64_t tick; return tick += 15000000; }
float runtime_rumble_gain(void) { return 1.0f; }
void runtime_feedback_motion_source_changed(void) { liveChanges++; }
int runtime_setting_word(const char *name, char *word, size_t size) {
    assert(!strcmp(name, "switch2-pro.txt"));
    if (!saved) return 0;
    snprintf(word, size, "1\n");
    return 1;
}
static void refresh(void) { reads++; }
static int active(void) { return focus; }
void switch2_pro_motion(const float a[3], const float g[3], uint64_t ns) {
    assert(ns && fabsf(a[2] + 1) < .001f && g[0] > 0);
    motionCount++;
}
static NSData *packet(uint32_t clock, uint32_t buttons, unsigned x, unsigned y) {
    uint8_t bytes[63] = {0};
    memcpy(bytes, &clock, 4);
    memcpy(bytes + 4, &buttons, 4);
    uint32_t l=x | (y << 12), r=2048 | (2048 << 12);
    memcpy(bytes+10,&l,3);
    memcpy(bytes+13,&r,3);
    bytes[0x35]=16;
    bytes[0x36]=1;
    return [NSData dataWithBytes:bytes length:sizeof bytes];
}
int main(void) { @autoreleasepool {
    unsetenv("DM_SW2");
    switch2_pro_start(refresh,active);
    assert(!g_central && !switch2_pro_connected());
    saved=1;
    assert(switch2_pro_enabled());
    setenv("DM_SW2","0",1);
    assert(!switch2_pro_enabled());
    unsetenv("DM_SW2");
    refresh_input=refresh; accept_input=active;
    S2Session *session=[[S2Session alloc] initWith:nil use:S2_ADV_WAKE];
    [session attachPad];
    assert(switch2_pro_connected() && liveChanges==1 && reads==1);
    [session report:[NSData data]];
    assert(reads==1);
    Switch2ProInput input;
    uint16_t map[CONTROLLER_BUTTONS]; uint8_t modes[CONTROLLER_BUTTONS];
    controller_map_default(map,modes);
    const uint32_t raw[]={S2_A,S2_B,S2_X,S2_Y,S2_LSTICK,S2_RSTICK,S2_L,S2_R,S2_ZL,S2_ZR,S2_PLUS,S2_MINUS,S2_LEFT,S2_UP,S2_RIGHT,S2_DOWN};
    for (unsigned i=0;i<16;i++) {
        [session report:packet(i*15,raw[i]|S2_GL|S2_GR,2048,2048)];
        assert(switch2_pro_read(&input) && input.buttons && !(input.buttons & (input.buttons-1)));
        assert(map[__builtin_ctzll(input.buttons)]==(1u<<i));
        for (int j=0;j<4;j++) assert(!input.axes[j]);
    }
    assert(motionCount==16 && switch2_pro_interval_ms()==15);
    focus=0;
    [session report:packet(240,S2_HOME|S2_CAPTURE,3400,2048)];
    assert(motionCount==16 && !switch2_pro_read(&input));
    focus=1;
    assert(switch2_pro_read(&input) && !input.buttons && !input.capture && !input.home);
    [session report:packet(255,S2_HOME|S2_CAPTURE,3400,2048)];
    assert(switch2_pro_read(&input));
    assert(input.capture && input.home && input.axes[0]==32767 && !input.buttons);
    switch2_pro_rumble(0,.5f,160,0,320);
    switch2_pro_rumble(1,0,160,.5f,320);
    assert(g_rlog.n==2 && s2_haptic_on(&g_rlog.m[1][0]) && s2_haptic_on(&g_rlog.m[1][1]));
    [session teardown];
    assert(!switch2_pro_read(&input) && !g_rlog.n && liveChanges==2 && !switch2_pro_interval_ms());
    switch2_pro_rumble(0,1,160,1,320);
    assert(!g_rlog.n);
    [session report:packet(255,S2_A,2048,2048)];
    assert(!switch2_pro_connected() && reads==19);
    puts("Switch 2 Pro: 16 button positions, axes, gyro, report rate, rumble and disconnect passed");
    return 0;
} }
