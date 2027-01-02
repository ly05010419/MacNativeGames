/* iOS / iPadOS AVAudioSession configuration, output route query, and serialized lifecycle/route observer bridge
   (audio_ios_route.h). Keeps AVFAudio / UIKit out of C translation units (audio_mixer.c) and ensures every route,
   spatial-capability, interruption, reset, and foreground/background event is serialized on one dedicated queue
   ("totk.audio.route"), never invoking the mixer callback synchronously on the UI main thread or an audio RT thread. */
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE && defined(MNG_AUDIO_SPATIAL) && MNG_AUDIO_SPATIAL
#import <AVFAudio/AVFAudio.h>
#import <UIKit/UIKit.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_ios_route.h"

#define AUDIO_IOS_ROUTE_DEBOUNCE_MS 80

enum {
    DEBOUNCE_BIT_ROUTE = 1u << 0,
    DEBOUNCE_BIT_CAPS  = 1u << 1,
};

static const void *const kRouteQueueKey = &kRouteQueueKey;
static AudioIosRouteCallback g_cb;
static void *g_ctx;
static uint64_t g_debounce_gen;
static unsigned g_debounce_mask;
static NSString *g_debounce_why;
static uint64_t g_retry_gen;
static NSMutableArray *g_observers;

static pthread_mutex_t g_label_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_route_label[256];

static dispatch_queue_t route_queue(void) {
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(
            DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0);
        q = dispatch_queue_create("totk.audio.route", attr);
        dispatch_queue_set_specific(q, kRouteQueueKey, (void *)kRouteQueueKey, NULL);
    });
    return q;
}

static void run_on_route_queue_sync(dispatch_block_t blk) {
    if (dispatch_get_specific(kRouteQueueKey) == kRouteQueueKey) {
        blk();
    } else {
        dispatch_sync(route_queue(), blk);
    }
}

static void copy_cstr(char *dst, size_t dst_sz, const char *src) {
    if (!dst || !dst_sz) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_sz, "%s", src);
}

static const char *route_change_reason_name(AVAudioSessionRouteChangeReason reason) {
    switch (reason) {
    case AVAudioSessionRouteChangeReasonNewDeviceAvailable: return "route-new-device";
    case AVAudioSessionRouteChangeReasonOldDeviceUnavailable: return "route-old-device-unavailable";
    case AVAudioSessionRouteChangeReasonCategoryChange: return "route-category-change";
    case AVAudioSessionRouteChangeReasonOverride: return "route-override";
    case AVAudioSessionRouteChangeReasonWakeFromSleep: return "route-wake";
    case AVAudioSessionRouteChangeReasonNoSuitableRouteForCategory: return "route-no-suitable";
    case AVAudioSessionRouteChangeReasonRouteConfigurationChange: return "route-config-change";
    case AVAudioSessionRouteChangeReasonUnknown:
    default:
        return "route-change";
    }
}

static AudioIosPortKind port_kind_from_av(AVAudioSessionPort portType) {
    if (!portType) return AUDIO_IOS_PORT_NONE;
    if ([portType isEqualToString:AVAudioSessionPortBuiltInSpeaker]) return AUDIO_IOS_PORT_BUILTIN_SPEAKER;
    if ([portType isEqualToString:AVAudioSessionPortBluetoothA2DP]) return AUDIO_IOS_PORT_BLUETOOTH_A2DP;
    if ([portType isEqualToString:AVAudioSessionPortBluetoothLE]) return AUDIO_IOS_PORT_BLUETOOTH_LE;
    if ([portType isEqualToString:AVAudioSessionPortBluetoothHFP]) return AUDIO_IOS_PORT_BLUETOOTH_HFP;
    if ([portType isEqualToString:AVAudioSessionPortHeadphones] ||
        [portType isEqualToString:AVAudioSessionPortLineOut]) {
        return AUDIO_IOS_PORT_HEADPHONES;
    }
    if ([portType isEqualToString:AVAudioSessionPortHDMI] ||
        [portType isEqualToString:AVAudioSessionPortDisplayPort] ||
        [portType isEqualToString:AVAudioSessionPortThunderbolt]) {
        return AUDIO_IOS_PORT_HDMI;
    }
    if ([portType isEqualToString:AVAudioSessionPortUSBAudio]) return AUDIO_IOS_PORT_USB_AUDIO;
    if ([portType isEqualToString:AVAudioSessionPortAirPlay]) return AUDIO_IOS_PORT_AIRPLAY;
    return AUDIO_IOS_PORT_OTHER;
}

void audio_ios_session_configure(int spatial_on) {
    @autoreleasepool {
        AVAudioSession *session = AVAudioSession.sharedInstance;
        const char *policy_env = getenv("TOTK_IOS_AUDIO_POLICY");
        BOOL longform = (policy_env && !strcmp(policy_env, "longform"));
        AVAudioSessionRouteSharingPolicy policy =
            longform ? AVAudioSessionRouteSharingPolicyLongFormAudio : AVAudioSessionRouteSharingPolicyDefault;
        NSError *catErr = nil;
        /* Never set AVAudioSessionCategoryOptionMixWithOthers: Playback with options:0 owns spatial/multichannel routing. */
        BOOL catOk = [session setCategory:AVAudioSessionCategoryPlayback
                                     mode:AVAudioSessionModeDefault
                       routeSharingPolicy:policy
                                  options:0
                                    error:&catErr];
        if (longform) {
            if (@available(iOS 17.0, *)) {
                NSError *discErr = nil;
                if (![session setPrefersInterruptionOnRouteDisconnect:NO error:&discErr]) {
                    fprintf(stderr, "[totk-audio] ios setPrefersInterruptionOnRouteDisconnect:NO failed: %s\n",
                            discErr ? discErr.localizedDescription.UTF8String : "?");
                }
            }
        }
        if (spatial_on) {
            if (@available(iOS 15.0, *)) {
                NSError *mcErr = nil;
                if (![session setSupportsMultichannelContent:YES error:&mcErr]) {
                    fprintf(stderr, "[totk-audio] ios setSupportsMultichannelContent:YES failed: %s\n",
                            mcErr ? mcErr.localizedDescription.UTF8String : "?");
                }
            }
        }
        fprintf(stderr, "[totk-audio] ios session configured: category=%s policy=%s spatial=%d ok=%d err=%s\n",
                session.category.UTF8String ?: "?", longform ? "longform" : "default",
                spatial_on ? 1 : 0, (int)catOk,
                catErr ? catErr.localizedDescription.UTF8String : "none");
    }
}

int audio_ios_session_activate(int spatial_on, const char *why) {
    @autoreleasepool {
        AVAudioSession *session = AVAudioSession.sharedInstance;
        if (![session.category isEqualToString:AVAudioSessionCategoryPlayback]) {
            audio_ios_session_configure(spatial_on);
        } else if (spatial_on) {
            if (@available(iOS 15.0, *)) {
                if (!session.supportsMultichannelContent) {
                    NSError *mcErr = nil;
                    if (![session setSupportsMultichannelContent:YES error:&mcErr]) {
                        fprintf(stderr, "[totk-audio] ios setSupportsMultichannelContent:YES failed (%s): %s\n",
                                why ? why : "activate", mcErr ? mcErr.localizedDescription.UTF8String : "?");
                    }
                }
            }
        }
        NSError *actErr = nil;
        BOOL ok = [session setActive:YES error:&actErr];
        AVAudioSessionPortDescription *outPort = session.currentRoute.outputs.firstObject;
        double out_lat_ms = (isfinite(session.outputLatency) && session.outputLatency > 0.0)
                                ? session.outputLatency * 1000.0
                                : 0.0;
        fprintf(stderr, "[totk-audio] audio session category=%s active=%d spatial=%d why=%s route=%s(%s) out_ch=%ld/%ld out_lat=%.1fms err=%s\n",
                session.category.UTF8String ?: "?", (int)ok, spatial_on ? 1 : 0, why ? why : "?",
                outPort.portType.UTF8String ?: "none", outPort.portName.UTF8String ?: "?",
                (long)session.outputNumberOfChannels, (long)session.maximumOutputNumberOfChannels,
                out_lat_ms,
                actErr ? actErr.localizedDescription.UTF8String : "none");
        return ok ? 1 : 0;
    }
}

AudioDeviceInfo audio_ios_query_output(int rate, int want_multichannel,
                                       char *name, size_t name_sz,
                                       char *uid, size_t uid_sz,
                                       uint32_t *out_period_frames) {
    if (name && name_sz) name[0] = '\0';
    if (uid && uid_sz) uid[0] = '\0';
    if (out_period_frames) *out_period_frames = 512;

    @autoreleasepool {
        AVAudioSession *session = AVAudioSession.sharedInstance;
        AVAudioSessionPortDescription *outPort = session.currentRoute.outputs.firstObject;
        if (!outPort) {
            return audio_device_info_from_ios(AUDIO_IOS_PORT_NONE, 0, 0, 0);
        }

        copy_cstr(name, name_sz, outPort.portName.UTF8String);
        copy_cstr(uid, uid_sz, outPort.UID.UTF8String);

        AudioIosPortKind port = port_kind_from_av(outPort.portType);
        NSInteger maxOut = session.maximumOutputNumberOfChannels;
        if (port == AUDIO_IOS_PORT_HDMI && want_multichannel && maxOut >= 6) {
            NSInteger target = maxOut < 6 ? maxOut : 6;
            NSError *chErr = nil;
            if (![session setPreferredOutputNumberOfChannels:target error:&chErr]) {
                fprintf(stderr, "[totk-audio] ios setPreferredOutputNumberOfChannels:%ld failed: %s\n",
                        (long)target, chErr ? chErr.localizedDescription.UTF8String : "?");
            }
        }

        NSInteger curOut = session.outputNumberOfChannels;
        if (out_period_frames) {
            double dur = session.IOBufferDuration;
            uint32_t period = 512;
            if (rate > 0 && dur > 0.0 && isfinite(dur)) {
                double raw = dur * (double)rate;
                if (isfinite(raw) && raw > 0.0) {
                    if (raw < 64.0) period = 64;
                    else if (raw > 4096.0) period = 4096;
                    else period = (uint32_t)llround(raw);
                }
            }
            *out_period_frames = period;
        }

        int spatial_enabled = 0;
        if (@available(iOS 15.0, *)) {
            spatial_enabled = outPort.isSpatialAudioEnabled ? 1 : 0;
        }
        return audio_device_info_from_ios(port, (int)maxOut, (int)curOut, spatial_enabled);
    }
}

static void remove_observers_locked(void) {
    if (!g_observers) return;
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    for (id obs in g_observers) {
        [nc removeObserver:obs];
    }
    [g_observers removeAllObjects];
}

static void dispatch_event_now_locked(AudioIosEvent ev, NSString *why) {
    /* Do NOT bump g_debounce_gen here: an immediate lifecycle event (e.g. FOREGROUND) within 80 ms of a
       debounced ROUTE_CHANGED / SPATIAL_CAPS_CHANGED must not silently cancel that pending route update. */
    if (g_cb) {
        g_cb(ev, why ? why.UTF8String : "", g_ctx);
    }
}

static void dispatch_event_debounced_locked(AudioIosEvent ev, NSString *why) {
    unsigned bit = (ev == AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED) ? DEBOUNCE_BIT_CAPS : DEBOUNCE_BIT_ROUTE;
    g_debounce_mask |= bit;
    if (bit == DEBOUNCE_BIT_CAPS || !(g_debounce_mask & DEBOUNCE_BIT_CAPS)) {
        g_debounce_why = why;
    }
    uint64_t gen = ++g_debounce_gen;
    dispatch_time_t when = dispatch_time(DISPATCH_TIME_NOW, (int64_t)AUDIO_IOS_ROUTE_DEBOUNCE_MS * NSEC_PER_MSEC);
    dispatch_after(when, route_queue(), ^{
        if (gen != g_debounce_gen) return;
        unsigned mask = g_debounce_mask;
        NSString *finalWhy = g_debounce_why;
        g_debounce_mask = 0;
        g_debounce_why = nil;
        AudioIosEvent finalEv = (mask & DEBOUNCE_BIT_CAPS) ? AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED
                                                           : AUDIO_IOS_EVENT_ROUTE_CHANGED;
        if (g_cb) {
            g_cb(finalEv, finalWhy ? finalWhy.UTF8String : "", g_ctx);
        }
    });
}

static void install_observers_locked(void) {
    if (!g_observers) g_observers = [NSMutableArray arrayWithCapacity:6];
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    dispatch_queue_t q = route_queue();

    [g_observers addObject:[nc addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) {
            NSUInteger reason = [n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
            if (reason == AVAudioSessionRouteChangeReasonCategoryChange) return;
            NSString *why = [NSString stringWithUTF8String:route_change_reason_name((AVAudioSessionRouteChangeReason)reason)]
                                ?: @"route-change";
            dispatch_async(q, ^{
                dispatch_event_debounced_locked(AUDIO_IOS_EVENT_ROUTE_CHANGED, why);
            });
        }]];

    if (@available(iOS 15.0, *)) {
        [g_observers addObject:[nc addObserverForName:AVAudioSessionSpatialPlaybackCapabilitiesChangedNotification object:nil queue:nil
            usingBlock:^(NSNotification *n) {
                NSNumber *en = n.userInfo[AVAudioSessionSpatialAudioEnabledKey];
                NSString *why = en ? (en.boolValue ? @"spatial-caps-enabled" : @"spatial-caps-disabled")
                                   : @"spatial-caps-changed";
                dispatch_async(q, ^{
                    dispatch_event_debounced_locked(AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED, why);
                });
            }]];
    }

    [g_observers addObject:[nc addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) {
            NSNumber *typeNum = n.userInfo[AVAudioSessionInterruptionTypeKey];
            if (!typeNum) return;
            NSUInteger type = typeNum.unsignedIntegerValue;
            if (type == AVAudioSessionInterruptionTypeBegan) {
                dispatch_async(q, ^{
                    dispatch_event_now_locked(AUDIO_IOS_EVENT_INTERRUPTION_BEGAN, @"interruption-began");
                });
            } else if (type == AVAudioSessionInterruptionTypeEnded) {
                NSUInteger opts = [n.userInfo[AVAudioSessionInterruptionOptionKey] unsignedIntegerValue];
                NSString *why = (opts & AVAudioSessionInterruptionOptionShouldResume)
                                    ? @"interruption-ended-resume"
                                    : @"interruption-ended";
                dispatch_async(q, ^{
                    dispatch_event_now_locked(AUDIO_IOS_EVENT_INTERRUPTION_ENDED, why);
                });
            }
        }]];

    [g_observers addObject:[nc addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) {
            (void)n;
            dispatch_async(q, ^{
                dispatch_event_now_locked(AUDIO_IOS_EVENT_MEDIA_RESET, @"media-services-reset");
            });
        }]];

    [g_observers addObject:[nc addObserverForName:UIApplicationDidEnterBackgroundNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) {
            (void)n;
            dispatch_async(q, ^{
                dispatch_event_now_locked(AUDIO_IOS_EVENT_BACKGROUND, @"did-enter-background");
            });
        }]];

    [g_observers addObject:[nc addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil
        usingBlock:^(NSNotification *n) {
            (void)n;
            dispatch_async(q, ^{
                dispatch_event_now_locked(AUDIO_IOS_EVENT_FOREGROUND, @"did-become-active");
            });
        }]];
}

void audio_ios_route_register(AudioIosRouteCallback cb, void *ctx) {
    @autoreleasepool {
        run_on_route_queue_sync(^{
            remove_observers_locked();
            g_debounce_gen++;
            g_debounce_mask = 0;
            g_debounce_why = nil;
            g_retry_gen++;
            g_cb = cb;
            g_ctx = ctx;
            if (g_cb) {
                install_observers_locked();
            }
        });
    }
}

void audio_ios_route_unregister(void) {
    @autoreleasepool {
        run_on_route_queue_sync(^{
            remove_observers_locked();
            g_debounce_gen++;
            g_debounce_mask = 0;
            g_debounce_why = nil;
            g_retry_gen++;
            g_cb = NULL;
            g_ctx = NULL;
        });
    }
}

void audio_ios_route_dispatch(AudioIosEvent ev, const char *why) {
    @autoreleasepool {
        NSString *whyCopy = (why && *why) ? ([NSString stringWithUTF8String:why] ?: @"") : @"";
        dispatch_async(route_queue(), ^{
            dispatch_event_now_locked(ev, whyCopy);
        });
    }
}

void audio_ios_route_schedule_retry(unsigned delay_ms) {
    uint64_t gen = ++g_retry_gen;
    dispatch_time_t when = dispatch_time(DISPATCH_TIME_NOW, (int64_t)delay_ms * NSEC_PER_MSEC);
    dispatch_after(when, route_queue(), ^{
        if (gen != g_retry_gen) return;
        if (g_cb) {
            g_cb(AUDIO_IOS_EVENT_RETRY_ACTIVATE, "retry session activate", g_ctx);
        }
    });
}

void audio_ios_route_cancel_retry(void) {
    g_retry_gen++;
}

void audio_ios_set_active_route_label(const char *label) {
    pthread_mutex_lock(&g_label_mu);
    if (label && *label) {
        snprintf(g_route_label, sizeof g_route_label, "%s", label);
    } else {
        g_route_label[0] = '\0';
    }
    pthread_mutex_unlock(&g_label_mu);
}

void audio_ios_get_active_route_label(char *buf, size_t sz) {
    if (!buf || !sz) return;
    pthread_mutex_lock(&g_label_mu);
    snprintf(buf, sz, "%s", g_route_label);
    pthread_mutex_unlock(&g_label_mu);
}
#else
typedef int audio_ios_route_unused_;
#endif
