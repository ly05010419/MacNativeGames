/* iOS / iPadOS AVAudioSession & route-observer bridge (audio_ios_route.m): pure C interface so audio_mixer.c and
   ios/Sources/main.m can coordinate session configuration, route queries, and serialized lifecycle/interruption rebuilds
   without pulling AVFAudio/UIKit headers into C translation units. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "audio_route.h"

typedef enum {
    AUDIO_IOS_EVENT_ROUTE_CHANGED = 0,
    AUDIO_IOS_EVENT_SPATIAL_CAPS_CHANGED,
    AUDIO_IOS_EVENT_INTERRUPTION_BEGAN,
    AUDIO_IOS_EVENT_INTERRUPTION_ENDED,
    AUDIO_IOS_EVENT_MEDIA_RESET,
    AUDIO_IOS_EVENT_BACKGROUND,
    AUDIO_IOS_EVENT_FOREGROUND,
    AUDIO_IOS_EVENT_RETRY_ACTIVATE
} AudioIosEvent;

/* Invoked on the dedicated serial dispatch queue (never on the UI main thread and never from an audio RT callback). */
typedef void (*AudioIosRouteCallback)(AudioIosEvent ev, const char *why, void *ctx);

/* Configures AVAudioSession category/mode/policy and (when spatial_on!=0) setSupportsMultichannelContent:YES.
   Safe to call multiple times (e.g. at launch and after media services reset). */
void audio_ios_session_configure(int spatial_on);
/* Activates AVAudioSession (setActive:YES). Returns 1 on success, 0 on error (logged). */
int audio_ios_session_activate(int spatial_on, const char *why);
/* Queries the current AVAudioSession output port, negotiates preferredOutputNumberOfChannels=6 on 6ch+ HDMI/DP when
   want_multichannel!=0, fills human-readable name & stable port UID (truncated NUL-terminated), and returns AudioDeviceInfo.
   Also writes the current hardware IO buffer period in frames (at `rate`) into *out_period_frames if non-NULL. */
AudioDeviceInfo audio_ios_query_output(int rate, int want_multichannel,
                                       char *name, size_t name_sz,
                                       char *uid, size_t uid_sz,
                                       uint32_t *out_period_frames);
/* Registers/unregisters the mixer's route/lifecycle callback on the serialized queue (debounced for route/caps bursts). */
void audio_ios_route_register(AudioIosRouteCallback cb, void *ctx);
void audio_ios_route_unregister(void);
/* Posts an external lifecycle/restart event onto the same serialized audio route queue (non-blocking, safe from main thread). */
void audio_ios_route_dispatch(AudioIosEvent ev, const char *why);
/* Schedules/cancels a generation-stamped AUDIO_IOS_EVENT_RETRY_ACTIVATE on the serialized audio route queue.
   Must only be called from inside the serialized route callback (totk.audio.route). */
void audio_ios_route_schedule_retry(unsigned delay_ms);
void audio_ios_route_cancel_retry(void);
/* Stores/reads a short human-readable status label of the active route (e.g. "5.1 Spatial (AirPods)") for logs/UI. */
void audio_ios_set_active_route_label(const char *label);
void audio_ios_get_active_route_label(char *buf, size_t sz);
