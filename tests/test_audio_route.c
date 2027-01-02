/* The spatial audio route decision, the setting, the 5.1 fold and the device-paced mixing steps
   (games/totk/runtime/audio_route.h) without a device or game data. */
#include "../games/totk/runtime/audio_route.h"
#include <math.h>
#include <stdio.h>

static int failures;
#define EXPECT(cond, ...) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); failures++; } } while (0)

static AudioRoute route(int spatial, AudioDeviceInfo d) {
    AudioRouteInputs in = {.spatial = spatial, .system_spatial_ok = 1, .speaker_spatial_ok = 1};
    return audio_route_decide(&in, &d);
}

static void routes(void) {
    /* Devices as Core Audio reported them on an M5 MacBook Pro (macOS 27): AirPods Pro, the built-in speakers, a Studio Display. */
    AudioDeviceInfo airpods = {1, AUDIO_TRANSPORT_BLUETOOTH, 0, 2, 0};
    AudioDeviceInfo speakers = {1, AUDIO_TRANSPORT_BUILTIN, AUDIO_SOURCE_SPEAKERS, 2, 0};
    AudioDeviceInfo jack = {1, AUDIO_TRANSPORT_BUILTIN, AUDIO_SOURCE_HEADPHONES, 2, 0};
    AudioDeviceInfo studio = {1, AUDIO_FOURCC('u', 's', 'b', ' '), 0, 8, 1};
    AudioDeviceInfo usb_dac = {1, AUDIO_FOURCC('u', 's', 'b', ' '), 0, 2, 0};
    AudioDeviceInfo interface8 = {1, AUDIO_FOURCC('u', 's', 'b', ' '), 0, 8, 0};   /* 8 ch without C / LFE labels */
    AudioDeviceInfo airplay = {1, AUDIO_FOURCC('a', 'i', 'r', 'p'), 0, 2, 0};
    AudioDeviceInfo ble = {1, AUDIO_TRANSPORT_BLUETOOTH_LE, 0, 2, 0};
    AudioDeviceInfo none = {0};

    EXPECT(route(AUDIO_SPATIAL_AUTO, airpods) == AUDIO_ROUTE_SYSTEM_SPATIAL, "AirPods: system spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, ble) == AUDIO_ROUTE_SYSTEM_SPATIAL, "Bluetooth LE: system spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, jack) == AUDIO_ROUTE_SYSTEM_SPATIAL, "headphone jack: system spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, speakers) == AUDIO_ROUTE_SPEAKER_SPATIAL, "built-in speakers: AUSpatialMixer");
    EXPECT(route(AUDIO_SPATIAL_AUTO, studio) == AUDIO_ROUTE_SURROUND, "Studio Display: 5.1 direct");
    EXPECT(route(AUDIO_SPATIAL_AUTO, usb_dac) == AUDIO_ROUTE_STEREO, "USB DAC: stereo fold");
    EXPECT(route(AUDIO_SPATIAL_AUTO, interface8) == AUDIO_ROUTE_STEREO, "8 ch without C/LFE: stereo fold");
    EXPECT(route(AUDIO_SPATIAL_AUTO, airplay) == AUDIO_ROUTE_STEREO, "AirPlay: stereo fold");
    EXPECT(route(AUDIO_SPATIAL_AUTO, none) == AUDIO_ROUTE_NONE, "no device");
    AudioDeviceInfo all[] = {airpods, speakers, jack, studio, usb_dac, airplay, none};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++)
        EXPECT(route(AUDIO_SPATIAL_OFF, all[i]) == AUDIO_ROUTE_LEGACY, "spatial off: legacy for device %u", i);

    /* TOTK_AUDIO_OFF wins over everything (the routing probe relies on it). */
    AudioRouteInputs off = {.spatial = AUDIO_SPATIAL_AUTO, .audio_off = 1, .system_spatial_ok = 1, .speaker_spatial_ok = 1};
    EXPECT(audio_route_decide(&off, &airpods) == AUDIO_ROUTE_NONE, "TOTK_AUDIO_OFF");
    /* Fallbacks when a renderer is unavailable, and the stereo VR tap. */
    AudioRouteInputs no_avsbar = {.spatial = AUDIO_SPATIAL_AUTO, .speaker_spatial_ok = 1};
    EXPECT(audio_route_decide(&no_avsbar, &airpods) == AUDIO_ROUTE_STEREO, "no AVSampleBufferAudioRenderer: stereo");
    AudioRouteInputs no_mixer = {.spatial = AUDIO_SPATIAL_AUTO, .system_spatial_ok = 1};
    EXPECT(audio_route_decide(&no_mixer, &speakers) == AUDIO_ROUTE_STEREO, "no AUSpatialMixer: stereo");
    AudioRouteInputs tap = {.spatial = AUDIO_SPATIAL_AUTO, .tap = 1, .system_spatial_ok = 1, .speaker_spatial_ok = 1};
    EXPECT(audio_route_decide(&tap, &airpods) == AUDIO_ROUTE_STEREO, "VR tap on headphones: stereo AudioUnit");
    EXPECT(audio_route_decide(&tap, &speakers) == AUDIO_ROUTE_STEREO, "VR tap on speakers: stereo AudioUnit");
    EXPECT(audio_route_decide(&tap, &studio) == AUDIO_ROUTE_STEREO, "VR tap on a 5.1 device: stereo AudioUnit");
    EXPECT(audio_route_decide(&tap, &none) == AUDIO_ROUTE_NONE, "VR tap with no device: none");
    AudioRouteInputs tap_legacy = {.spatial = AUDIO_SPATIAL_OFF, .tap = 1, .system_spatial_ok = 1, .speaker_spatial_ok = 1};
    EXPECT(audio_route_decide(&tap_legacy, &airpods) == AUDIO_ROUTE_LEGACY &&
           audio_route_decide(&tap_legacy, &studio) == AUDIO_ROUTE_LEGACY,
           "VR tap with spatial off: legacy as on main");

    EXPECT(audio_route_device_channels(AUDIO_ROUTE_SURROUND) == 6 && audio_route_device_channels(AUDIO_ROUTE_SYSTEM_SPATIAL) == 6 &&
           audio_route_device_channels(AUDIO_ROUTE_SPEAKER_SPATIAL) == 6 && audio_route_device_channels(AUDIO_ROUTE_STEREO) == 2,
           "device channels per route");
    EXPECT(!strcmp(audio_route_name(AUDIO_ROUTE_SYSTEM_SPATIAL), "system-spatial"), "route names");
}

static void setting(void) {
    EXPECT(audio_spatial_parse("auto") == AUDIO_SPATIAL_AUTO && audio_spatial_parse("on") == AUDIO_SPATIAL_AUTO &&
           audio_spatial_parse("1") == AUDIO_SPATIAL_AUTO, "auto words");
    EXPECT(audio_spatial_parse("0") == AUDIO_SPATIAL_OFF && audio_spatial_parse("off") == AUDIO_SPATIAL_OFF, "off words");
    EXPECT(audio_spatial_parse(NULL) == AUDIO_SPATIAL_UNSET && audio_spatial_parse("") == AUDIO_SPATIAL_UNSET, "unset");
    EXPECT(audio_spatial_parse("yes please") == AUDIO_SPATIAL_UNKNOWN, "unknown word");
    EXPECT(audio_spatial_mode("0", "auto", AUDIO_SPATIAL_AUTO) == AUDIO_SPATIAL_OFF, "the environment wins");
    EXPECT(audio_spatial_mode(NULL, "off", AUDIO_SPATIAL_AUTO) == AUDIO_SPATIAL_OFF, "the file when no environment");
    EXPECT(audio_spatial_mode(NULL, NULL, AUDIO_SPATIAL_AUTO) == AUDIO_SPATIAL_AUTO, "the default (TotK)");
    EXPECT(audio_spatial_mode(NULL, NULL, AUDIO_SPATIAL_OFF) == AUDIO_SPATIAL_OFF, "the default (other games)");
    EXPECT(audio_spatial_mode("bogus", "off", AUDIO_SPATIAL_AUTO) == AUDIO_SPATIAL_OFF, "an unknown env word falls through");
    EXPECT(audio_spatial_mode(NULL, "bogus", AUDIO_SPATIAL_AUTO) == AUDIO_SPATIAL_AUTO, "an unknown file word falls through");
    EXPECT(audio_spatial_game_channels(NULL) == 6 && audio_spatial_game_channels("6") == 6 && audio_spatial_game_channels("2") == 2,
           "game channels with spatial on");
}

static void fold(void) {
    const float def[3] = {1.0f, 0.7071f, 0.7071f};
    float in[6] = {0.1f, 0.2f, 0.3f, 0.9f, 0.4f, 0.5f}, l, r;
    audio_fold_51(in, def, &l, &r);
    EXPECT(fabsf(l - (0.1f + 0.7071f * 0.3f + 0.7071f * 0.4f)) < 1e-6f, "fold left %g", l);
    EXPECT(fabsf(r - (0.2f + 0.7071f * 0.3f + 0.7071f * 0.5f)) < 1e-6f, "fold right %g", r);
    float loud[6] = {1, -1, 1, 1, 1, -1};
    audio_fold_51(loud, def, &l, &r);
    EXPECT(l == 1.0f && r == -1.0f, "fold clips (%g %g)", l, r);
    const float game[3] = {0.5f, 0.25f, 0.0f};
    audio_fold_51(in, game, &l, &r);
    EXPECT(fabsf(l - (0.05f + 0.075f)) < 1e-6f && fabsf(r - (0.1f + 0.075f)) < 1e-6f, "the game's coefficients (%g %g)", l, r);
    float lfe_only[6] = {0, 0, 0, 1, 0, 0};
    audio_fold_51(lfe_only, def, &l, &r);
    EXPECT(l == 0 && r == 0, "LFE dropped, as the mixer's stereo branch does");
}

/* A simulated device pulling `period` frames every `period` frames of time while the renderer paces itself:
   the backlog must stay within [target - period, target] and the renderer must keep up (no underrun). */
static void pacing_sim(uint64_t frame, uint64_t period, uint64_t prefill) {
    const uint64_t ring = 16384, target = audio_pace_target(prefill, period, frame, ring);
    const uint64_t watermark = audio_prefill_frames(prefill, period, ring);
    AudioPace p = {0};
    uint64_t rd = 0, wr = 0, underruns = 0, renders = 0, max_backlog = 0;
    /* Prefill as the renderer would at the start: render until the target. */
    while (audio_pace_step(&p, rd, wr, frame, target, 0) == AUDIO_PACE_RENDER) { wr += frame; renders++; }
    EXPECT(wr - rd >= watermark, "frame %llu period %llu prefill %llu: initial fill %llu below watermark %llu",
           (unsigned long long)frame, (unsigned long long)period, (unsigned long long)prefill,
           (unsigned long long)(wr - rd), (unsigned long long)watermark);
    for (uint64_t t = 0; t < 48000 * 10; t += period) {   /* ten seconds of device pulls */
        if (wr - rd < period) underruns++;
        rd += (wr - rd < period) ? wr - rd : period;
        int guard = 0;
        while (audio_pace_step(&p, rd, wr, frame, target, 0) == AUDIO_PACE_RENDER && guard++ < 64) { wr += frame; renders++; }
        if (wr - rd > max_backlog) max_backlog = wr - rd;
        EXPECT(wr - rd <= target, "frame %llu period %llu: backlog %llu over target %llu", (unsigned long long)frame,
               (unsigned long long)period, (unsigned long long)(wr - rd), (unsigned long long)target);
    }
    EXPECT(!underruns, "frame %llu period %llu: %llu underruns", (unsigned long long)frame, (unsigned long long)period, (unsigned long long)underruns);
    uint64_t expect = 48000ull * 10 / frame;
    EXPECT(renders + 2 >= expect && renders <= expect + target / frame + 2, "renders %llu for ~%llu frames of audio",
           (unsigned long long)renders, (unsigned long long)expect);
    EXPECT(max_backlog <= target, "max backlog");
}

static void pacing(void) {
    pacing_sim(240, 240, 960);    /* 5 ms device buffer (asked for), 20 ms prefill */
    pacing_sim(240, 512, 960);    /* the device kept 512 frames */
    pacing_sim(240, 512, 0);      /* zero prefill with 240-sample guest frames and 512-sample device buffer: must reach 720 >= 512 without stalling at 480 */
    pacing_sim(240, 256, 0);      /* zero prefill with 256-sample device buffer */
    pacing_sim(240, 1024, 0);     /* zero prefill with 1024-sample device buffer */
    pacing_sim(240, 480, 0);      /* the AVSampleBufferAudioRenderer feeder's 10 ms chunks, no prefill */
    pacing_sim(240, 128, 0);      /* device period smaller than guest frame, zero prefill */
    pacing_sim(240, 128, 960);    /* device period smaller than guest frame, 20 ms prefill */
    pacing_sim(160, 160, 640);    /* a 32 kHz renderer: 5 ms frames of 160 */
    pacing_sim(160, 512, 0);      /* 32 kHz renderer with 512-frame device and zero prefill */

    /* Zero prefill with 240/512 and arbitrary phase offset: never stops below the consumer's 512-frame watermark. */
    {
        uint64_t wm = audio_prefill_frames(0, 512, 16384), tgt = audio_pace_target(0, 512, 240, 16384);
        EXPECT(wm == 512 && tgt == 752, "unified 0-prefill 240/512 watermark (%llu) and target (%llu)",
               (unsigned long long)wm, (unsigned long long)tgt);
        for (uint64_t phase = 0; phase < 240; phase += 17) {
            AudioPace zp = {0};
            uint64_t zrd = 1000, zwr = 1000 + phase;
            while (audio_pace_step(&zp, zrd, zwr, 240, tgt, 0) == AUDIO_PACE_RENDER) zwr += 240;
            EXPECT(zwr - zrd >= wm && !zp.timeouts && !zp.stalled,
                   "phase %llu stopped at backlog %llu < %llu", (unsigned long long)phase,
                   (unsigned long long)(zwr - zrd), (unsigned long long)wm);
        }
    }

    /* A stalled consumer: after AUDIO_PACE_STALL timeouts the renderer goes back to the wall clock, and returns to the
       device's pace as soon as the consumer moves. */
    AudioPace p = {0};
    uint64_t target = audio_pace_target(960, 240, 240, 16384), rd = 100, wr = 100 + target;
    EXPECT(audio_pace_step(&p, rd, wr, 240, target, 0) == AUDIO_PACE_WAIT, "full ring: wait");
    for (int i = 0; i < AUDIO_PACE_STALL; i++) EXPECT(audio_pace_step(&p, rd, wr, 240, target, 1) == AUDIO_PACE_WAIT, "timeout %d: still waiting", i);
    EXPECT(audio_pace_step(&p, rd, wr, 240, target, 1) == AUDIO_PACE_CLOCK, "stalled: wall clock");
    EXPECT(audio_pace_step(&p, rd, wr + 240, 240, target, 0) == AUDIO_PACE_CLOCK, "still stalled while the consumer does not move");
    EXPECT(audio_pace_step(&p, rd + 480, wr + 240, 240, target, 0) == AUDIO_PACE_RENDER, "the consumer moved: device pace again");
    EXPECT(!p.stalled && !p.timeouts, "stall state cleared");

    EXPECT(audio_pace_timeout_ns(240, 240, 48000) == 10000000ull, "timeout 240+240 frames = 10 ms");
    EXPECT(audio_pace_timeout_ns(512, 240, 48000) == 15666666ull, "timeout 512+240 frames");
    EXPECT(audio_pace_timeout_ns(0, 240, 48000) == 10000000ull, "timeout at least two frames");
    EXPECT(audio_prefill_frames(0, 512, 16384) == 512 && audio_prefill_frames(960, 512, 16384) == 960 &&
           audio_prefill_frames(20000, 512, 16384) == 16384, "prefill watermark");
    EXPECT(audio_pace_target(960, 240, 240, 16384) == 1200 && audio_pace_target(20000, 240, 240, 16384) == 16384, "target");
    EXPECT(audio_buffer_frames(240, 15, 4096) == 240 && audio_buffer_frames(240, 256, 4096) == 256 && audio_buffer_frames(240, 15, 128) == 128,
           "buffer frames within the device's range");
}

static void test_ios_port_mapping(void) {
    AudioDeviceInfo none = audio_device_info_from_ios(AUDIO_IOS_PORT_NONE, 0, 0, 0);
    AudioDeviceInfo speaker = audio_device_info_from_ios(AUDIO_IOS_PORT_BUILTIN_SPEAKER, 4, 2, 0);
    AudioDeviceInfo a2dp = audio_device_info_from_ios(AUDIO_IOS_PORT_BLUETOOTH_A2DP, 2, 2, 1);
    AudioDeviceInfo ble = audio_device_info_from_ios(AUDIO_IOS_PORT_BLUETOOTH_LE, 2, 2, 1);
    AudioDeviceInfo hfp = audio_device_info_from_ios(AUDIO_IOS_PORT_BLUETOOTH_HFP, 1, 1, 0);
    AudioDeviceInfo headphones = audio_device_info_from_ios(AUDIO_IOS_PORT_HEADPHONES, 2, 2, 1);
    AudioDeviceInfo hdmi6 = audio_device_info_from_ios(AUDIO_IOS_PORT_HDMI, 8, 6, 0);
    AudioDeviceInfo hdmi6_fallback = audio_device_info_from_ios(AUDIO_IOS_PORT_HDMI, 6, 0, 0);
    AudioDeviceInfo hdmi2 = audio_device_info_from_ios(AUDIO_IOS_PORT_HDMI, 6, 2, 0);
    AudioDeviceInfo usb2 = audio_device_info_from_ios(AUDIO_IOS_PORT_USB_AUDIO, 2, 2, 0);
    AudioDeviceInfo usb8 = audio_device_info_from_ios(AUDIO_IOS_PORT_USB_AUDIO, 8, 8, 0);
    AudioDeviceInfo airplay = audio_device_info_from_ios(AUDIO_IOS_PORT_AIRPLAY, 2, 2, 0);
    AudioDeviceInfo other = audio_device_info_from_ios(AUDIO_IOS_PORT_OTHER, 6, 6, 0);

    EXPECT(!none.present, "iOS NONE: not present");
    EXPECT(route(AUDIO_SPATIAL_AUTO, none) == AUDIO_ROUTE_NONE, "iOS NONE: none");
    EXPECT(route(AUDIO_SPATIAL_AUTO, speaker) == AUDIO_ROUTE_SPEAKER_SPATIAL, "iOS built-in speaker: speaker-spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, a2dp) == AUDIO_ROUTE_SYSTEM_SPATIAL, "iOS Bluetooth A2DP: system-spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, ble) == AUDIO_ROUTE_SYSTEM_SPATIAL, "iOS Bluetooth LE: system-spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, hfp) == AUDIO_ROUTE_STEREO, "iOS Bluetooth HFP: stereo");
    EXPECT(route(AUDIO_SPATIAL_AUTO, headphones) == AUDIO_ROUTE_SYSTEM_SPATIAL, "iOS wired headphones: system-spatial");
    EXPECT(route(AUDIO_SPATIAL_AUTO, hdmi6) == AUDIO_ROUTE_SURROUND, "iOS HDMI 6ch: surround");
    EXPECT(route(AUDIO_SPATIAL_AUTO, hdmi6_fallback) == AUDIO_ROUTE_SURROUND, "iOS HDMI 6ch (max_ch fallback): surround");
    EXPECT(route(AUDIO_SPATIAL_AUTO, hdmi2) == AUDIO_ROUTE_STEREO, "iOS HDMI 2ch: stereo");
    EXPECT(route(AUDIO_SPATIAL_AUTO, usb2) == AUDIO_ROUTE_STEREO, "iOS USB audio 2ch: stereo");
    EXPECT(route(AUDIO_SPATIAL_AUTO, usb8) == AUDIO_ROUTE_STEREO, "iOS USB audio 8ch: stereo");
    EXPECT(route(AUDIO_SPATIAL_AUTO, airplay) == AUDIO_ROUTE_STEREO, "iOS AirPlay: stereo");
    EXPECT(route(AUDIO_SPATIAL_AUTO, other) == AUDIO_ROUTE_STEREO, "iOS other port: stereo");

    /* TOTK_AUDIO_OFF overrides every iOS port to AUDIO_ROUTE_NONE. */
    AudioRouteInputs audio_off = {.spatial = AUDIO_SPATIAL_AUTO, .audio_off = 1, .system_spatial_ok = 1, .speaker_spatial_ok = 1};
    AudioDeviceInfo all[] = {none, speaker, a2dp, ble, hfp, headphones, hdmi6, hdmi2, usb2, usb8, airplay, other};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) {
        EXPECT(audio_route_decide(&audio_off, &all[i]) == AUDIO_ROUTE_NONE, "iOS TOTK_AUDIO_OFF: none for port %u", i);
        EXPECT(route(AUDIO_SPATIAL_OFF, all[i]) == AUDIO_ROUTE_LEGACY, "iOS spatial off: legacy for port %u", i);
    }

    /* Fallbacks when a renderer is unavailable on iOS. */
    AudioRouteInputs no_avsbar = {.spatial = AUDIO_SPATIAL_AUTO, .speaker_spatial_ok = 1};
    EXPECT(audio_route_decide(&no_avsbar, &a2dp) == AUDIO_ROUTE_STEREO, "iOS A2DP without system spatial: stereo");
    EXPECT(audio_route_decide(&no_avsbar, &headphones) == AUDIO_ROUTE_STEREO, "iOS headphones without system spatial: stereo");
    AudioRouteInputs no_mixer = {.spatial = AUDIO_SPATIAL_AUTO, .system_spatial_ok = 1};
    EXPECT(audio_route_decide(&no_mixer, &speaker) == AUDIO_ROUTE_STEREO, "iOS speaker without AUSpatialMixer: stereo");
}

static void spatial_lead(void) {
    /* Hardware device latency calculation: (latency + safety_offset) / nominal_sample_rate. */
    EXPECT(fabs(audio_spatial_device_latency_ms(7680, 0, 48000.0) - 160.0) < 1e-9, "AirPods 7680f @ 48kHz = 160ms");
    EXPECT(fabs(audio_spatial_device_latency_ms(7680, 240, 48000.0) - 165.0) < 1e-9, "latency + safety offset");
    EXPECT(fabs(audio_spatial_device_latency_ms(240, 0, 48000.0) - 5.0) < 1e-9, "wired 240f @ 48kHz = 5ms");
    EXPECT(audio_spatial_device_latency_ms(7680, 0, 0.0) == 0.0, "zero sample rate -> 0ms");
    EXPECT(audio_spatial_device_latency_ms(7680, 0, -48000.0) == 0.0, "negative sample rate -> 0ms");
    EXPECT(audio_spatial_device_latency_ms(7680, 0, NAN) == 0.0, "NaN sample rate -> 0ms");
    EXPECT(audio_spatial_device_latency_ms(0x80000000u, 0x80000000u, 48000.0) > 1000.0, "no uint32 overflow");

    /* Auto mode (explicit_lead_ms <= 0): clamp(max(150, ceil(dev_lat_ms) + 70), 150, 500). */
    EXPECT(audio_spatial_effective_lead_ms(0, 160.0) == 230, "AirPods 160ms -> 230ms");
    EXPECT(audio_spatial_effective_lead_ms(-1, 160.0) == 230, "negative explicit means auto");
    EXPECT(audio_spatial_effective_lead_ms(0, 5.0) == 150, "wired 5ms -> 150ms zero regression");
    EXPECT(audio_spatial_effective_lead_ms(0, 0.0) == 150, "0ms -> 150ms floor");
    EXPECT(audio_spatial_effective_lead_ms(0, -10.0) == 150, "negative devLat -> 150ms floor");
    EXPECT(audio_spatial_effective_lead_ms(0, NAN) == 150, "NaN devLat -> 150ms floor");
    EXPECT(audio_spatial_effective_lead_ms(0, -INFINITY) == 150, "-Inf devLat -> 150ms floor");
    EXPECT(audio_spatial_effective_lead_ms(0, 79.9) == 150, "79.9ms -> ceil 80 + 70 = 150ms");
    EXPECT(audio_spatial_effective_lead_ms(0, 80.0) == 150, "80.0ms -> 150ms");
    EXPECT(audio_spatial_effective_lead_ms(0, 80.01) == 151, "80.01ms -> ceil 81 + 70 = 151ms");
    EXPECT(audio_spatial_effective_lead_ms(0, 160.01) == 231, "160.01ms -> ceil 161 + 70 = 231ms");
    EXPECT(audio_spatial_effective_lead_ms(0, 429.0) == 499, "429.0ms -> 499ms");
    EXPECT(audio_spatial_effective_lead_ms(0, 429.1) == 500, "429.1ms -> 500ms cap");
    EXPECT(audio_spatial_effective_lead_ms(0, 430.0) == 500, "430.0ms -> 500ms cap");
    EXPECT(audio_spatial_effective_lead_ms(0, 600.0) == 500, "600.0ms -> 500ms cap");
    EXPECT(audio_spatial_effective_lead_ms(0, INFINITY) == 500, "+Inf devLat -> 500ms cap");

    /* Explicit mode (explicit_lead_ms > 0): respected and clamped to [60, 500], ignoring devLat. */
    EXPECT(audio_spatial_effective_lead_ms(60, 160.0) == 60, "explicit 60ms min");
    EXPECT(audio_spatial_effective_lead_ms(120, 160.0) == 120, "explicit 120ms overrides AirPods auto");
    EXPECT(audio_spatial_effective_lead_ms(200, 5.0) == 200, "explicit 200ms overrides wired auto");
    EXPECT(audio_spatial_effective_lead_ms(500, 5.0) == 500, "explicit 500ms max");
    EXPECT(audio_spatial_effective_lead_ms(1, 160.0) == 60, "explicit below 60 clamps to 60");
    EXPECT(audio_spatial_effective_lead_ms(59, 160.0) == 60, "explicit 59 clamps to 60");
    EXPECT(audio_spatial_effective_lead_ms(501, 5.0) == 500, "explicit 501 clamps to 500");
    EXPECT(audio_spatial_effective_lead_ms(999, 5.0) == 500, "explicit 999 clamps to 500");
}

int main(void) {
    routes(); test_ios_port_mapping(); setting(); fold(); pacing(); spatial_lead();
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    puts("audio route ok");
    return 0;
}
