/* Adapted from seedds/nxnative e80b2518f11b7c0ef5688456a4425d4801a8200a, dm/host.
MIT License

Copyright (c) 2026 seedds

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
// Nintendo Switch 2 Pro Controller. The transport lives in switch2_pro.m.
// Adapted from nxnative's switch2_proto.h and stick_deadzone.h. The layout
// follows the research credited there (including ndeadly/switch2_controller_research).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
// Rescale the radial dead zone once, preserving the direction of the stick.
static inline void s2_deadzone(float x, float y, float dz, float *ox, float *oy) {
    if (dz <= 0.f) {
        *ox = fmaxf(-1.f, fminf(1.f, x));
        *oy = fmaxf(-1.f, fminf(1.f, y));
        return;
    }
    if (dz >= 1.f) { *ox = *oy = 0.f; return; }
    float r = hypotf(x, y);
    if (r <= dz) { *ox = *oy = 0.f; return; }
    float k = (r - dz) / ((1.f - dz) * r);
    *ox = fmaxf(-1.f, fminf(1.f, x * k));
    *oy = fmaxf(-1.f, fminf(1.f, y * k));
}

#define S2_COMPANY_ID 0x0553
#define S2_VENDOR_ID  0x057E
#define S2_PID_PRO 0x2069

// GATT characteristics of the proprietary service. Every write is Write Without Response.
#define S2_UUID_INPUT   "AB7DE9BE-89FE-49AD-828F-118F09DF7FD2"   // notifications: 63-byte input reports
#define S2_UUID_CMD_WR  "649D4AC9-8EB7-4E6C-AF44-1EA54FE5F005"   // commands
#define S2_UUID_CMD_RSP "C765A961-D9D8-4D36-A20A-5315B111836A"   // command replies (notifications)

enum { S2_CMD_MEMORY = 0x02, S2_CMD_INIT_07 = 0x07, S2_CMD_LEDS = 0x09, S2_CMD_FEATURE = 0x0C, S2_CMD_PAIR = 0x15, S2_CMD_INIT_16 = 0x16 };
enum { S2_SUB_MEMORY_READ = 0x04, S2_SUB_INIT = 0x01, S2_SUB_LEDS_SET = 0x07, S2_SUB_FEATURE_SET = 0x02, S2_SUB_FEATURE_ENABLE = 0x04,
       S2_SUB_PAIR_HOST = 0x01, S2_SUB_PAIR_KEY1 = 0x04, S2_SUB_PAIR_KEY2 = 0x02, S2_SUB_PAIR_DONE = 0x03 };
// Buttons, sticks, motion, battery current and magnetometer.
#define S2_FEATURES (0x01 | 0x02 | 0x04 | 0x20 | 0x80)
enum { S2_ADDR_INFO = 0x00013000u, S2_ADDR_STICK1 = 0x00013080u, S2_ADDR_STICK2 = 0x000130C0u, S2_ADDR_USER_STICK1 = 0x001FC042u, S2_ADDR_USER_STICK2 = 0x001FC062u, S2_ADDR_SHIPMENT = 0x001FD000u };
// Each stick's factory block (S2_ADDR_STICK1 / 2): its stick parameters (S2_STICK_PARAMS bytes), then its calibration (9 bytes: 0x130A8, 0x130E8)
enum { S2_STICK_PARAMS = 0x28, S2_STICK_BLOCK = S2_STICK_PARAMS + 9 };

// Raw button bits at offset 4, little endian.
enum {
    S2_Y = 0x1, S2_X = 0x2, S2_B = 0x4, S2_A = 0x8, S2_R = 0x40, S2_ZR = 0x80, S2_MINUS = 0x100, S2_PLUS = 0x200,
    S2_RSTICK = 0x400, S2_LSTICK = 0x800, S2_HOME = 0x1000, S2_CAPTURE = 0x2000, S2_C = 0x4000,
    S2_DOWN = 0x10000, S2_UP = 0x20000, S2_RIGHT = 0x40000, S2_LEFT = 0x80000, S2_L = 0x400000, S2_ZL = 0x800000,
    S2_GR = 0x1000000, S2_GL = 0x2000000,
};

static inline uint16_t s2_u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static inline uint32_t s2_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline int16_t s2_s16(const uint8_t *p) { return (int16_t)s2_u16(p); }

typedef struct {
    uint32_t clock_ms, buttons;
    uint16_t lx, ly, rx, ry;
    int16_t raw[6];
    uint16_t battery_mv;
} s2_report;

// A 63-byte input notification (the same characteristic also carries longer audio packets; the length tells them apart)
static inline int s2_report_parse(const uint8_t *d, size_t n, s2_report *r) {
    if (r) memset(r, 0, sizeof *r);
    if (!d || !r || n < 0x3C || n > 0x50) return 0;
    r->clock_ms = s2_u32(d); r->buttons = s2_u32(d + 4);
    uint32_t a = (uint32_t)d[10] | (uint32_t)d[11] << 8 | (uint32_t)d[12] << 16, b = (uint32_t)d[13] | (uint32_t)d[14] << 8 | (uint32_t)d[15] << 16;
    r->lx = (uint16_t)(a & 0xFFF); r->ly = (uint16_t)(a >> 12); r->rx = (uint16_t)(b & 0xFFF); r->ry = (uint16_t)(b >> 12);
    r->battery_mv = s2_u16(d + 0x1F);
    for (int i = 0; i < 6; i++) r->raw[i] = s2_s16(d + 0x30 + 2 * i);
    return 1;
}

// Command frame: cmd, 0x91, transport 0x01 (Bluetooth), subcommand, 0, payload length, 0, 0, payload. Returns the frame length, 0 when it does not fit.
static inline size_t s2_command(uint8_t *out, size_t cap, uint8_t cmd, uint8_t sub, const uint8_t *payload, size_t n) {
    if (!out || n > 0xFF || cap < 8 + n) return 0;
    out[0] = cmd; out[1] = 0x91; out[2] = 0x01; out[3] = sub; out[4] = 0; out[5] = (uint8_t)n; out[6] = out[7] = 0;
    if (n) memcpy(out + 8, payload, n);
    return 8 + n;
}
// Memory read payload: length, 0x7E, 0, 0, address (little endian). The reply is the 8-byte frame header, the same 8 bytes echoed (length, 0x7E, 0, 0, address), then the data.
static inline void s2_memory_payload(uint8_t out[8], uint8_t len, uint32_t addr) {
    out[0] = len; out[1] = 0x7E; out[2] = out[3] = 0;
    out[4] = (uint8_t)addr; out[5] = (uint8_t)(addr >> 8); out[6] = (uint8_t)(addr >> 16); out[7] = (uint8_t)(addr >> 24);
}
#define S2_REPLY_DATA 16   // offset of the data in a memory-read reply
// A command reply is for command cmd when it starts with it and byte 1 is 1 (done) or 2 (status)
static inline int s2_reply_is(const uint8_t *d, size_t n, uint8_t cmd) { return d && n >= 8 && d[0] == cmd && (d[1] == 1 || d[1] == 2); }

// Advertisement (manufacturer data after the two company-id bytes): vendor id at 3, product id at 5; six bytes from offset 10 are the host the controller wakes toward (little
// endian), all zero in pairing mode (Sync held until the player lights sweep)
typedef struct { uint16_t vid, pid; int pairing; uint8_t host[6]; } s2_advert;
static inline int s2_advert_parse(const uint8_t *d, size_t n, s2_advert *a) {
    if (a) memset(a, 0, sizeof *a);
    if (!d || !a || n < 16) return 0;
    a->vid = s2_u16(d + 3); a->pid = s2_u16(d + 5);
    a->pairing = 1; for (int i = 10; i < 16; i++) { a->host[i - 10] = d[i]; if (d[i]) a->pairing = 0; }
    return a->vid == S2_VENDOR_ID && a->pid == S2_PID_PRO;
}
// What the host does with an advertisement. host: this host's Bluetooth address (little endian), NULL when it cannot be known.
// In pairing mode the controller is bonded to this host (S2_ADV_PAIR), or used without bonding when the address is unknown (S2_ADV_TAKE: it needs Sync again next time).
// A wake toward this host is connected (S2_ADV_WAKE). A wake toward another host (a nearby Switch 2) is left alone, and nothing is written to it.
enum { S2_ADV_IGNORE, S2_ADV_WAKE, S2_ADV_PAIR, S2_ADV_TAKE };
static inline int s2_advert_use(const s2_advert *a, const uint8_t *host) {
    if (a->pairing) return host ? S2_ADV_PAIR : S2_ADV_TAKE;
    return host && !memcmp(a->host, host, 6) ? S2_ADV_WAKE : S2_ADV_IGNORE;
}

// Bonding, the console's 0x15 commands, in order: the host's address (S2_SUB_PAIR_HOST: 0x00, 0x02, the address twice, little endian), two 16-byte keys after a 0x00
// (S2_SUB_PAIR_KEY1, S2_SUB_PAIR_KEY2), then S2_SUB_PAIR_DONE with 0x00. From then on a button press wakes the controller with an advertisement naming this host, and it connects
// without Sync. Generate new random values on each explicit pairing.
#define S2_PAIR_HOST_LEN 14
#define S2_PAIR_KEY_LEN 17
static inline void s2_pair_host_payload(uint8_t out[S2_PAIR_HOST_LEN], const uint8_t host[6]) { out[0] = 0x00; out[1] = 0x02; memcpy(out + 2, host, 6); memcpy(out + 8, host, 6); }
static inline void s2_pair_key_payload(uint8_t out[S2_PAIR_KEY_LEN], const uint8_t key[16]) { out[0] = 0x00; memcpy(out + 1, key, 16); }

// Factory shipping mode (ndeadly/switch2_controller_research memory_layout.md, BlueRetro #1249): a new controller that has never paired with a Switch 2 console ships
// with 00 00 00 00 at S2_ADDR_SHIPMENT (the rest of its 0x1000-byte sector is 0xFF) and ignores button presses while asleep, waking only on Sync or USB-C power even
// after bonding with 0x15. The console's BLE init sends 0x07/0x01 and 0x16/0x01. Checking both the zero marker and the 0xFF filler across
// S2_SHIPMENT_CHECK bytes avoids mistaking unimplemented all-zero flash or unrelated data for shipping mode.
#define S2_SHIPMENT_CHECK 0x40
static inline int s2_shipment_active(const uint8_t *d, size_t n) {
    if (!d || n < 0x20 || d[0] || d[1] || d[2] || d[3]) return 0;
    for (size_t i = 4; i < n; i++) if (d[i] != 0xFF) return 0;
    return 1;
}
static inline int s2_shipment_cleared(const uint8_t *d, size_t n) {
    return d && n >= 4 && d[0] == 0xFF && d[1] == 0xFF && d[2] == 0xFF && d[3] == 0xFF;
}

// The controller info block (0x40 bytes at S2_ADDR_INFO): serial at 2 (14 characters), vendor id at 18, product id at 20
static inline int s2_info_parse(const uint8_t *d, size_t n, uint16_t *vid, uint16_t *pid, char serial[15]) {
    if (!d || n < 0x16) return 0;
    *vid = s2_u16(d + 18); *pid = s2_u16(d + 20);
    memcpy(serial, d + 2, 14); serial[14] = 0;
    for (int i = 0; i < 14; i++) if (serial[i] < 0x20 || serial[i] > 0x7e) serial[i] = '?';
    return 1;
}

// Stick calibration (0x0B bytes): centre, maximum and minimum travel, each a packed 12-bit pair
typedef struct { float cx, cy, maxx, maxy, minx, miny; int valid; float dead; } s2_cal;   // dead: the stick's own dead zone in raw counts (s2_params_dead), 0 when unknown
static inline void s2_cal_default(s2_cal *c) { c->cx = c->cy = 2048; c->maxx = c->maxy = c->minx = c->miny = 1200; c->valid = 0; c->dead = 0; }
static inline int s2_cal_blank(const uint8_t *d, size_t n) { return !d || n < 3 || (d[0] == 0xFF && d[1] == 0xFF && d[2] == 0xFF); }
static inline int s2_cal_parse(const uint8_t *d, size_t n, s2_cal *c) {
    if (!d || !c || n < 9 || s2_cal_blank(d, n)) return 0;
    uint32_t p = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16, q = (uint32_t)d[3] | (uint32_t)d[4] << 8 | (uint32_t)d[5] << 16, r = (uint32_t)d[6] | (uint32_t)d[7] << 8 | (uint32_t)d[8] << 16;
    c->cx = (float)(p & 0xFFF); c->cy = (float)(p >> 12);
    c->maxx = (float)(q & 0xFFF); c->maxy = (float)(q >> 12);   // travel above and below the centre, not absolute positions
    c->minx = (float)(r & 0xFFF); c->miny = (float)(r >> 12);
    c->valid = c->maxx > 100 && c->maxy > 100 && c->minx > 100 && c->miny > 100;
    return c->valid;
}

// The third packed pair in the stick parameter block carries the radial
// dead zone in raw counts. Validate its shape and share of the stick travel.
static inline float s2_params_dead(const uint8_t *d, size_t n) {
    if (!d || n < S2_STICK_PARAMS || d[0] == 0xFF) return 0;
    const uint8_t *t = d + 1 + 3 * 2;   // the third pair
    uint32_t p = (uint32_t)t[0] | (uint32_t)t[1] << 8 | (uint32_t)t[2] << 16, x = p & 0xFFF, y = p >> 12;
    if (x != y || x == 0 || x == 0xFFF) return 0;   // the pairs of these values hold the same x and y
    return (float)x;
}

// One stick's calibration from its factory block (S2_STICK_BLOCK bytes at S2_ADDR_STICK1 / 2: the parameters, then the calibration) and its user calibration (0x0B bytes at
// S2_ADDR_USER_STICK1 / 2, blank unless the stick was calibrated on a console; either may be NULL): the user's centre and travel when set, else the factory's, and the dead zone
// from the parameters either way. Returns 2 for the user's calibration, 1 for the factory's, 0 for none (c keeps the typical travel, s2_cal_default, and any dead zone read).
static inline int s2_cal_from_flash(const uint8_t *block, size_t n, const uint8_t *user, size_t un, s2_cal *c) {
    s2_cal_default(c); s2_cal t;
    if (block && n >= S2_STICK_PARAMS) c->dead = s2_params_dead(block, n);
    float dead = c->dead;
    if (user && s2_cal_parse(user, un, &t)) { *c = t; c->dead = dead; return 2; }
    if (block && n >= S2_STICK_BLOCK && s2_cal_parse(block + S2_STICK_PARAMS, n - S2_STICK_PARAMS, &t)) { *c = t; c->dead = dead; return 1; }
    return 0;
}

// The share of the travel a stick's dead zone takes when the stick has none of its own (none read, or one outside S2_DEAD_MIN..S2_DEAD_MAX): the Pro Controller 2's value
#define S2_DEAD_SHARE 0.10f
#define S2_DEAD_MIN 0.03f
#define S2_DEAD_MAX 0.25f
// The stick's own dead zone as a share of its mean travel, 0 when it has none to trust
static inline float s2_cal_dead_own(const s2_cal *c) {
    float travel = (c->maxx + c->minx + c->maxy + c->miny) / 4, share = travel > 0 ? c->dead / travel : 0;
    return share >= S2_DEAD_MIN && share <= S2_DEAD_MAX ? share : 0;
}
static inline float s2_cal_dead_share(const s2_cal *c) { float own = s2_cal_dead_own(c); return own > 0 ? own : S2_DEAD_SHARE; }
static inline float s2_cal_default_dead(const s2_cal *c) {
    s2_cal d; if (!c || !c->valid) { s2_cal_default(&d); if (c) d.dead = c->dead; c = &d; }
    return s2_cal_dead_share(c);
}
static inline void s2_cal_apply_dead(const s2_cal *c, uint16_t rawx, uint16_t rawy, float dead, float *x, float *y) {
    s2_cal d; if (!c || !c->valid) { s2_cal_default(&d); if (c) d.dead = c->dead; c = &d; }
    float sx = (float)rawx - c->cx, sy = (float)rawy - c->cy;
    float tx = sx >= 0 ? c->maxx : c->minx, ty = sy >= 0 ? c->maxy : c->miny;
    float nx = tx > 0 ? sx / tx : 0, ny = ty > 0 ? sy / ty : 0;
    s2_deadzone(nx, ny, dead, x, y);
}
static inline void s2_cal_apply(const s2_cal *c, uint16_t rawx, uint16_t rawy, float *x, float *y) {
    s2_cal_apply_dead(c, rawx, rawy, s2_cal_default_dead(c), x, y);
}

// Physical positions in controller_map.h order. Its default map turns south
// into B, east into A, west into Y and north into X. Never pass raw bits on.
static inline uint32_t s2_physical(uint32_t b) {
    static const uint32_t masks[] = {
        S2_B, S2_A, S2_Y, S2_X, S2_LSTICK, S2_RSTICK, S2_L, S2_R,
        S2_ZL, S2_ZR, S2_PLUS, S2_MINUS, S2_LEFT, S2_UP, S2_RIGHT, S2_DOWN
    };
    uint32_t m = 0;
    for (unsigned i = 0; i < sizeof masks / sizeof *masks; ++i)
        if (b & masks[i]) m |= 1u << i;
    return m;
}
static inline void s2_stick(const s2_cal *cal, uint16_t x, uint16_t y, int32_t axes[2]) {
    float sx, sy;
    s2_cal_apply(cal, x, y, &sx, &sy);
    axes[0] = (int32_t)lrintf(sx * 32767.f);
    axes[1] = (int32_t)lrintf(sy * 32767.f);
}

#define S2_UUID_VIB_PRO      "CC483F51-9258-427D-A939-630C31F72B05"

typedef struct { uint16_t lf_hz, lf_amp, hf_hz, hf_amp; } s2_haptic;   // *_hz: the frequency code (s2_freq_code), *_amp: 0..1023
static inline void s2_haptic_pack(const s2_haptic *v, uint8_t out[5]) {
    uint64_t x = (uint64_t)(v->lf_hz & 0x3FF) | (uint64_t)(v->lf_amp & 0x3FF) << 10 | (uint64_t)(v->hf_hz & 0x3FF) << 20 | (uint64_t)(v->hf_amp & 0x3FF) << 30;
    for (int i = 0; i < 5; i++) out[i] = (uint8_t)(x >> (8 * i));
}
static inline float s2_freq_hz(uint16_t code) { return 110.f * exp2f(((float)code - 333.f) / 96.f); }
// Hz to code as the console rounds it (checked against its own encoder on 200,000 random values): the hertz clamped to 9.935..16034, the code truncated, then of it and the next one
// the one whose frequency is nearer
static inline uint16_t s2_freq_code(float hz) {
    if (!(hz >= 9.935f)) hz = 9.935f; if (hz > 16034.f) hz = 16034.f;
    int c = (int)(96.f * log2f(hz) - 318.0105285644531f);
    if (c > 0x3FE) return (uint16_t)(c > 0x3FF ? 0x3FF : c);
    if (c < 0) c = 0;
    return (uint16_t)(fabsf(s2_freq_hz((uint16_t)(c + 1)) - hz) < fabsf(s2_freq_hz((uint16_t)c) - hz) ? c + 1 : c);
}
// 0..1 to 0..1023 the same way: truncated, then the nearer of it and the next
static inline uint16_t s2_amp_code(float a) {
    if (!(a > 0.f)) a = 0.f; if (a > 1.f) a = 1.f;
    int c = (int)(a * 1023.f); if (c > 0x3FE) return 0x3FF;
    return (uint16_t)(fabsf((float)(c + 1) / 1023.f - a) < fabsf((float)c / 1023.f - a) ? c + 1 : c);
}
// The console's total-strength limit for one sample: both bands scaled by 0.98, or so that they add up to 0.98 when they add up to more than 1
static inline void s2_rumble_cap(float *low, float *high) { float sum = *low + *high, k = sum > 1.f ? 0.98f / sum : 0.98f; *low *= k; *high *= k; }
// A game's vibration (amplitudes 0..1, frequencies in Hz) as a sample, coded as the console codes it
static inline s2_haptic s2_haptic_from(float amp_low, float freq_low, float amp_high, float freq_high) {
    s2_haptic v = {s2_freq_code(freq_low), s2_amp_code(amp_low), s2_freq_code(freq_high), s2_amp_code(amp_high)};
    return v;
}
static inline int s2_haptic_on(const s2_haptic *v) { return v->lf_amp || v->hf_amp; }
// Three samples per block, each its own (HD rumble: the game's values at 5 ms steps instead of one value repeated); the header says three
static inline size_t s2_rumble_packet3(uint8_t out[33], const s2_haptic first[3], const s2_haptic second[3], uint8_t seq) {
    size_t o = 0; out[o++] = 0x00;
    for (int blk = 0; blk < 2; blk++) { out[o++] = (uint8_t)(0x40 | 3 << 4 | (seq & 0x0F)); for (int i = 0; i < 3; i++) { s2_haptic_pack(blk ? &second[i] : &first[i], out + o); o += 5; } }
    return o;
}

// Rumble timing. A game sets its vibration about every 5 ms and holds each value until the next, so a value set for one step is a 5 ms pulse; a packet's three samples are three
// such 5 ms slots. Each value the game sets plays once, in the first slot that ends after it was set, so a one-step pulse stays one sample long and no value is skipped. Without it
// a pulse lasts until the next packet (one to three samples), which doubles the energy of a run of short pulses. A slot with no new value repeats the one before. Values that pile
// up (a game setting them faster than one per slot) wait their turn, but none waits more than S2_RUMBLE_BACKLOG slots: an older one is passed over for a newer one then.
// The host records the player's values with their times (s2_rumble_log_add); each controller keeps its own place (s2_rumble_cursor) and takes its slots in time order.
#define S2_RUMBLE_SLOT_NS 5000000ull
#define S2_RUMBLE_BACKLOG 5
#define S2_RUMBLE_LOG 64
typedef struct { uint64_t t[S2_RUMBLE_LOG]; s2_haptic m[S2_RUMBLE_LOG][2]; uint64_t n; } s2_rumble_log;   // a player's values (both motors) and when each was set, oldest first
typedef struct { uint64_t next, end; s2_haptic now[2]; } s2_rumble_cursor;   // the first value not yet played, the end of the last slot, what is playing
static inline void s2_rumble_log_add(s2_rumble_log *l, uint64_t t, const s2_haptic m[2]) {
    uint64_t i = l->n % S2_RUMBLE_LOG; l->t[i] = t; l->m[i][0] = m[0]; l->m[i][1] = m[1]; l->n++;
}
static inline int s2_haptic_same(const s2_haptic *a, const s2_haptic *b) { return a->lf_hz == b->lf_hz && a->lf_amp == b->lf_amp && a->hf_hz == b->hf_hz && a->hf_amp == b->hf_amp; }
// Play the oldest changed motor pair in each 5 ms slot, dropping obsolete backlog.
static inline void s2_rumble_slot(const s2_rumble_log *l, s2_rumble_cursor *c) {
    uint64_t end = c->end += S2_RUMBLE_SLOT_NS, late = S2_RUMBLE_BACKLOG * S2_RUMBLE_SLOT_NS;
    if (c->next > l->n) c->next = l->n;
    else if (l->n - c->next > S2_RUMBLE_LOG) c->next = l->n - S2_RUMBLE_LOG;   // overwritten: start at the oldest kept
    for (; c->next < l->n; c->next++) {
        uint64_t i = c->next % S2_RUMBLE_LOG;
        if (l->t[i] >= end) return;   // not set yet at this slot's end
        if (c->next + 1 < l->n && l->t[(c->next + 1) % S2_RUMBLE_LOG] + late < end) continue;   // a newer one is also overdue: pass this one over
        int changes = 0;
        for (int k = 0; k < 2; k++) if (!s2_haptic_same(&l->m[i][k], &c->now[k])) changes = 1;
        if (!changes) continue;
        c->now[0] = l->m[i][0]; c->now[1] = l->m[i][1]; c->next++;
        return;
    }
}
// Where a controller's slots stand at time now (in the log's clock): its slots run on 5 ms at a time, the last one of a packet ending about lag before now, so every value set
// within a slot is known when it is played. A cursor more than a packet behind or ahead of that (the first packet, or a tick that came late or early) starts again there.
static inline void s2_rumble_resync(s2_rumble_cursor *c, uint64_t now, uint64_t lag) {
    uint64_t want = now > lag + 3 * S2_RUMBLE_SLOT_NS ? now - lag - 3 * S2_RUMBLE_SLOT_NS : 0;   // where the first of three slots starts
    if (c->end + 3 * S2_RUMBLE_SLOT_NS < want || c->end > want + 3 * S2_RUMBLE_SLOT_NS) c->end = want;
}

#define S2_ACCEL_G (1.f / 4096.f)
#define S2_GYRO_DPS 0.0607f
#define S2_GYRO_RAD (S2_GYRO_DPS * 3.14159265358979323846f / 180.f)
// Face-up gravity is -1 G on Z. Use the gyro's own right-handed axes.
static const int8_t s2_map_pro[6] = {-1, -2, -3, 4, 5, 6};
// Learn the offset after one second at rest and refine it on subsequent rests.
#define S2_REST_N 33
typedef struct { int n, have, need, want; int32_t sum[3]; int16_t gmin[3], gmax[3], amin[3], amax[3]; float bias[3]; } s2_rest;
static inline void s2_rest_update(s2_rest *r, const int16_t raw[6]) {
    if (!r->n) { r->want = r->need > 0 ? r->need : S2_REST_N; for (int i = 0; i < 3; i++) { r->sum[i] = 0; r->gmin[i] = r->gmax[i] = raw[3 + i]; r->amin[i] = r->amax[i] = raw[i]; } }
    for (int i = 0; i < 3; i++) {
        r->sum[i] += raw[3 + i];
        if (raw[3 + i] < r->gmin[i]) r->gmin[i] = raw[3 + i]; if (raw[3 + i] > r->gmax[i]) r->gmax[i] = raw[3 + i];
        if (raw[i] < r->amin[i]) r->amin[i] = raw[i]; if (raw[i] > r->amax[i]) r->amax[i] = raw[i];
        if (r->gmax[i] - r->gmin[i] > 100 || r->amax[i] - r->amin[i] > 300) { r->n = 0; return; }   // moving: start the second again
    }
    if (++r->n < r->want) return;
    r->n = 0;
    float m[3]; for (int i = 0; i < 3; i++) { m[i] = (float)r->sum[i] / r->want; if (fabsf(m[i]) > 60.f) return; }
    for (int i = 0; i < 3; i++) r->bias[i] = r->have ? 0.5f * r->bias[i] + 0.5f * m[i] : m[i];
    r->have = 1;
}
// Reports may arrive in bursts. Unwrap the device clock and anchor it to
// host time, bounding lag and correcting for drift. The lower quartile of
// recent device deltas estimates the link interval without treating a
// dropped report as a slower connection. Use 30 ms until the first step.
#define S2_CLOCK_LAG_NS 60000000ull
#define S2_CLOCK_REPORT_MS 30u
#define S2_CLOCK_MIN_MS 5u
#define S2_CLOCK_WINDOW 16u
#define S2_CLOCK_DECAY 0.001   // the anchor rises 1 ms a second: clocks up to 1000 ppm apart
#define S2_CLOCK_LOW_RUN 2
// dev: the controller's time unwrapped (ns since the first report); anchor: arrival - dev; low: the run's latest offset; iv: the report interval in milliseconds, 0 until the first step
typedef struct {
    int have; uint32_t ms; uint64_t ns, dev; int64_t anchor, low; unsigned low_n;
    uint32_t iv, win[S2_CLOCK_WINDOW]; unsigned win_n, win_i;
} s2_clock;
static inline uint32_t s2_clock_interval(const s2_clock *c) { return c->iv ? c->iv : S2_CLOCK_REPORT_MS; }
static inline void s2_clock_learn(s2_clock *c, uint32_t step) {
    if (step < S2_CLOCK_MIN_MS) return;
    c->win[c->win_i] = step; c->win_i = (c->win_i + 1) % S2_CLOCK_WINDOW;
    if (c->win_n < S2_CLOCK_WINDOW) c->win_n++;
    uint32_t s[S2_CLOCK_WINDOW];
    for (unsigned i = 0; i < c->win_n; i++) {
        uint32_t v = c->win[i]; unsigned j = i;
        while (j > 0 && s[j - 1] > v) { s[j] = s[j - 1]; j--; }
        s[j] = v;
    }
    c->iv = s[c->win_n / 4];
}
static inline uint64_t s2_clock_sample(s2_clock *c, uint32_t ms, uint64_t arrival, unsigned *lost) {
    uint32_t step = ms - c->ms; uint64_t t;
    if (lost) *lost = 0;
    if (!c->have || step > 1000u) { c->dev = 0; c->anchor = (int64_t)arrival; c->low_n = 0; t = arrival; }   // the first report, a second or more of silence, or the clock went back (a huge unsigned step)
    else {
        uint64_t step_ns = (uint64_t)step * 1000000ull; c->dev += step_ns;
        int64_t off = (int64_t)(arrival - c->dev), rise = c->anchor + (int64_t)((double)step_ns * S2_CLOCK_DECAY);
        if (off < c->anchor) {   // earlier than the anchor predicts
            int64_t later = c->low_n && c->low > off ? c->low : off;
            c->low = off;
            if (++c->low_n >= S2_CLOCK_LOW_RUN) { c->anchor = later; c->low_n = 0; }
        } else { c->low_n = 0; c->anchor = off < rise ? off : rise; }
        if ((int64_t)arrival - (c->anchor + (int64_t)c->dev) > (int64_t)S2_CLOCK_LAG_NS) c->anchor = off - (int64_t)S2_CLOCK_LAG_NS;
        t = (uint64_t)(c->anchor + (int64_t)c->dev);
        if (t > arrival) t = arrival;
        uint64_t floor = c->ns + step_ns / 2;   // half a step after the last, where the arrival allows
        if (t < floor) t = floor < arrival ? floor : arrival;
        if (t <= c->ns) t = c->ns + 1000;   // the same millisecond as the last, or a burst: still after it
        s2_clock_learn(c, step);
        uint32_t iv = s2_clock_interval(c);
        if (lost && step > iv + iv / 2) *lost = (step + iv / 2) / iv - 1;
    }
    c->have = 1; c->ms = ms; c->ns = t;
    return t;
}
// The number of reports in a span of ms milliseconds at the link's interval, at least 1
static inline unsigned s2_clock_reports(const s2_clock *c, uint32_t ms) { uint32_t iv = s2_clock_interval(c); return ms / iv ? ms / iv : 1; }
// bias: the gyro offset in counts (s2_rest.bias), NULL for none
static inline void s2_motion(const int16_t raw[6], const int8_t map[6], const float *bias, float gyro_scale, float acc[3], float rot[3]) {
    for (int i = 0; i < 6; i++) {
        int c = map[i] < 0 ? -map[i] : map[i]; float s = map[i] < 0 ? -1.f : 1.f; if (c < 1 || c > 6) { c = 1; s = 0; }
        float v = s * ((float)raw[c - 1] - (c > 3 && bias ? bias[c - 4] : 0.f));
        if (i < 3) acc[i] = v * S2_ACCEL_G; else rot[i - 3] = v * gyro_scale;
    }
}
// "2,-1,-3,-5,4,6" -> map; returns 0 and leaves map alone when the string is not six numbers of 1..6 with signs
static inline int s2_map_parse(const char *s, int8_t map[6]) {
    int8_t m[6]; if (!s) return 0;
    for (int i = 0; i < 6; i++) {
        char *e; long v = strtol(s, &e, 10); if (e == s || v == 0 || v < -6 || v > 6) return 0;
        m[i] = (int8_t)v; s = e; if (i < 5) { if (*s != ',') return 0; s++; }
    }
    if (*s) return 0;
    memcpy(map, m, 6);
    return 1;
}
