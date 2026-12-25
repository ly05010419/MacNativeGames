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
// One Switch 2 Pro Controller over BLE. Only the Pro PID is admitted,
// before connecting or bonding. All CoreBluetooth operations run on the main queue.
#import <Foundation/Foundation.h>
#include "runtime.h"
#include "switch2_pro.h"
#include "switch2_proto.h"
#import <CoreBluetooth/CoreBluetooth.h>
#import <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOBluetooth/IOBluetooth.h>   // IOBluetoothHostController: this Mac's own Bluetooth address, which a bonded controller wakes toward
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <os/lock.h>

#define LOG(fmt, ...) fprintf(stderr, fmt "\n", ##__VA_ARGS__)
static void (*refresh_input)(void);
static int (*accept_input)(void);
static int g_verbose, g_motion = 1;
static Switch2ProInput current;
static _Atomic int connected;
static _Atomic unsigned interval_ms;
unsigned switch2_pro_interval_ms(void) { return atomic_load(&interval_ms); }
int switch2_pro_connected(void) { return atomic_load(&connected); }
int switch2_pro_read(Switch2ProInput *out) {
    if (!switch2_pro_connected() || !accept_input()) return 0;
    *out = current;
    return 1;
}
static float g_gyro = S2_GYRO_RAD;
static int8_t g_map[6];
static int g_map_set;
static uint8_t g_host[6];           // this host's Bluetooth address, little endian, as a bonded controller's wake advertisement carries it
static int g_host_known;

// The game's left and right motor calls arrive separately. Each log entry
// holds the latest values of both, in the same time domain as rumbleTick.
static s2_rumble_log g_rlog;
static s2_haptic motors_now[2];
static os_unfair_lock g_rlog_lock = OS_UNFAIR_LOCK_INIT;
#define S2_RUMBLE_TICK_S 0.015
#define S2_RUMBLE_LAG_NS 5000000ull   // so a late tick (the timer's own jitter) still finds every value of its slots

void switch2_pro_rumble(unsigned side, float al, float fl, float ah, float fh) {
    if (side > 1 || !switch2_pro_connected()) return;
    float gain = runtime_rumble_gain();
    os_unfair_lock_lock(&g_rlog_lock);
    if (switch2_pro_connected()) {
        motors_now[side] = s2_haptic_from(al * gain, fl, ah * gain, fh);
        s2_rumble_log_add(&g_rlog, runtime_now_ns(), motors_now);
    }
    os_unfair_lock_unlock(&g_rlog_lock);
}
static void set_connected(int on) {
    memset(&current, 0, sizeof current);
    os_unfair_lock_lock(&g_rlog_lock);
    memset(&g_rlog, 0, sizeof g_rlog);
    memset(motors_now, 0, sizeof motors_now);
    atomic_store(&interval_ms, 0);
    atomic_store(&connected, on);
    os_unfair_lock_unlock(&g_rlog_lock);
    runtime_feedback_motion_source_changed();
    refresh_input();
}
static dispatch_source_t g_rumble_timer;
static struct { uint64_t last, maxgap, ticks, sent, busy, t0; } g_rstat;   // DM_SW2_VERBOSE: the rumble tick's spacing and the packets sent, each second
static dispatch_source_t s2_every(double s, double leeway, dispatch_block_t b) {
    dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(s * NSEC_PER_SEC)), (uint64_t)(s * NSEC_PER_SEC), (uint64_t)(leeway * NSEC_PER_SEC));
    dispatch_source_set_event_handler(t, b); dispatch_resume(t);
    return t;
}
// One sample as the console treats it before coding: both bands scaled so that they add up to at most 0.98 (switch2_proto.h s2_rumble_cap)
static void s2_rumble_limit(s2_haptic *v) { float lo = v->lf_amp / 1023.f, hi = v->hf_amp / 1023.f; s2_rumble_cap(&lo, &hi); v->lf_amp = s2_amp_code(lo); v->hf_amp = s2_amp_code(hi); }

@interface S2Command : NSObject
@property (nonatomic) uint8_t cmd, sub; @property (nonatomic, copy) NSData *payload; @property (nonatomic, copy) void (^done)(NSData *);
@end
@implementation S2Command
@end

@interface S2Session : NSObject <CBPeripheralDelegate>
@property (nonatomic, strong) CBPeripheral *peripheral;
@property (nonatomic) int use;      // S2_ADV_PAIR, S2_ADV_TAKE or S2_ADV_WAKE: why it was connected
@property (nonatomic) BOOL live;
@end

static NSMutableDictionary<NSUUID *, S2Session *> *g_sessions;
static CBCentralManager *g_central;
static void s2_session_closed(S2Session *s);
static void s2_rumble_timer(void);

@implementation S2Session {
    CBCharacteristic *_wr, *_rsp, *_inp;
    NSMutableArray<S2Command *> *_queue;
    BOOL _pending; uint8_t _pendingCmd; NSUInteger _seq; void (^_cb)(NSData *);
    s2_cal _cal[2];
    dispatch_source_t _tick; uint64_t _reports; BOOL _handshaken, _handshakeStarted; s2_rest _rest;
    s2_clock _clk; uint64_t _lost; char _serial[15]; uint64_t _restSaved;   // sample times from the controller's clock; the serial its learned gyro offset is kept under
    CBCharacteristic *_vib; uint8_t _vseq; int _offLeft; s2_rumble_cursor _rcur;   // _rcur: where this controller is in its player's rumble log
    uint32_t _ivLogged;   // the report interval last logged
}
- (void)dealloc { if (_tick) dispatch_source_cancel(_tick); [self saveRest]; }
- (instancetype)initWith:(CBPeripheral *)p use:(int)use {
    if ((self = [super init])) { _peripheral = p; _use = use; p.delegate = self; _queue = [NSMutableArray new]; s2_cal_default(&_cal[0]); s2_cal_default(&_cal[1]); }
    return self;
}
- (void)begin {
    [_peripheral discoverServices:nil];
    __weak S2Session *w = self;   // a controller that connects but never finishes the handshake is dropped
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ S2Session *s = w; if (s && !s->_handshaken) [s fail:@"handshake timed out"]; });
}
- (void)fail:(NSString *)why {
    LOG("[sw2] Pro Controller 2: %s", why.UTF8String);
    [g_central cancelPeripheralConnection:_peripheral];   // didDisconnect cleans up; a session that never connected is dropped there too
    if (!_live) s2_session_closed(self);
}
- (void)teardown {
    BOOL wasLive = _live;
    _live = NO; _pending = NO; _cb = nil; _peripheral.delegate = nil;
    if (_tick) { dispatch_source_cancel(_tick); _tick = nil; }
    if (wasLive) set_connected(0);
}
// ---- commands: one in flight (the controller has one reply channel) ----
- (void)send:(uint8_t)cmd sub:(uint8_t)sub payload:(const uint8_t *)pl len:(size_t)n done:(void (^)(NSData *))done {
    S2Command *c = [S2Command new]; c.cmd = cmd; c.sub = sub; c.payload = [NSData dataWithBytes:pl length:n]; c.done = done;
    [_queue addObject:c]; [self pump];
}
- (size_t)frameCmd:(uint8_t *)out cap:(size_t)cap cmd:(uint8_t)cmd sub:(uint8_t)sub payload:(const uint8_t *)pl len:(size_t)n {
    return s2_command(out, cap, cmd, sub, pl, n);
}
- (void)pump {
    CBCharacteristic *ch = _wr;
    if (_pending || !_queue.count || !ch) return;
    S2Command *c = _queue.firstObject; [_queue removeObjectAtIndex:0];
    uint8_t f[8 + 255]; size_t n = [self frameCmd:f cap:sizeof f cmd:c.cmd sub:c.sub payload:c.payload.bytes len:c.payload.length];
    if (!n) { if (c.done) c.done(nil); [self pump]; return; }
    _pending = YES; _pendingCmd = c.cmd; _cb = c.done; NSUInteger mine = ++_seq; uint8_t id = c.cmd;
    __weak S2Session *w = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        S2Session *s = w; if (!s || !s->_pending || s->_seq != mine) return;
        s->_pending = NO; void (^d)(NSData *) = s->_cb; s->_cb = nil;
        LOG("[sw2] Pro Controller 2: command 0x%02x timed out", id);
        if (d) d(nil);
        [s pump];
    });
    [_peripheral writeValue:[NSData dataWithBytes:f length:n] forCharacteristic:ch type:CBCharacteristicWriteWithoutResponse];
}
- (void)readMemory:(uint8_t)len at:(uint32_t)addr done:(void (^)(NSData *))done {
    uint8_t p[8]; s2_memory_payload(p, len, addr);
    [self send:S2_CMD_MEMORY sub:S2_SUB_MEMORY_READ payload:p len:8 done:^(NSData *r) {
        done(r.length >= S2_REPLY_DATA + len && ((const uint8_t *)r.bytes)[8] == len ? [r subdataWithRange:NSMakeRange(S2_REPLY_DATA, len)] : nil);
    }];
}
- (void)readCal:(int)slot done:(void (^)(void))done {   // the stick's factory block (its parameters and calibration), then the user's calibration (s2_cal_from_flash)
    __weak S2Session *w = self;
    uint32_t user = slot ? S2_ADDR_USER_STICK2 : S2_ADDR_USER_STICK1, factory = slot ? S2_ADDR_STICK2 : S2_ADDR_STICK1;
    [self readMemory:S2_STICK_BLOCK at:factory done:^(NSData *f) {
        S2Session *s = w; if (!s) return;
        [s readMemory:0x0B at:user done:^(NSData *u) {
            S2Session *s2 = w; if (!s2) return;
            s2_cal *c = &s2->_cal[slot];
            int from = s2_cal_from_flash(f.bytes, f.length, u.bytes, u.length, c);
            LOG("[sw2] Pro Controller 2: stick %d calibration from the %s, dead zone %.1f %% of its travel (%s)", slot, from == 2 ? "user's" : from ? "factory's" : "typical values",
                s2_cal_dead_share(c) * 100, s2_cal_dead_own(c) > 0 ? "its own" : "the default");
            done();
        }];
    }];
}
- (void)setLEDs:(void (^)(void))done {

    uint8_t pl[4] = {1, 0, 0, 0};
    [self send:S2_CMD_LEDS sub:S2_SUB_LEDS_SET payload:pl len:4 done:^(NSData *r) { (void)r; if (done) done(); }];
}
- (void)handshake {
    __weak S2Session *w = self;
    [self readMemory:0x40 at:S2_ADDR_INFO done:^(NSData *info) {
        S2Session *s = w; if (!s) return;
        uint16_t vid, pid; char serial[15];
        if (!info || !s2_info_parse(info.bytes, info.length, &vid, &pid, serial) || vid != S2_VENDOR_ID) { [s fail:@"the controller did not answer the identity read"]; return; }
        if (pid != S2_PID_PRO) { [s fail:@"unexpected controller type"]; return; }
        memcpy(s->_serial, serial, sizeof s->_serial);
        void (^calibrate0)(void) = ^{ S2Session *a = w; if (!a) return;
            [a readCal:0 done:^{ S2Session *b = w; if (!b) return;
                void (^next)(void) = ^{ S2Session *c = w; if (!c) return; [c finish]; };
                [b readCal:1 done:next];
            }];
        };
        void (^calibrate)(void) = ^{ S2Session *a = w; if (!a) return; [a seedRest:calibrate0]; };
        void (^afterBond)(void) = ^{ S2Session *a = w; if (!a) return; [a clearShipment:calibrate]; };
        if (s->_use == S2_ADV_PAIR) [s bond:afterBond]; else afterBond();
    }];
}
// Start with a measured rest offset if available. The Pro's factory offset
// does not reliably match a stationary sample, so learn it from reports.
- (void)seedRest:(void (^)(void))done {
    NSString *key = [NSString stringWithFormat:@"sw2.gyroOffset.%s", _serial];
    NSArray *kept = _serial[0] ? [NSUserDefaults.standardUserDefaults arrayForKey:key] : nil;
    if (kept.count == 3 && [kept[0] isKindOfClass:NSNumber.class] && [kept[1] isKindOfClass:NSNumber.class] && [kept[2] isKindOfClass:NSNumber.class]) {
        for (int i = 0; i < 3; i++) _rest.bias[i] = [kept[i] floatValue];
        _rest.have = 1;
        LOG("[sw2] Pro Controller 2: gyro offset %.1f, %.1f, %.1f counts, as learned in an earlier session", _rest.bias[0], _rest.bias[1], _rest.bias[2]);
        done(); return;
    }
    done();
}
- (void)saveRest {
    if (!_serial[0] || !_rest.have) return;
    [NSUserDefaults.standardUserDefaults setObject:@[@(_rest.bias[0]), @(_rest.bias[1]), @(_rest.bias[2])] forKey:[NSString stringWithFormat:@"sw2.gyroOffset.%s", _serial]];
}
// Sync is held on this controller (its advertisement named no host): give it this host's address and fresh keys, as the console does (switch2_proto.h, Bonding)
- (void)bond:(void (^)(void))done {
    __weak S2Session *w = self;
    uint8_t host[S2_PAIR_HOST_LEN], k1[16], k2[16], key1[S2_PAIR_KEY_LEN], key2[S2_PAIR_KEY_LEN], last = 0;
    arc4random_buf(k1, sizeof k1); arc4random_buf(k2, sizeof k2);
    s2_pair_host_payload(host, g_host); s2_pair_key_payload(key1, k1); s2_pair_key_payload(key2, k2);
    NSData *z = [NSData dataWithBytes:&last length:1], *h = [NSData dataWithBytes:host length:sizeof host], *a = [NSData dataWithBytes:key1 length:sizeof key1], *b = [NSData dataWithBytes:key2 length:sizeof key2];
    void (^step)(NSData *, const char *, void (^)(void)) = ^(NSData *r, const char *what, void (^next)(void)) {
        S2Session *s = w; if (!s) return;
        if (!r) { LOG("[sw2] Pro Controller 2: pairing stopped at %s (no answer): it plays now, but needs Sync again next time", what); done(); return; }
        next();
    };
    [self send:S2_CMD_PAIR sub:S2_SUB_PAIR_HOST payload:h.bytes len:h.length done:^(NSData *r1) { step(r1, "the host address", ^{
        S2Session *s = w; if (!s) return;
        [s send:S2_CMD_PAIR sub:S2_SUB_PAIR_KEY1 payload:a.bytes len:a.length done:^(NSData *r2) { step(r2, "the first key", ^{
            S2Session *t = w; if (!t) return;
            [t send:S2_CMD_PAIR sub:S2_SUB_PAIR_KEY2 payload:b.bytes len:b.length done:^(NSData *r3) { step(r3, "the second key", ^{
                S2Session *u = w; if (!u) return;
                [u send:S2_CMD_PAIR sub:S2_SUB_PAIR_DONE payload:z.bytes len:z.length done:^(NSData *r4) { step(r4, "the last step", ^{
                    S2Session *v = w; if (!v) return;
                    LOG("[sw2] %s paired with this Mac: from now on a press of any of its buttons connects it, no Sync needed", "Pro Controller 2");
                    done();
                }); }];
            }); }];
        }); }];
    }); }];
}
// A factory-new controller that has never paired with a Switch 2 console ships with 00 00 00 00 at S2_ADDR_SHIPMENT and ignores button presses while asleep, even after
// bonding (switch2_proto.h, s2_shipment_active). Send the console's BLE init commands (0x07/0x01, then 0x16/0x01 if still set) and re-read 0x1FD000 after each, never
// issuing a raw flash erase. Skip this for an unbonded connection.
- (void)clearShipment:(void (^)(void))done {
    if (_use != S2_ADV_PAIR && _use != S2_ADV_WAKE) { done(); return; }
    __weak S2Session *w = self;
    [self readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *d) {
        S2Session *s = w; if (!s) return;
        if (!d || !s2_shipment_active(d.bytes, d.length)) { done(); return; }
        LOG("[sw2] Pro Controller 2: factory shipping mode is set at 0x%06x: sending console BLE init", S2_ADDR_SHIPMENT);
        [s send:S2_CMD_INIT_07 sub:S2_SUB_INIT payload:NULL len:0 done:^(NSData *r1) {
            (void)r1; S2Session *t = w; if (!t) return;
            [t readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *v1) {
                S2Session *u = w; if (!u) return;
                if (v1 && s2_shipment_cleared(v1.bytes, v1.length)) {
                    LOG("[sw2] Pro Controller 2: cleared factory shipping mode (0x%06x via 0x07/0x01): button presses now wake it", S2_ADDR_SHIPMENT);
                    done(); return;
                }
                [u send:S2_CMD_INIT_16 sub:S2_SUB_INIT payload:NULL len:0 done:^(NSData *r2) {
                    (void)r2; S2Session *v = w; if (!v) return;
                    [v readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *v2) {
                        S2Session *z = w; if (!z) return;
                        if (v2 && s2_shipment_cleared(v2.bytes, v2.length))
                            LOG("[sw2] Pro Controller 2: cleared factory shipping mode (0x%06x via 0x16/0x01): button presses now wake it", S2_ADDR_SHIPMENT);
                        else if (v2 && v2.length >= 4) {
                            const uint8_t *b = v2.bytes;
                            LOG("[sw2] Pro Controller 2: factory shipping mode at 0x%06x did not clear (%02x %02x %02x %02x): button presses may not wake it until paired with a Switch 2 console",
                                S2_ADDR_SHIPMENT, b[0], b[1], b[2], b[3]);
                        } else
                            LOG("[sw2] Pro Controller 2: factory shipping mode at 0x%06x could not be re-read: button presses may not wake it until paired with a Switch 2 console",
                                S2_ADDR_SHIPMENT);
                        done();
                    }];
                }];
            }];
        }];
    }];
}
- (void)finish {
    __weak S2Session *w = self;

    uint8_t feat = S2_FEATURES;
    uint8_t pl[4] = {feat, 0, 0, 0};
    [self send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_SET payload:pl len:4 done:^(NSData *r1) {
        S2Session *s = w; if (!s) return; (void)r1;
        uint8_t on[4] = {feat, 0, 0, 0};
        [s send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_ENABLE payload:on len:4 done:^(NSData *r2) {
            S2Session *t = w; if (!t) return;
            if (!r2) { [t fail:@"enabling the features was refused"]; return; }
            [t attachPad];
        }];
    }];
}
- (void)attachPad {
    _live = YES;
    _handshaken = YES;
    s2_rumble_timer();

    set_connected(1);
    LOG("[sw2] Pro Controller 2 connected: player 1");
    [self setLEDs:nil];
    [_peripheral setNotifyValue:YES forCharacteristic:_inp];
    __weak S2Session *w = self;   // the link drops after about ten seconds without a write from the host, so the LEDs are written once a second
    if (_tick) dispatch_source_cancel(_tick);
    _tick = s2_every(1.0, 0.1, ^{
        S2Session *s = w; if (!s || !s.live) return;
        uint8_t l[4] = {1, 0, 0, 0}; uint8_t f[12];
        CBCharacteristic *ch = s->_wr;
        size_t n = [s frameCmd:f cap:sizeof f cmd:S2_CMD_LEDS sub:S2_SUB_LEDS_SET payload:l len:4];
        if (ch && n) [s->_peripheral writeValue:[NSData dataWithBytes:f length:n] forCharacteristic:ch type:CBCharacteristicWriteWithoutResponse];
    });
}
// Send three independent 5 ms slots per motor every 15 ms.
// A buzz ends with three packets of silence, since one write without response can be lost
- (void)rumbleTick {
    if (!_live || !_vib) return;
    s2_haptic a[3], b[3]; int on = 0;

    if (accept_input()) {
        s2_rumble_resync(&_rcur, runtime_now_ns(), S2_RUMBLE_LAG_NS);
        for (int k = 0; k < 3; k++) {
            os_unfair_lock_lock(&g_rlog_lock); s2_rumble_slot(&g_rlog, &_rcur); os_unfair_lock_unlock(&g_rlog_lock);
            a[k] = _rcur.now[0];
            b[k] = _rcur.now[1];
            s2_rumble_limit(&a[k]); s2_rumble_limit(&b[k]);
            on |= s2_haptic_on(&a[k]) || s2_haptic_on(&b[k]);
        }
    } else {
        // Ignore motor edges sent while background input is blocked.
        os_unfair_lock_lock(&g_rlog_lock);
        _rcur = (s2_rumble_cursor){.next = g_rlog.n};
        memset(motors_now, 0, sizeof motors_now);
        os_unfair_lock_unlock(&g_rlog_lock);
        memset(a, 0, sizeof a); memset(b, 0, sizeof b);
    }
    if (on) _offLeft = 3;
    else if (_offLeft > 0) _offLeft--;
    else return;
    uint8_t pk[33]; size_t n = s2_rumble_packet3(pk, a, b, _vseq++);
    if (!_peripheral.canSendWriteWithoutResponse) g_rstat.busy++;
    g_rstat.sent++;
    [_peripheral writeValue:[NSData dataWithBytes:pk length:n] forCharacteristic:_vib type:CBCharacteristicWriteWithoutResponse];
}
- (void)report:(NSData *)d {
    s2_report r; if (!_live || !s2_report_parse(d.bytes, d.length, &r)) return;

    _reports++;
    unsigned lost; uint64_t ts = s2_clock_sample(&_clk, r.clock_ms, runtime_now_ns(), &lost); _lost += lost;
    uint32_t iv = s2_clock_interval(&_clk);
    if (_clk.iv) atomic_store(&interval_ms, iv);
    if (_clk.iv && (iv + 2 < _ivLogged || iv > _ivLogged + 2)) { _ivLogged = iv; LOG("[sw2] Pro Controller 2: a report every %u ms (%u a second)", iv, 1000 / iv); }
    int had = _rest.have; float was[3] = {_rest.bias[0], _rest.bias[1], _rest.bias[2]};
    if (_clk.iv) { _rest.need = (int)s2_clock_reports(&_clk, 1000); s2_rest_update(&_rest, r.raw); }   // from the second report: a second of rest is counted at the link's rate
    if (_rest.have && (!had || was[0] != _rest.bias[0] || was[1] != _rest.bias[1] || was[2] != _rest.bias[2]) && ts - _restSaved > 30000000000ull) { [self saveRest]; _restSaved = ts; }
    if (g_verbose && (_reports - 1) % s2_clock_reports(&_clk, 1000) == 0) {   // the first report of each second
        LOG("[sw2] Pro Controller 2: %llu reports, clock %u ms, %llu estimated missing, battery %u mV",
            (unsigned long long)_reports, r.clock_ms, (unsigned long long)_lost, r.battery_mv);
    }
    if (!accept_input()) {
        current = (Switch2ProInput){0};
        return;
    }
    current.buttons = s2_physical(r.buttons);
    s2_stick(&_cal[0], r.lx, r.ly, current.axes);
    s2_stick(&_cal[1], r.rx, r.ry, current.axes + 2);
    current.capture = !!(r.buttons & S2_CAPTURE);
    current.home = !!(r.buttons & S2_HOME);
    current.gl = !!(r.buttons & S2_GL);
    current.gr = !!(r.buttons & S2_GR);
    refresh_input();
    if (g_motion) {
        float acc[3], rot[3];
        s2_motion(r.raw, g_map_set ? g_map : s2_map_pro, _rest.have ? _rest.bias : NULL, g_gyro, acc, rot);
        switch2_pro_motion(acc, rot, ts);
    }
}
// ---- CBPeripheralDelegate ----
- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"service discovery: %@", e.localizedDescription]]; return; }
    for (CBService *s in p.services) [p discoverCharacteristics:nil forService:s];
}
- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)s error:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"characteristic discovery: %@", e.localizedDescription]]; return; }
    CBUUID *wr = [CBUUID UUIDWithString:@S2_UUID_CMD_WR], *rs = [CBUUID UUIDWithString:@S2_UUID_CMD_RSP], *in = [CBUUID UUIDWithString:@S2_UUID_INPUT];
    CBUUID *vp = [CBUUID UUIDWithString:@S2_UUID_VIB_PRO];
    for (CBCharacteristic *c in s.characteristics) {
        if ([c.UUID isEqual:wr]) _wr = c; else if ([c.UUID isEqual:rs]) _rsp = c; else if ([c.UUID isEqual:in]) _inp = c;
        else if ([c.UUID isEqual:vp]) _vib = c;
    }
    if (_wr && _rsp && _inp && !_handshaken && !_live) [p setNotifyValue:YES forCharacteristic:_rsp];
}
- (void)peripheral:(CBPeripheral *)p didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)c error:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"notifications: %@", e.localizedDescription]]; return; }
    if (c == _rsp && !_live && !_handshakeStarted) { _handshakeStarted = YES; [self handshake]; }
}
- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)c error:(NSError *)e {
    if (e || !c.value.length) return;
    if (c == _inp) { [self report:c.value]; return; }
    if (c == _rsp && _pending && s2_reply_is(c.value.bytes, c.value.length, _pendingCmd)) {
        _pending = NO; void (^d)(NSData *) = _cb; _cb = nil;
        if (d) d(c.value);
        [self pump];
    }
}
- (void)peripheral:(CBPeripheral *)p didModifyServices:(NSArray<CBService *> *)invalidated { (void)invalidated; [self fail:@"the controller reset the link"]; }
@end

static void s2_session_closed(S2Session *s) {
    if (g_sessions[s.peripheral.identifier] != s) return;
    [s teardown];
    [g_sessions removeObjectForKey:s.peripheral.identifier];
    s2_rumble_timer();
}

@interface S2Central : NSObject <CBCentralManagerDelegate>
@end
@implementation S2Central {
    NSMutableDictionary<NSUUID *, NSDate *> *_tried;   // a controller whose connection failed is not tried again at every advertisement
    NSMutableSet<NSUUID *> *_told;                       // a controller in pairing mode that cannot be paired is logged once
}
- (void)scan:(CBCentralManager *)c {
    [c scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey: @YES}];   // a controller's wake is advertised for a short while: every advertisement counts
    LOG("[sw2] Switch 2 Pro Controller: press a button on a paired one; to pair one, hold its Sync button until the player lights sweep");
}
- (void)centralManagerDidUpdateState:(CBCentralManager *)c {
    if (c.state != CBManagerStatePoweredOn) {
        // A Bluetooth reset need not deliver individual disconnection events.
        for (S2Session *session in g_sessions.allValues) s2_session_closed(session);
    }
    if (c.state == CBManagerStatePoweredOn) {
#if TARGET_OS_OSX
        static BOOL asked;
        if (!g_host_known && !asked) {   // this Mac's address, from the Bluetooth host controller once the app may use Bluetooth (off the main queue: the first call can take seconds); the scan starts after it
            asked = YES; __weak CBCentralManager *wc = c;
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                const char *addr = IOBluetoothHostController.defaultController.addressAsString.UTF8String;   // "aa-bb-cc-dd-ee-ff"
                unsigned a[6]; BOOL ok = addr && sscanf(addr, "%x%*c%x%*c%x%*c%x%*c%x%*c%x", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) == 6 && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]);
                uint8_t le[6]; for (int i = 0; i < 6; i++) le[i] = ok ? (uint8_t)a[5 - i] : 0;
                NSData *leData = [NSData dataWithBytes:le length:6];
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (ok) { memcpy(g_host, leData.bytes, 6); g_host_known = 1; }
                    else LOG("[sw2] this Mac's Bluetooth address could not be read: controllers are used without pairing (DM_SW2_HOST=aa:bb:cc:dd:ee:ff names it)");
                    CBCentralManager *cm = wc; if (cm && cm.state == CBManagerStatePoweredOn) [self scan:cm];
                });
            });
            return;
        }
#endif
        [self scan:c];
    } else if (c.state == CBManagerStateUnauthorized) LOG("[sw2] Bluetooth is not allowed for this app (System Settings > Privacy & Security > Bluetooth)");
    else if (c.state == CBManagerStatePoweredOff) LOG("[sw2] Bluetooth is off");
}
- (void)centralManager:(CBCentralManager *)c didDiscoverPeripheral:(CBPeripheral *)p advertisementData:(NSDictionary<NSString *, id> *)ad RSSI:(NSNumber *)rssi {
    NSData *d = ad[CBAdvertisementDataManufacturerDataKey];
    if (g_sessions.count || d.length < 18 || s2_u16(d.bytes) != S2_COMPANY_ID) return;
    s2_advert a; if (!s2_advert_parse((const uint8_t *)d.bytes + 2, d.length - 2, &a)) return;

    int use = s2_advert_use(&a, g_host_known ? g_host : NULL);
    if (!_tried) { _tried = [NSMutableDictionary new]; _told = [NSMutableSet new]; }
    if (use == S2_ADV_IGNORE) {   // waking toward another host (a Switch 2 nearby): not touched, logged once
        if (![_told containsObject:p.identifier]) { [_told addObject:p.identifier]; LOG("[sw2] a %s woke for another host: left alone (hold its Sync button to pair it with this Mac)", "Pro Controller 2"); }
        return;
    }
    if (_tried[p.identifier] && -[_tried[p.identifier] timeIntervalSinceNow] < 3) return;
    _tried[p.identifier] = [NSDate date];
    if (use == S2_ADV_TAKE && ![_told containsObject:p.identifier]) {
        [_told addObject:p.identifier];
        LOG("[sw2] this host's Bluetooth address is not known: the %s is used without pairing, and needs Sync again next time", "Pro Controller 2");
    }
    S2Session *s = [[S2Session alloc] initWith:p use:use];
    g_sessions[p.identifier] = s;
    LOG("[sw2] %s Pro Controller 2 (rssi %d), connecting", use == S2_ADV_WAKE ? "woke:" : "pairing:", rssi.intValue);
    NSDictionary *opts = @{@"kCBConnectOptionRequiresLowLatency": @YES};   // the 15 ms connection interval (switch2_proto.h, sample times), not macOS's default 30 ms
    [c connectPeripheral:p options:opts];
    NSUUID *id = p.identifier; __weak CBCentralManager *wc = c; __weak S2Session *weakSession = s;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        S2Session *t = g_sessions[id];
        if (t && t == weakSession && t.peripheral.state != CBPeripheralStateConnected) { LOG("[sw2] connecting timed out"); [wc cancelPeripheralConnection:t.peripheral]; s2_session_closed(t); }
    });
}
- (void)centralManager:(CBCentralManager *)c didConnectPeripheral:(CBPeripheral *)p { [g_sessions[p.identifier] begin]; }
- (void)centralManager:(CBCentralManager *)c didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)e {
    LOG("[sw2] connect failed: %s", e.localizedDescription.UTF8String ?: "unknown");
    S2Session *s = g_sessions[p.identifier]; if (s) s2_session_closed(s);
}
- (void)centralManager:(CBCentralManager *)c didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)e {
    S2Session *s = g_sessions[p.identifier]; if (!s) return;
    LOG("[sw2] Pro Controller 2 disconnected%s%s", e ? ": " : "", e ? e.localizedDescription.UTF8String : "");
    s2_session_closed(s);
}
@end

static S2Central *g_delegate;
static void s2_central_start(void) { g_central = [[CBCentralManager alloc] initWithDelegate:g_delegate queue:nil options:nil]; }
// The rumble tick runs while a controller is connected (attachPad starts it, s2_session_closed stops it with the last one), not for the whole game
static void s2_rumble_timer(void) {
    BOOL any = NO; for (S2Session *s in g_sessions.allValues) if (s.live) { any = YES; break; }
    if (!any) { if (g_rumble_timer) dispatch_source_cancel(g_rumble_timer); g_rumble_timer = nil; return; }
    if (g_rumble_timer) return;
    memset(&g_rstat, 0, sizeof g_rstat);
    g_rumble_timer = s2_every(S2_RUMBLE_TICK_S, 0.001, ^{
        uint64_t now = runtime_now_ns();
        if (g_rstat.last && now - g_rstat.last > g_rstat.maxgap) g_rstat.maxgap = now - g_rstat.last;
        g_rstat.last = now; g_rstat.ticks++;
        for (S2Session *s in g_sessions.allValues) [s rumbleTick];
        if (!g_rstat.t0) g_rstat.t0 = now;
        if (now - g_rstat.t0 >= 1000000000ull) {
            if (g_verbose && g_rstat.sent) LOG("[sw2] rumble: %llu ticks (longest gap %.1f ms), %llu packets, %llu while Bluetooth was not ready", (unsigned long long)g_rstat.ticks, g_rstat.maxgap / 1e6, (unsigned long long)g_rstat.sent, (unsigned long long)g_rstat.busy);
            g_rstat.ticks = g_rstat.sent = g_rstat.busy = g_rstat.maxgap = 0; g_rstat.t0 = now;
        }
    });
}

int switch2_pro_enabled(void) {
    const char *e = getenv("DM_SW2");
    if (e) return atoi(e) != 0;
    char word[16];
    if (runtime_setting_word("switch2-pro.txt", word, sizeof word)) return atoi(word) == 1;
#ifdef MNG_SWITCH2_PRO_DEFAULT_ON
    return 1;
#else
    return 0;
#endif
}

void switch2_pro_start(void (*refresh)(void), int (*focused)(void)) {
    if (g_central || !refresh || !focused) return;
    if (!switch2_pro_enabled()) return;
    const char *e;
    if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"]) {
        LOG("[sw2] Missing Bluetooth usage description");
        return;
    }
    refresh_input = refresh;
    accept_input = focused;
    e = getenv("DM_SW2_VERBOSE"); g_verbose = e && atoi(e);
    g_motion = runtime_gyro_enabled();
    e = getenv("DM_SW2_MAP"); if (e && !(g_map_set = s2_map_parse(e, g_map))) LOG("[sw2] DM_SW2_MAP is not six numbers of 1..6 (signs allowed), like -1,-2,-3,4,5,6: using the built-in maps");
    e = getenv("DM_SW2_GYRO_DPS");
    if (e && isfinite(atof(e)) && atof(e) > 0 && atof(e) <= 10)
        g_gyro = (float)atof(e) * 3.14159265358979323846f / 180.f;
    g_sessions = [NSMutableDictionary new];
    g_delegate = [S2Central new];
    unsigned v[6]; char sep; e = getenv("DM_SW2_HOST");
    if (e && sscanf(e, "%x%c%x%c%x%c%x%c%x%c%x", &v[0], &sep, &v[1], &sep, &v[2], &sep, &v[3], &sep, &v[4], &sep, &v[5]) == 11) { for (int i = 0; i < 6; i++) g_host[i] = (uint8_t)v[5 - i]; g_host_known = 1; }
    s2_central_start();   // the main queue: the pad callbacks run where the front end's do. On the Mac this Mac's address is read once Bluetooth is allowed (centralManagerDidUpdateState)
}
