// Pro Controller subset adapted from seedds/nxnative dm/host/tests/t_switch2.c
// at e80b2518f11b7c0ef5688456a4425d4801a8200a (MIT, see switch2_proto.h).
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/switch2_proto.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static size_t unhex(const char *h, uint8_t *out) { size_t n = 0; for (; h[0] && h[1]; h += 2) { unsigned v; sscanf(h, "%2x", &v); out[n++] = (uint8_t)v; } return n; }

int main(void) {
    uint8_t b[128]; size_t n; s2_report r = {0};

    // The shared input report layout. A short packet or audio data must not reach the pad.
    n = unhex("b3240000000000e0ff0f14d882fff77f000000000000000000edff12ffd6fda70d0015080000000000012ee30200fdff000000000000000000000000000000", b);
    CHECK(n == 63 && s2_report_parse(b, n, &r));
    CHECK(r.buttons == 0xE0000000u && r.lx == 2068 && r.ly == 2093 && r.rx == 2047 && r.ry == 2047 && r.battery_mv == s2_u16(b + 0x1F) && r.battery_mv > 3000 && r.battery_mv < 4400);
    CHECK(!s2_report_parse(b, 0x3B, &r) && !s2_report_parse(b, 0x60, &r) && !s2_report_parse(NULL, 63, &r));
    n = unhex("48520000000001e0ff0f13e882fff77f000000000000000000b1ff5bfef1fda70d00110800000000000116a9b300fdff8d005d0aef0bf0ffefffe7ff000000", b);
    CHECK(s2_report_parse(b, n, &r) && (r.buttons & S2_DOWN) && !(r.buttons & S2_UP));
    CHECK(r.raw[0] == s2_s16(b + 0x30) && r.raw[5] == s2_s16(b + 0x3A));
    CHECK(r.clock_ms == 0x5248u);   // the first four bytes: the controller's clock in milliseconds

    CHECK(fabsf(S2_GYRO_DPS - 0.0607f) < 1e-6f && fabsf(90.f / S2_GYRO_DPS * 0.070f - 103.8f) < 0.2f);

    // Sample times from the controller's clock
    {
        s2_clock c = {0}; unsigned lost = 9; const uint64_t ms = 1000000ull, base = 5000000000ull;
        CHECK(s2_clock_sample(&c, 1000, base, &lost) == base && lost == 0);   // the first report: its arrival
        // a burst: three reports arrive within 1 ms but were sampled 30 ms apart
        uint64_t t1 = s2_clock_sample(&c, 1030, base + 61 * ms, &lost), t2 = s2_clock_sample(&c, 1060, base + 61 * ms + 300000, &lost), t3 = s2_clock_sample(&c, 1090, base + 62 * ms, &lost);
#define NEAR_MS(a, b) ((a) + 200000 > (b) && (b) + 200000 > (a))   // within 0.2 ms: the anchor rises 1 ms a second
        CHECK(NEAR_MS(t1, base + 30 * ms) && NEAR_MS(t2, base + 60 * ms) && t3 == base + 62 * ms);   // 30 ms apart until the arrival caps it (never in the future)
        // a 90 ms step: two reports lost, the gap kept; the second report in a row earlier than the anchor (-28 ms, then -20) moves it, to the later of the two
        uint64_t t4 = s2_clock_sample(&c, 1180, base + 160 * ms, &lost); CHECK(t4 == base + 160 * ms && lost == 2);
        uint64_t same = s2_clock_sample(&c, 1180, base + 161 * ms, &lost); CHECK(same > t4 && same < t4 + ms);   // the same millisecond: still after it
        CHECK(s2_clock_sample(&c, 1210, base + 400 * ms, &lost) == base + 340 * ms);   // arriving late: held to 60 ms behind the arrival
        CHECK(s2_clock_sample(&c, 9000, base + 9000 * ms, &lost) == base + 9000 * ms && lost == 0);   // seconds of silence: starts over at the arrival
        CHECK(s2_clock_sample(&c, 100, base + 9030 * ms, &lost) == base + 9030 * ms);   // the clock went back: starts over too
        // A low-latency link (15 ms): a 30 ms step is one report lost, 45 ms two. Under the old fixed 30 ms both counted as none or one
        s2_clock f = {0};
        CHECK(s2_clock_interval(&f) == 30 && s2_clock_reports(&f, 1000) == 33);   // before the first step: the default interval
        s2_clock_sample(&f, 2000, base, &lost); s2_clock_sample(&f, 2015, base + 15 * ms, &lost);
        CHECK(lost == 0 && s2_clock_interval(&f) == 15 && s2_clock_reports(&f, 1000) == 66);
        s2_clock_sample(&f, 2045, base + 45 * ms, &lost); CHECK(lost == 1);
        s2_clock_sample(&f, 2090, base + 90 * ms, &lost); CHECK(lost == 2);
        s2_clock_sample(&f, 2093, base + 93 * ms, &lost); CHECK(lost == 0 && s2_clock_interval(&f) == 15);   // a step under S2_CLOCK_MIN_MS is not an interval
        // A single short outlier (e.g. during a link-parameter update) or occasional host-clock bursts (side reports) do not drag the interval down
        { s2_clock b = {0}; uint32_t bt = 1000; s2_clock_sample(&b, bt, base, &lost);
          const uint32_t bs[16] = {30, 30, 30, 7, 30, 30, 6, 30, 30, 30, 8, 30, 30, 30, 30, 30};
          for (int i = 0; i < 16; i++) { bt += bs[i]; s2_clock_sample(&b, bt, base + (bt - 1000) * ms, &lost); }
          CHECK(s2_clock_interval(&b) == 30 && s2_clock_reports(&b, 1000) == 33);
          // Connecting at 30 ms then moving to 15 ms: follows within a window
          for (unsigned i = 0; i < S2_CLOCK_WINDOW; i++) { bt += 15; s2_clock_sample(&b, bt, base + (bt - 1000) * ms, &lost); }
          CHECK(s2_clock_interval(&b) == 15 && s2_clock_reports(&b, 1000) == 66); }
        // The host moves the link back to 30 ms: within a window the interval follows, and a 30 ms step is no longer a loss
        for (unsigned i = 1; i <= S2_CLOCK_WINDOW; i++) s2_clock_sample(&f, 2093 + 30 * i, base + (93 + 30 * i) * ms, &lost);
        CHECK(s2_clock_interval(&f) == 30 && lost == 0);
        // The controller's clock jitters by a millisecond: neither a long step nor a short one is a loss; a doubled step still is
        s2_clock j = {0}; const uint32_t steps[] = {15, 16, 14, 15, 16, 15};
        uint32_t at = 3000; s2_clock_sample(&j, at, base, &lost); unsigned jl = 0;
        for (int i = 0; i < 6; i++) { at += steps[i]; s2_clock_sample(&j, at, base + (at - 3000) * ms, &lost); jl += lost; }
        CHECK(jl == 0 && s2_clock_interval(&j) == 15);
        at += 30; s2_clock_sample(&j, at, base + (at - 3000) * ms, &lost); CHECK(lost == 1);
        // steady reports with jittered arrivals integrate a constant rotation exactly: 34 reports of 30 ms at 100 counts
        s2_clock d = {0}; uint64_t prev = 0; double deg = 0;
        for (int i = 0; i < 34; i++) {
            uint64_t arr = base + (uint64_t)i * 30 * ms + (uint64_t)((i * 7919) % 25) * ms;   // 0..24 ms late
            uint64_t t = s2_clock_sample(&d, 2000 + 30 * (unsigned)i, arr, NULL);
            if (prev) deg += 100 * S2_GYRO_DPS * (double)(t - prev) / 1e9;
            prev = t;
        }
        CHECK(fabs(deg - 100 * S2_GYRO_DPS * 0.99) < 0.06 * 100 * S2_GYRO_DPS);   // 33 intervals of 30 ms: 0.99 s of rotation, the arrival jitter mostly gone
        // the anchor is a report with about the least latency, not the first: a first report 20 ms late, then reports 2..12 ms late, sample at the low end of their latency
        s2_clock e = {0}; uint64_t worst = 0;
        for (int i = 0; i < 100; i++) {
            uint64_t sent = base + (uint64_t)i * 30 * ms, arr = sent + (i ? 2 * ms + (uint64_t)((i * 7919) % 11) * ms : 20 * ms);
            uint64_t t = s2_clock_sample(&e, 3000 + 30 * (unsigned)i, arr, NULL);
            if (i > 10 && t - sent > worst) worst = t - sent;
        }
        CHECK(worst >= 2 * ms && worst < 8 * ms);   // two quick reports in a row set it: under 8 ms of the 2..12, far from the first report's 20
        // a controller clock 500 ppm slow (its 30 ms are 30.015 of the host's) for a minute: the anchor follows, the samples stay near their arrival instead of drifting to 60 ms
        s2_clock g = {0}; uint64_t lag_max = 0;
        for (int i = 0; i < 2000; i++) {
            uint64_t sent = base + (uint64_t)i * 30015000ull, arr = sent + 2 * ms + (uint64_t)((i * 7919) % 6) * ms;
            uint64_t t = s2_clock_sample(&g, 3000 + 30 * (unsigned)i, arr, NULL);
            if (i > 100 && arr - t > lag_max) lag_max = arr - t;
        }
        CHECK(lag_max < 8 * ms);   // the arrival jitter (up to 5 ms) and the anchor's rise, not the drift (30 ms over the minute)
        // one report with an unusually short latency (1 ms, the others 5 ms) does not move the anchor: the samples after it stay 5 ms before their arrival
        s2_clock o = {0}; int moved = 0; uint64_t sp_min = ~0ull, prev_o = 0;
        for (int i = 0; i < 200; i++) {
            uint64_t sent = base + (uint64_t)i * 30 * ms, arr = sent + (i == 100 ? 1 : 5) * ms;
            uint64_t t = s2_clock_sample(&o, 3000 + 30 * (unsigned)i, arr, NULL);
            if (i > 100 && (t > arr || arr - t > 100000)) moved++;   // within 0.1 ms of the arrival (the 1 ms a second rise, re-pinned by each report)
            if (prev_o && t - prev_o < sp_min) sp_min = t - prev_o;
            prev_o = t;
        }
        CHECK(!moved && sp_min >= 26 * ms);   // and the early one itself only takes its arrival (26 ms after the last), no sample microseconds apart
        // a controller clock 1000 ppm fast (its 30 ms are 29.97 of the host's), arrivals 2..7 ms late: the times step evenly, not each one its own arrival
        s2_clock fc = {0}; unsigned uneven = 0; uint64_t prev_f = 0;
        for (int i = 0; i < 2000; i++) {
            uint64_t sent = base + (uint64_t)i * 29970000ull, arr = sent + 2 * ms + (uint64_t)((i * 7919) % 6) * ms;
            uint64_t t = s2_clock_sample(&fc, 3000 + 30 * (unsigned)i, arr, NULL);
            if (i > 100 && (t - prev_f < 27 * ms || t - prev_f > 33 * ms)) uneven++;
            prev_f = t;
        }
        CHECK(uneven < 100);   // under 5% of the steps more than 3 ms off 30
        // connecting: a first burst read with the first report's anchor (three reports at once, 60 ms late), then 2 ms reports: only that burst's samples crowd
        s2_clock cb = {0}; unsigned crowded = 0; uint64_t prev_b = 0;
        for (int i = 0; i < 50; i++) {
            uint64_t sent = base + (uint64_t)i * 30 * ms, arr = i < 3 ? base + 62 * ms : sent + 2 * ms;
            uint64_t t = s2_clock_sample(&cb, 3000 + 30 * (unsigned)i, arr, NULL);
            if (prev_b && t - prev_b < 15 * ms) crowded++;
            prev_b = t;
        }
        CHECK(crowded <= 3);
    }
    n = unhex("722e0000080000e0ff0ffff77ff2a77d000000000000000000a000160002ff880d002608000000000001af628a00fdff000000000000000000000000000000", b);
    CHECK(s2_report_parse(b, n, &r) && r.buttons == (0xE0000000u | S2_A) && r.rx == 2034 && r.ry == 2010 && r.lx == 2047 && r.ly == 2047);

    // Command frames
    uint8_t f[64], p[8];
    s2_memory_payload(p, 0x40, S2_ADDR_INFO);
    CHECK(p[0] == 0x40 && p[1] == 0x7E && p[4] == 0x00 && p[5] == 0x30 && p[6] == 0x01 && p[7] == 0);
    CHECK(s2_command(f, sizeof f, S2_CMD_MEMORY, S2_SUB_MEMORY_READ, p, 8) == 16 && f[0] == 0x02 && f[1] == 0x91 && f[2] == 0x01 && f[3] == 0x04 && f[5] == 8 && f[8] == 0x40);
    CHECK(s2_command(f, 7, 1, 1, NULL, 0) == 0 && s2_command(f, 8, 1, 1, NULL, 0) == 8);
    uint8_t rep[] = {0x0c, 0x01, 0x01, 0x04, 0x10, 0x78, 0, 0, 0, 0, 0, 0};
    CHECK(s2_reply_is(rep, sizeof rep, 0x0c) && !s2_reply_is(rep, sizeof rep, 0x09) && !s2_reply_is(rep, 7, 0x0c));
    rep[1] = 3; CHECK(!s2_reply_is(rep, sizeof rep, 0x0c));


    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6}, other[6] = {7, 8, 9, 10, 11, 12};
    s2_advert a;
    uint8_t ad[16] = {0,0,0,0x7e,0x05,0x69,0x20};
    CHECK(!s2_advert_parse(ad, 15, &a));
    CHECK(s2_advert_parse(ad, 16, &a) && a.pairing && a.pid == S2_PID_PRO);
    CHECK(s2_advert_use(&a, mac) == S2_ADV_PAIR && s2_advert_use(&a, NULL) == S2_ADV_TAKE);
    memcpy(ad + 10, mac, 6);
    CHECK(s2_advert_parse(ad, 16, &a) && !a.pairing && s2_advert_use(&a, mac) == S2_ADV_WAKE);
    CHECK(s2_advert_use(&a, other) == S2_ADV_IGNORE && s2_advert_use(&a, NULL) == S2_ADV_IGNORE);
    ad[5] = 0x66; CHECK(!s2_advert_parse(ad, sizeof ad, &a));
    ad[5] = 0x67; CHECK(!s2_advert_parse(ad, sizeof ad, &a));
    ad[5] = 0x69; ad[3] = 0; CHECK(!s2_advert_parse(ad, sizeof ad, &a));
    uint8_t hp[S2_PAIR_HOST_LEN], kp[S2_PAIR_KEY_LEN], key[16];
    for (int i = 0; i < 16; i++) key[i] = (uint8_t)(0xA0 + i);
    s2_pair_host_payload(hp, mac); s2_pair_key_payload(kp, key);
    n = unhex("15910101000e00000002010203040506010203040506", b);
    CHECK(s2_command(f, sizeof f, S2_CMD_PAIR, S2_SUB_PAIR_HOST, hp, sizeof hp) == n && !memcmp(f, b, n));
    CHECK(kp[0] == 0 && kp[1] == 0xA0 && kp[16] == 0xAF);
    CHECK(s2_command(f, sizeof f, S2_CMD_PAIR, S2_SUB_PAIR_KEY1, kp, sizeof kp) == 8 + 17 && f[3] == 0x04 && f[5] == 17);
    uint8_t done_rep[] = {0x15, 0x01, 0x01, 0x03, 0x10, 0x78, 0x00, 0x00, 0x01};   // the controller's answer to the last step, as recorded
    CHECK(s2_reply_is(done_rep, sizeof done_rep, S2_CMD_PAIR));

    // Factory shipping mode (0x1FD000): 00 00 00 00 followed by 0xFF filler; console BLE init commands 0x07/0x01 and 0x16/0x01
    {
        uint8_t sh[S2_SHIPMENT_CHECK]; memset(sh, 0xFF, sizeof sh);
        CHECK(!s2_shipment_active(sh, sizeof sh) && s2_shipment_cleared(sh, sizeof sh));   // cleared (all 0xFF)
        memset(sh, 0, 4);
        CHECK(s2_shipment_active(sh, sizeof sh) && !s2_shipment_cleared(sh, sizeof sh));   // factory shipping mode
        CHECK(!s2_shipment_active(sh, 0x1F) && !s2_shipment_active(NULL, sizeof sh));      // too short or NULL
        sh[12] = 0x00; CHECK(!s2_shipment_active(sh, sizeof sh));                          // non-0xFF after marker: not shipping mode
        memset(sh, 0, sizeof sh); CHECK(!s2_shipment_active(sh, sizeof sh) && !s2_shipment_cleared(sh, sizeof sh));   // all-zero filler
        memset(sh, 0xFF, sizeof sh); sh[0] = 0x01; CHECK(!s2_shipment_active(sh, sizeof sh) && !s2_shipment_cleared(sh, sizeof sh));
        memset(sh, 0xFF, 4); CHECK(!s2_shipment_cleared(sh, 3) && !s2_shipment_cleared(NULL, 4));
        uint8_t init07[8], init16[8];
        unhex("0791010100000000", init07); unhex("1691010100000000", init16);
        CHECK(s2_command(f, sizeof f, S2_CMD_INIT_07, S2_SUB_INIT, NULL, 0) == 8 && !memcmp(f, init07, 8));
        CHECK(s2_command(f, sizeof f, S2_CMD_INIT_16, S2_SUB_INIT, NULL, 0) == 8 && !memcmp(f, init16, 8));
    }


    uint16_t vid, pid; char serial[15];
    uint8_t info[64] = {0};
    memset(info + 2, 'A', 14);
    info[18] = 0x7e; info[19] = 5; info[20] = 0x69; info[21] = 0x20;
    CHECK(s2_info_parse(info, sizeof info, &vid, &pid, serial) && vid == S2_VENDOR_ID && pid == S2_PID_PRO && strlen(serial) == 14);
    CHECK(!s2_info_parse(info, 21, &vid, &pid, serial));
    s2_cal c; n = unhex("2ff87c97944c9d9446ffff", b);
    CHECK(!s2_cal_blank(b, n) && s2_cal_parse(b, n, &c) && c.cx == 2095 && c.cy == 1999 && c.maxx == 1175 && c.maxy == 1225 && c.minx == 1181 && c.miny == 1129);
    float x, y;
    s2_cal_apply(&c, 3270, 1999, &x, &y); CHECK(x == 1.f && y == 0.f);
    s2_cal_apply(&c, 2095 + 20, 1999 - 20, &x, &y); CHECK(x == 0.f && y == 0.f);       // inside the dead zone
    s2_cal_apply(&c, 2095 - 1181, 1999 + 2000, &x, &y); CHECK(x == -1.f && y == 1.f);   // past the travel clamps
    s2_cal_apply(NULL, 2048, 2048, &x, &y); CHECK(x == 0.f && y == 0.f);
    s2_cal blank; n = unhex("ffffffffffffffffffffff", b); s2_cal_default(&blank);
    CHECK(s2_cal_blank(b, n) && !s2_cal_parse(b, n, &blank) && !blank.valid);
    s2_cal_apply(&blank, 2048 + 1200, 2048, &x, &y); CHECK(x == 1.f);   // an uncalibrated stick uses the typical travel

    // The dead zone (nxnative #2245). A stick of 1200 counts each way with no dead zone of its own takes S2_DEAD_SHARE, 120 counts. With 40 counts per axis and no scale (before),
    // 41 counts read 41 / 1200 = 3.4 % and a Pro Controller 2's right stick at rest 60 counts off its centre read 5 %; now both read 0, and the output grows from 0 past the edge
    { s2_cal r = {2048, 2048, 1200, 1200, 1200, 1200, 1, 0};
      s2_cal_apply(&r, 2048 + 41, 2048, &x, &y); CHECK(x == 0.f && y == 0.f);
      s2_cal_apply(&r, 2048 + 60, 2048 - 60, &x, &y); CHECK(x == 0.f && y == 0.f);   // 85 counts from the centre, inside the round dead zone
      s2_cal_apply(&r, 2048 + 121, 2048, &x, &y); CHECK(x > 0.f && x < 0.002f && y == 0.f);
      s2_cal_apply(&r, 2048 + 600, 2048, &x, &y); CHECK(fabsf(x - 0.4f / 0.9f) < 1e-5f);
      s2_cal_apply(&r, 2048 + 200, 2048 + 60, &x, &y); CHECK(x > 0.f && y > 0.f && fabsf(y / x - 0.3f) < 1e-4f);   // round: the small y stays, in proportion (a dead zone per axis zeroed it)
      s2_cal_apply(&r, 2048 - 1200, 2048 + 1200, &x, &y); CHECK(x == -1.f && y == 1.f); }   // a corner still reaches full x and y

    // Stick parameters: a Pro Controller 2's first factory block (ndeadly/switch2_controller_research, memory_layout.md 0x13080 and its calibration at 0x130A8): dead zone 160 counts,
    // 10.3 % of its travel of 1510 to 1594, its own
    n = unhex("01add99a555665a0000aa0000ae2200ee2200e9aadd99aadd90aa5500aa5502ff6622ff6620affff" "b36783" "2e665e" "3a065f", b);
    CHECK(n == S2_STICK_BLOCK && s2_params_dead(b, n) == 160.f);
    CHECK(s2_cal_from_flash(b, n, NULL, 0, &c) == 1 && c.cx == 1971 && c.cy == 2102 && c.maxx == 1582 && c.maxy == 1510 && c.minx == 1594 && c.miny == 1520 && c.dead == 160.f);
    CHECK(fabsf(s2_cal_dead_own(&c) - 160.f / 1551.5f) < 1e-5f && s2_cal_dead_share(&c) == s2_cal_dead_own(&c));
    s2_cal_apply(&c, 1971 + 150, 2102, &x, &y); CHECK(x == 0.f);   // 150 counts: inside its 160
    s2_cal_apply(&c, 1971 + 170, 2102, &x, &y); CHECK(x > 0.f);
    // A user calibration (magic skipped) replaces the centre and travel and keeps the dead zone; a blank one leaves the factory's
    { uint8_t u[16]; size_t un = unhex("2ff87c97944c9d9446ffff", u);
      CHECK(s2_cal_from_flash(b, n, u, un, &c) == 2 && c.cx == 2095 && c.maxx == 1175 && c.dead == 160.f);
      un = unhex("ffffffffffffffffffffff", u);
      CHECK(s2_cal_from_flash(b, n, u, un, &c) == 1 && c.cx == 1971 && c.dead == 160.f); }
    // No block, a blank one, or a value no dead zone could be: the default share
    CHECK(s2_cal_from_flash(NULL, 0, NULL, 0, &c) == 0 && c.dead == 0 && !c.valid && s2_cal_dead_share(&c) == S2_DEAD_SHARE);
    memset(b, 0xFF, S2_STICK_BLOCK); CHECK(s2_params_dead(b, S2_STICK_BLOCK) == 0.f && s2_cal_from_flash(b, S2_STICK_BLOCK, NULL, 0, &c) == 0);
    { s2_cal r = {2048, 2048, 1200, 1200, 1200, 1200, 1, 20}; CHECK(s2_cal_dead_own(&r) == 0 && s2_cal_dead_share(&r) == S2_DEAD_SHARE);   // 1.7 %
      r.dead = 600; CHECK(s2_cal_dead_own(&r) == 0 && s2_cal_dead_share(&r) == S2_DEAD_SHARE); }                                      // 50 %


    float acc[3], rot[3];
    // A Pro Controller 2's recorded samples (nxnative #2245): flat and still, gravity straight down; held with its top tipped up toward the screen, gravity toward the player (-y)
    // and down, with no roll (the Pro Controller 1's map made that about 50 degrees of roll)
    { int16_t pf[6] = {-164, -584, 4193, 0, 0, 0}, ph[6] = {-73, 3227, 2597, 0, 0, 0};
      s2_motion(pf, s2_map_pro, NULL, S2_GYRO_RAD, acc, rot); CHECK(fabsf(acc[2] + 1.02f) < 0.02f && fabsf(acc[0]) < 0.05f && fabsf(acc[1]) < 0.15f);
      s2_motion(ph, s2_map_pro, NULL, S2_GYRO_RAD, acc, rot); CHECK(acc[1] < -0.7f && acc[2] < -0.5f && fabsf(acc[0]) < 0.05f);
    }
    // Rest offset: a second of nearly constant samples is learned, motion resets, a large offset is not rest
    s2_rest rs; memset(&rs, 0, sizeof rs); int16_t q[6] = {0, 0, 4096, 18, -20, -4};
    for (int i = 0; i < S2_REST_N - 1; i++) { q[3] = 18 + (i & 1); s2_rest_update(&rs, q); }
    CHECK(!rs.have); q[3] = 18; s2_rest_update(&rs, q);
    CHECK(rs.have && fabsf(rs.bias[0] - 18.5f) < 1.f && fabsf(rs.bias[1] + 20.f) < 0.01f && fabsf(rs.bias[2] + 4.f) < 0.01f);
    for (int i = 0; i < S2_REST_N * 2; i++) { q[3] = i % 2 ? 500 : -500; s2_rest_update(&rs, q); }   // shaking: never learned
    CHECK(fabsf(rs.bias[0] - 18.5f) < 1.f);
    s2_rest big; memset(&big, 0, sizeof big); int16_t z[6] = {0, 0, 4096, 200, 0, 0};
    for (int i = 0; i < S2_REST_N; i++) s2_rest_update(&big, z);
    CHECK(!big.have);   // 200 counts (14 degrees per second) is a turn, not rest
    // At 15 ms a report the second of rest is 66 samples: 65 still ones are not rest yet
    s2_rest fast; memset(&fast, 0, sizeof fast); fast.need = 66; int16_t still[6] = {0, 0, 4096, 18, -20, -4};
    for (int i = 0; i < 65; i++) s2_rest_update(&fast, still);
    CHECK(!fast.have); s2_rest_update(&fast, still); CHECK(fast.have && fabsf(fast.bias[0] - 18.f) < 0.01f);
    int8_t mp[6] = {1, 2, 3, 4, 5, 6};
    CHECK(s2_map_parse("3,-2,1,6,-5,4", mp) && mp[0] == 3 && mp[1] == -2 && mp[2] == 1 && mp[3] == 6 && mp[4] == -5 && mp[5] == 4);
    CHECK(!s2_map_parse("1,2,3,4,5", mp) && !s2_map_parse("1,2,3,4,5,7", mp) && !s2_map_parse("1,2,3,4,5,0", mp) && !s2_map_parse("1,2,3,4,5,6,7", mp) && !s2_map_parse("x", mp) && !s2_map_parse(NULL, mp) && mp[0] == 3);

    // Rumble: the frequency code is logarithmic (code 333 at 110 Hz, 96 an octave); 320 Hz is 0x1E1, the high-band default other drivers send
    CHECK(s2_freq_code(110) == 333 && s2_freq_code(220) == 429 && s2_freq_code(160) == 385 && s2_freq_code(320) == 0x1E1);
    CHECK(s2_freq_code(1) == 0 && s2_freq_code(1e6f) == 1023 && s2_freq_code(NAN) == 0 && fabsf(s2_freq_hz(429) - 220.f) < 0.01f);
    // A sample: low frequency, low amplitude, high frequency, high amplitude, 10 bits each, little endian
    s2_haptic hz = {385, 1023, 481, 1023}; uint8_t s5[5]; s2_haptic_pack(&hz, s5);
    uint64_t packed = (uint64_t)s5[0] | (uint64_t)s5[1] << 8 | (uint64_t)s5[2] << 16 | (uint64_t)s5[3] << 24 | (uint64_t)s5[4] << 32;
    CHECK((packed & 0x3FF) == 385 && (packed >> 10 & 0x3FF) == 1023 && (packed >> 20 & 0x3FF) == 481 && (packed >> 30 & 0x3FF) == 1023);
    uint8_t pk[33];
    s2_haptic quiet = s2_haptic_from(0, 160, 0, 320); CHECK(!s2_haptic_on(&quiet) && quiet.lf_hz == 385 && quiet.hf_hz == 481);
    s2_haptic full = s2_haptic_from(1, 160, 1, 320); CHECK(full.lf_amp == 1023 && full.hf_amp == 1023 && s2_haptic_on(&full));
    s2_haptic wild = s2_haptic_from(5, 9000, -1, 0); CHECK(wild.lf_amp == 1023 && wild.lf_hz == s2_freq_code(9000) && wild.hf_amp == 0 && wild.hf_hz == 0);   // as the console codes them
    s2_haptic nan = s2_haptic_from(NAN, NAN, 0.25f, INFINITY); CHECK(nan.lf_amp == 0 && nan.lf_hz == 0 && nan.hf_amp == 256 && nan.hf_hz == 1023);
    // The console's rounding: truncate, then the nearer of that code and the next, in hertz (amplitude: in 0..1)
    CHECK(s2_amp_code(0.25f) == 256 && s2_amp_code(0.5f) == 511 /* 511.5: a tie keeps the lower */ && s2_amp_code(0.0004f) == 0 && s2_amp_code(0.0006f) == 1 && s2_amp_code(2.f) == 1023 && s2_amp_code(-1.f) == 0);
    CHECK(fabsf(s2_freq_hz(s2_freq_code(482.6f)) - 482.6f) <= fabsf(s2_freq_hz((uint16_t)(s2_freq_code(482.6f) + 1)) - 482.6f));
    { s2_haptic three[3] = {hz, quiet, full}; uint8_t q5[5]; s2_haptic_pack(&quiet, q5);   // three samples, played in turn
      CHECK(s2_rumble_packet3(pk, three, three, 2) == 33 && pk[1] == 0x72 && !memcmp(pk + 2, s5, 5) && !memcmp(pk + 7, q5, 5) && pk[17] == 0x72); }   // 0x40 | 3 samples << 4 | sequence
    { float lo = 0.8f, hi = 0.7f; s2_rumble_cap(&lo, &hi); CHECK(fabsf(lo + hi - 0.98f) < 1e-5f && fabsf(lo / hi - 0.8f / 0.7f) < 1e-4f);   // over 1: scaled to 0.98 together
      lo = 0.5f; hi = 0.1f; s2_rumble_cap(&lo, &hi); CHECK(fabsf(lo - 0.49f) < 1e-6f && fabsf(hi - 0.098f) < 1e-6f); }
    // Rumble timing: each value plays once, in the first 5 ms slot ending after it was set
    {   const uint64_t ms = 1000000; s2_rumble_log lg; memset(&lg, 0, sizeof lg); s2_rumble_cursor c; memset(&c, 0, sizeof c);
        s2_haptic on2[2] = {{385, 600, 481, 0}, {385, 0, 481, 0}}, off2[2] = {{385, 0, 481, 0}, {385, 0, 481, 0}}, r2[2] = {{385, 0, 481, 0}, {385, 900, 481, 0}};
        s2_rumble_log_add(&lg, 101 * ms, on2); s2_rumble_log_add(&lg, 106 * ms, off2);   // a one-step pulse: on at 101 ms, off at 106 ms
        s2_rumble_resync(&c, 120 * ms, 5 * ms); CHECK(c.end == 100 * ms);   // three slots up to 115 ms
        unsigned got = 0; for (int k = 0; k < 3; k++) { s2_rumble_slot(&lg, &c); got |= (unsigned)(c.now[0].lf_amp == 600) << k; }
        CHECK(got == 1 && c.end == 115 * ms && c.next == 2);   // played in the first slot only: one sample, not until the packet's end
        s2_rumble_log_add(&lg, 116 * ms, r2);
        s2_rumble_slot(&lg, &c); CHECK(c.next == 3 && c.now[1].lf_amp && c.end == 120 * ms);
        s2_rumble_log_add(&lg, 121 * ms, on2); s2_rumble_log_add(&lg, 122 * ms, off2);   // two in one slot: the second waits for the next
        s2_rumble_slot(&lg, &c); CHECK(c.now[0].lf_amp == 600); s2_rumble_slot(&lg, &c); CHECK(c.now[0].lf_amp == 0 && c.end == 130 * ms);
        s2_rumble_slot(&lg, &c); CHECK(c.now[0].lf_amp == 0 && c.end == 135 * ms);   // nothing new: the value before repeats
        for (int i = 0; i < 10; i++) s2_rumble_log_add(&lg, (136 + i) * ms, i & 1 ? off2 : on2);   // a pile-up: no value waits more than five slots
        for (int k = 0; k < 12; k++) s2_rumble_slot(&lg, &c);
        CHECK(c.next == lg.n);
        s2_rumble_resync(&c, 1000 * ms, 5 * ms); CHECK(c.end == 980 * ms);   // a tick long after: starts again
        s2_rumble_resync(&c, 1010 * ms, 5 * ms); CHECK(c.end == 980 * ms); }   // within a packet: the slots carry on

    printf("Switch 2 Pro protocol: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
