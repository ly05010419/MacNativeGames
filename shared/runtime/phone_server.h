/* One opt-in LAN listener for the embedded page and its WebSocket. The main
   queue owns the sockets and controller state. No blocking I/O, DNS, file
   routes or requests to other hosts. Each dispatch event has bounded work. */
#pragma once
#import <Foundation/Foundation.h>
#include <arpa/inet.h>
#include <CommonCrypto/CommonDigest.h>
#include "phone_tls.h"
#include "phone_input.h"
#include "phone_page.h"

@interface MNGPhonePeer : NSObject
@property int seat;
@property nw_connection_t connection;
@property MNGPhoneMotion motion;
@property NSMutableData *input, *output;
@property NSTimeInterval deadline, ackAt, motionUntil, rumbleAt;
@property BOOL live, closing, writing;
@property NSData *last;
@end
@implementation MNGPhonePeer
@end

@interface MNGPhoneServer : NSObject
@property nw_listener_t listener;
@property dispatch_source_t timer;
@property BOOL secure;
@property NSMutableSet<MNGPhonePeer *> *peers;
@property NSString *host;
@property NSArray<NSString *> *tokens;
@property (copy) void (^changed)(void);
@property (copy) void (^ready)(BOOL success);
- (BOOL)start:(NSString *)address identity:(sec_identity_t)identity;
- (void)stop;
- (BOOL)connected:(int)seat;
- (NSString *)url:(int)seat;
@end

@implementation MNGPhoneServer
- (NSString *)url:(int)seat {
    // The fragment stays out of HTTP requests. No credentials in the page.
    if (!_host) return nil;
    return [NSString stringWithFormat:@"%@://%@/#%@", _secure ? @"https" : @"http", _host, _tokens[seat]];
}

- (BOOL)connected:(int)seat {
    for (MNGPhonePeer *p in _peers) if (p.seat == seat && p.live) return YES;
    return NO;
}

// The game exposes one pair of grips. Only the first player's phone gets
// that feedback. Sample at frame rate while connected, without queuing
// missed bursts on a slow socket. A single pulse always ends on its own.
- (void)rumble:(MNGPhonePeer *)p now:(double)now {
    if (p.writing || p.output.length) return;
    uint8_t duration = runtime_phone_rumble();
    if (duration ? now < p.rumbleAt : !p.rumbleAt) return;
    const uint8_t frame[] = {0x82, 1, duration};
    [p.output appendBytes:frame length:sizeof frame];
    p.rumbleAt = duration ? now + .064 : 0;
    [self flush:p];
}

- (void)drop:(MNGPhonePeer *)p {
    if (![_peers containsObject:p]) return;
    [_peers removeObject:p];
    nw_connection_cancel(p.connection);
    if (p.motionUntil) p.motion(NULL);
    if (p.live) {
        if (!p.seat && _timer)
            dispatch_source_set_timer(_timer, DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC, 5 * NSEC_PER_MSEC);
        runtime_phone_pad_set(p.seat, NULL);
        if (_changed) _changed();
    }
}

- (void)stop {
    if (!_listener) return;
    nw_listener_cancel(_listener);
    dispatch_source_cancel(_timer);
    _listener = nil; _timer = nil;
    for (MNGPhonePeer *p in _peers.allObjects) [self drop:p];
    _tokens = nil;
    _host = nil;
}

- (void)flush:(MNGPhonePeer *)p {
    if (p.writing || !p.output.length || ![_peers containsObject:p]) return;
    p.writing = YES;
    NSData *data = p.output;
    p.output = [NSMutableData data];
    dispatch_data_t content = dispatch_data_create(data.bytes, data.length, dispatch_get_main_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    nw_connection_send(p.connection, content, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, true, ^(nw_error_t error) {
        p.writing = NO;
        if (error || p.closing) [self drop:p];
        else [self flush:p];
    });
}

- (void)reply:(MNGPhonePeer *)p status:(NSString *)status body:(NSData *)body {
    NSString *head = [NSString stringWithFormat:
        @"HTTP/1.1 %@\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %lu\r\n"
         "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
         "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; "
         "connect-src %@://%@; frame-ancestors 'none'; base-uri 'none'\r\nConnection: close\r\n\r\n",
         status, (unsigned long)body.length, _secure ? @"wss" : @"ws", _host];
    p.closing = YES;
    [p.output appendData:[head dataUsingEncoding:NSASCIIStringEncoding]];
    if (body) [p.output appendData:body];
    [self flush:p];
}

- (void)request:(MNGPhonePeer *)p {
    NSData *end = [@"\r\n\r\n" dataUsingEncoding:NSASCIIStringEncoding];
    NSRange range = [p.input rangeOfData:end options:0 range:NSMakeRange(0, p.input.length)];
    if (range.location == NSNotFound) return;
    NSString *request = [[NSString alloc] initWithData:p.input encoding:NSASCIIStringEncoding];
    if (!request || NSMaxRange(range) != p.input.length) { [self drop:p]; return; }
    NSArray<NSString *> *lines = [request componentsSeparatedByString:@"\r\n"];
    NSMutableDictionary *headers = [NSMutableDictionary dictionary];
    for (NSUInteger i = 1; i + 2 < lines.count; i++) {
        NSRange colon = [lines[i] rangeOfString:@":"];
        if (!colon.length) { [self drop:p]; return; }
        NSString *name = [lines[i] substringToIndex:colon.location].lowercaseString;
        if (headers[name]) { [self drop:p]; return; }
        headers[name] = [[lines[i] substringFromIndex:NSMaxRange(colon)]
                          stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    }
    if (![headers[@"host"] isEqual:_host]) { [self drop:p]; return; }
    if ([lines.firstObject isEqual:@"GET / HTTP/1.1"]) {
        [self reply:p status:@"200 OK" body:[NSData dataWithBytesNoCopy:(void *)mngPhonePage
                                                        length:sizeof mngPhonePage - 1 freeWhenDone:NO]];
        return;
    }
    int seat = -1;
    for (int i = 0; i < MNG_PHONE_SEATS; ++i)
        if ([lines.firstObject isEqual:[NSString stringWithFormat:@"GET /pad/%@ HTTP/1.1", _tokens[i]]]) seat = i;
    NSString *key = headers[@"sec-websocket-key"];
    BOOL upgrade = NO;
    for (NSString *token in [[headers[@"connection"] lowercaseString] componentsSeparatedByString:@","]) {
        if ([[token stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet] isEqual:@"upgrade"]) {
            upgrade = YES;
            break;
        }
    }
    if (seat < 0 || ![headers[@"origin"] isEqual:[(_secure ? @"https://" : @"http://") stringByAppendingString:_host]] ||
        !upgrade || ![[headers[@"upgrade"] lowercaseString] isEqual:@"websocket"] ||
        ![headers[@"sec-websocket-version"] isEqual:@"13"] || key.length != 24 ||
        [[NSData alloc] initWithBase64EncodedString:key options:0].length != 16) {
        [self reply:p status:@"403 Forbidden" body:nil]; return;
    }
    for (MNGPhonePeer *other in _peers) if (other.seat == seat) {
        [self reply:p status:@"409 Conflict" body:nil]; return;
    }
    // RFC 6455 opening handshake. No compression or extensions negotiated.
    NSData *challenge = [[key stringByAppendingString:@"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"]
                         dataUsingEncoding:NSASCIIStringEncoding];
    uint8_t digest[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1(challenge.bytes, (CC_LONG)challenge.length, digest);
    NSString *accept = [[NSData dataWithBytes:digest length:sizeof digest] base64EncodedStringWithOptions:0];
    NSString *response = [NSString stringWithFormat:@"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                          "Connection: Upgrade\r\nSec-WebSocket-Accept: %@\r\n\r\n", accept];
    [p.output appendData:[response dataUsingEncoding:NSASCIIStringEncoding]];
    p.input.length = 0;
    p.seat = seat;
    if (_secure && seat == 0) p.motion = runtime_phone_motion();
    [self flush:p];
}

- (void)frames:(MNGPhonePeer *)p {
    // Masked button reports (6 bytes), optional motion (12) and short pings.
    NSUInteger offset = 0;
    const uint8_t *bytes = p.input.bytes;
    while (p.input.length - offset >= 2) {
        const uint8_t *frame = bytes + offset;
        uint8_t op = frame[0], size = frame[1] & 127;
        if (!(frame[1] & 128) || size > 125 || (op != 0x89 && (op != 0x82 || (size != 6 && !(size == 12 && p.motion && p.live))))) {
            [self drop:p]; return;
        }
        if (p.input.length - offset < 6u + size) break;
        uint8_t data[125];
        for (int i = 0; i < size; i++) data[i] = frame[6+i] ^ frame[2+(i&3)];
        offset += 6 + size;
        if (op == 0x89) {
            uint8_t pong[] = {0x8a, size};
            if (p.output.length > 1024) { [self drop:p]; return; }
            [p.output appendBytes:pong length:2];
            [p.output appendBytes:data length:size];
            continue;
        }
        double now = NSProcessInfo.processInfo.systemUptime;
        if (size == 12) {
            // A zero report releases motion without releasing buttons. A
            // sensor stream alone cannot keep the seat's heartbeat alive.
            BOOL valid = memcmp(data, (uint8_t[12]){0}, 12) != 0;
            p.motion(valid ? data : NULL);
            p.motionUntil = valid ? now + .2 : 0;
            continue;
        }
        for (int i = 2; i < 6; ++i) if (data[i] == 128) { [self drop:p]; return; }
        p.deadline = now + 0.65;
        if (now >= p.ackAt) {
            // Browser WebSockets have no JS ping API. A periodic seat reply
            // also detects one-way network loss on the phone.
            uint8_t ack[] = {0x81, p.motion ? 3 : 2, (uint8_t)('1' + p.seat), 'P', '+'};
            [p.output appendBytes:ack length:2u + ack[1]];
            p.ackAt = now + 0.4;
        }
        if (!p.live || memcmp(data, p.last.bytes, 6)) {
            BOOL first = !p.live;
            p.live = YES;
            p.last = [NSData dataWithBytes:data length:6];
            runtime_phone_pad_set(p.seat, data);
            if (first && !p.seat)
                dispatch_source_set_timer(_timer, DISPATCH_TIME_NOW, 16 * NSEC_PER_MSEC, 2 * NSEC_PER_MSEC);
            if (first && _changed) _changed();
        }
    }
    if (offset) [p.input replaceBytesInRange:NSMakeRange(0, offset) withBytes:NULL length:0];
    if (p.output.length) [self flush:p];
}

- (void)readPeer:(MNGPhonePeer *)p {
    if (p.closing || ![_peers containsObject:p]) return;
    nw_connection_receive(p.connection, 1, p.seat < 0 ? 2048 : 384,
        ^(dispatch_data_t content, nw_content_context_t context, bool end, nw_error_t error) {
        (void)context;
        if (![self.peers containsObject:p]) return;
        if (error || !content || p.input.length + dispatch_data_get_size(content) > 8192 || p.output.length > 2048) {
            [self drop:p]; return;
        }
        const void *bytes;
        size_t length;
        __attribute__((objc_precise_lifetime)) dispatch_data_t map = dispatch_data_create_map(content, &bytes, &length);
        if (!map) { [self drop:p]; return; }
        [p.input appendBytes:bytes length:length];
        if (p.seat < 0) [self request:p];
        else [self frames:p];
        if (end && !p.closing) [self drop:p];
        else [self readPeer:p];
    });
}

- (void)acceptPeer:(nw_connection_t)connection {
    if (!_host || _peers.count >= 8) { nw_connection_cancel(connection); return; }
    MNGPhonePeer *p = [MNGPhonePeer new];
    p.connection = connection;
    p.seat = -1;
    p.input = [NSMutableData data];
    p.output = [NSMutableData data];
    p.deadline = NSProcessInfo.processInfo.systemUptime + 4;
    [_peers addObject:p];
    nw_connection_set_queue(connection, dispatch_get_main_queue());
    nw_connection_start(connection);
    [self readPeer:p];
}

- (BOOL)start:(NSString *)address identity:(sec_identity_t)identity {
    [self stop];
    struct sockaddr_in addr = {.sin_len = sizeof addr, .sin_family = AF_INET};
    if (inet_pton(AF_INET, address.UTF8String, &addr.sin_addr) != 1 || !addr.sin_addr.s_addr) return NO;
    _secure = identity != nil;
    nw_parameters_configure_protocol_block_t tls = NW_PARAMETERS_DISABLE_PROTOCOL;
    if (identity) tls = ^(nw_protocol_options_t options) {
        sec_protocol_options_t security = nw_tls_copy_sec_protocol_options(options);
        sec_protocol_options_set_local_identity(security, identity);
        sec_protocol_options_set_min_tls_protocol_version(security, tls_protocol_version_TLSv12);
    };
    nw_parameters_t params = nw_parameters_create_secure_tcp(tls, ^(nw_protocol_options_t tcp) {
        nw_tcp_options_set_no_delay(tcp, true);
    });
    nw_parameters_set_local_endpoint(params, nw_endpoint_create_address((const struct sockaddr *)&addr));
    _listener = nw_listener_create(params);
    if (!_listener) return NO;
    _peers = [NSMutableSet set];
    __weak nw_listener_t listener = _listener;
    nw_listener_set_queue(_listener, dispatch_get_main_queue());
    nw_listener_set_state_changed_handler(_listener, ^(nw_listener_state_t state, nw_error_t error) {
        (void)error;
        if (!self.listener || self.listener != listener) return;
        if (state == nw_listener_state_ready) {
            self.host = [NSString stringWithFormat:@"%@:%u", address, nw_listener_get_port(self.listener)];
            NSMutableArray *keys = [NSMutableArray array];
            for (int i = 0; i < MNG_PHONE_SEATS; i++) [keys addObject:NSUUID.UUID.UUIDString];
            self.tokens = keys;
            if (self.ready) self.ready(YES);
        } else if (state == nw_listener_state_failed || state == nw_listener_state_waiting) {
            [self stop];
            if (self.ready) self.ready(NO);
        }
    });
    nw_listener_set_new_connection_handler(_listener, ^(nw_connection_t connection) {
        if (self.listener && self.listener == listener) [self acceptPeer:connection];
        else nw_connection_cancel(connection);
    });
    nw_listener_start(_listener);
    _timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(_timer, DISPATCH_TIME_NOW, NSEC_PER_MSEC * 50, NSEC_PER_MSEC * 5);
    dispatch_source_set_event_handler(_timer, ^{
        double now = NSProcessInfo.processInfo.systemUptime;
        for (MNGPhonePeer *p in self.peers.allObjects) {
            if (p.deadline < now) { [self drop:p]; continue; }
            if (p.live && !p.seat) [self rumble:p now:now];
            if (p.motionUntil && p.motionUntil < now) { p.motionUntil = 0; p.motion(NULL); }
        }
    });
    dispatch_resume(_timer);
    return YES;
}
@end
