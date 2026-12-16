/* Host side of applet, telemetry, NFC and error-display services that main reaches through IPC.
   Client-side SDK code (PlayReport encoding, keyboard presets, diag logging) runs unchanged; only the
   calls that would talk to system services are taken here. */
#include "runtime.h"
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#include "game_version.h"
#endif
#endif
#include <pthread.h>
#include <stdio.h>
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#include <stdlib.h>
#endif
#endif
#endif
#endif
#include <string.h>

/* ---------- nn::oe ---------- */
static float balance[2] = {1.0f, 1.0f};
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t message_cv = PTHREAD_COND_INITIALIZER;
static uint32_t messages[32]; static unsigned head, tail;
static uint64_t start_ns;
__attribute__((constructor)) static void started(void) { start_ns = runtime_now_ns(); }

#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* nn::oe::GetNotificationMessageEvent (Super Smash Bros. Ultimate 13.0.2): a thread of the game (main+0x3754540) waits on it
   and then pops the messages. The SDK sets its own event up in nn::oe::Initialize, which the host answers (services.c), so
   the SDK's stayed uninitialized and WaitSystemEvent asserted. The host hands out an event of its own instead: bound on the
   first call (that is a guest thread, as binding needs), auto-clear, signaled for every queued message. */
static uint8_t message_event[0x100] __attribute__((aligned(16)));
static int message_event_ready;
#else
#if defined(GAME_EOW)
/* The notification message event (Echoes of Wisdom waits on it with a MultiWait; TotK and Bayonetta 3 only poll). The
   host answers oe::Initialize itself, so the SDK never made the event; it is made on the first request, on that guest
   thread, by the SDK's own CreateSystemEvent (hle_bind_system_event). As on the Switch it stays signalled while
   messages are queued: a push signals it, the pop that empties the queue clears it. */
void hle_signal_system_event(void *event);
static _Alignas(16) uint8_t notification_event[0x100];
static int notification_bound;
static void notification_clear(void) {
    static void (*clear)(void *);
    if (!clear) { clear = runtime_symbol("_ZN2nn2os16ClearSystemEventEPNS0_15SystemEventTypeE"); if (!clear) runtime_fail("nn::os::ClearSystemEvent missing"); }
    clear(notification_event);
}
static void *get_notification_event(void) {
    pthread_mutex_lock(&lock);
    if (!notification_bound) { hle_bind_system_event(notification_event, 0); notification_bound = 1; }
    int pending = head != tail;
    pthread_mutex_unlock(&lock);
    if (pending) hle_signal_system_event(notification_event);
    return notification_event;
}

#endif
#endif
#endif
void runtime_oe_push_message(uint32_t message) {
    pthread_mutex_lock(&lock);
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    if (tail - head < 32) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
    if (tail - head < 32) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    int queued = tail - head < 32;
    if (queued) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
    int signal = queued && message_event_ready;
#else
#if defined(GAME_EOW)
    if (tail - head < 32) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
    int bound = notification_bound;
#elif defined(GAME_XCX)
    /* Focus notifications may flood this bounded queue. Keep one slot for the
       single critical ExitRequest, so a protected close cannot be lost. */
    if (tail - head < (message == 4 ? 32u : 31u)) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
#else
    if (tail - head < 32) { messages[tail++ % 32] = message; pthread_cond_broadcast(&message_cv); }
#endif
#endif
#endif
    pthread_mutex_unlock(&lock);
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (signal) hle_signal_system_event(message_event);
}
static void *notification_event(void) {
    pthread_mutex_lock(&lock); int first = !message_event_ready; int pending = head != tail; pthread_mutex_unlock(&lock);
    if (first) {
        hle_bind_system_event(message_event, 1);
        pthread_mutex_lock(&lock); message_event_ready = 1; pending = head != tail; pthread_mutex_unlock(&lock);
        if (pending) hle_signal_system_event(message_event);
        fprintf(stderr, "[ssbu] oe notification message event bound (%s)\n", pending ? "a message is waiting" : "no message yet");
    }
    return message_event;
#else
#if defined(GAME_EOW)
    if (bound) hle_signal_system_event(notification_event);
#endif
#endif
#endif
}
static void get_balance(float *l, float *r) { pthread_mutex_lock(&lock); if (l) *l = balance[0]; if (r) *r = balance[1]; pthread_mutex_unlock(&lock); }
static void set_balance(float l, float r) {
    if (l < 0 || l > 1 || r < 0 || r > 1) runtime_fail("volume balance out of range");
    pthread_mutex_lock(&lock); balance[0] = l; balance[1] = r; pthread_mutex_unlock(&lock);
}
static int64_t total_active_time(void) { return (int64_t)(runtime_now_ns() - start_ns); }   /* TimeSpan in ns */
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
/* The host never sleeps the console; the extended inactivity window has no further effect. */
static void inactivity_extended(unsigned char on) { (void)on; }
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
/* The host never sleeps the console; the extended inactivity window has no further effect. */
static _Atomic unsigned char inactivity_on;
static void inactivity_extended(unsigned char on) { inactivity_on = on != 0; }
/* Xenoblade Chronicles 3: reads the setting back, and asks for album notifications (the Mac has no album, so none come). */
static unsigned char inactivity_is_extended(void) { return inactivity_on; }
static int inactivity_extension_mode(void) { return inactivity_on; }
static void album_notification(void) {}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* The host never sleeps the console; the extended inactivity window has no further effect. */
static void inactivity_extended(unsigned char on) { (void)on; }
#else
#if defined(GAME_DREAD) || defined(GAME_XCX)
/* The host never sleeps the console; the extended inactivity window has no further effect. */
static void inactivity_extended(unsigned char on) { (void)on; }
#elif defined(GAME_EOW)
/* The host never sleeps the console; the extended inactivity window has no further effect, but reads back as set. */
static unsigned char inactivity_extended_on;
static void inactivity_extended(unsigned char on) { inactivity_extended_on = on; }
static unsigned char is_inactivity_extended(void) { return inactivity_extended_on; }
static int inactivity_extension_mode(void) { return 0; }   /* UserInactivityDetectionTimeExtensionMode: none */
/* The exit-request section (Echoes of Wisdom): on the Switch it defers the system's exit request while the game saves.
   The host has no system exit request; closing the window goes through the game's own save path (frontend.m). */
static void exit_request_section(void) {}
#else
#if defined(GAME_ACNH)
/* Preserve the SDK's read-after-write state. macOS display sleep is managed by
 * the native window, rather than a Horizon applet service. */
static unsigned char inactivity_is_extended;
static void inactivity_extended(unsigned char on) {
    pthread_mutex_lock(&lock); inactivity_is_extended = !!on; pthread_mutex_unlock(&lock);
}
static unsigned char inactivity_extended_get(void) {
    pthread_mutex_lock(&lock); unsigned char on = inactivity_is_extended; pthread_mutex_unlock(&lock); return on;
}
/* The native application's local account has no configured Horizon parental
 * restriction. This is permission, not network reachability (nifm stays offline).
 * 3.0.1 queries it after the introductory movie, through sdk+0x40a8a0. */
static unsigned char free_communication_available(void) { return 1; }
#else
/* The host never sleeps the console; the extended inactivity window has no further effect. */
static void inactivity_extended(unsigned char on) { (void)on; }
#endif
#endif
#endif
#endif
/* No system startup logo is drawn on the host, so there is nothing to dismiss. */
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
static void finish_startup_logo(void) { fprintf(stderr, "[totk] game finished startup logo\n"); }
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static void finish_startup_logo(void) { fprintf(stderr, "[totk] game finished startup logo\n"); }
#elif defined(GAME_PSV)
static void finish_startup_logo(void) { fprintf(stderr, "[psv] game finished startup logo\n"); }
#else
static void finish_startup_logo(void) { fprintf(stderr, "[totk] game finished startup logo\n"); }
#if defined(GAME_DREAD)
/* The host never sends an exit request (closing the window ends the process), so a section that holds exit requests
   back changes nothing (Metroid Dread enters one at start). */
static void exit_request_section(void) {}
#endif
#endif
#endif
/* The single native executable was launched directly; it has no predecessor
 * in an applet ExecuteProgram chain. -1 keeps the game's normal user-open path. */
static int previous_program_index(void) { return -1; }
/* A stable, nonzero resource id for this process's one application. Host input
 * and audio share that application; there is no separate system applet client. */
static uint64_t applet_resource_user_id(void) { return 1; }
#if defined(GAME_ORI)
/* Ori and the Blind Forest: a per-console, per-publisher id (Ryujinx answers it with a stub). One fixed id for this host. */
static void pseudo_device_id(uint8_t *uuid) { static const uint8_t id[16] = {0x4d,0x4e,0x47,0x2d,0x68,0x6f,0x73,0x74,0x2d,0x64,0x65,0x76,0x69,0x63,0x65,0x01}; if (uuid) memcpy(uuid, id, 16); }
#endif
static unsigned char try_pop_launch_parameter(uint64_t *size,void *buffer,uint64_t capacity) {
    (void)buffer;(void)capacity;if(size)*size=0;return 0;
}
static unsigned char try_pop(uint32_t *out) {
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    pthread_mutex_lock(&lock); int ok = head != tail; if (ok && out) *out = messages[head++ % 32]; pthread_mutex_unlock(&lock); return (unsigned char)ok;
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    pthread_mutex_lock(&lock); int ok = head != tail; if (ok && out) *out = messages[head++ % 32]; pthread_mutex_unlock(&lock); return (unsigned char)ok;
#else
#if defined(GAME_EOW)
    pthread_mutex_lock(&lock); int ok = head != tail; if (ok && out) *out = messages[head++ % 32];
    if (head == tail && notification_bound) notification_clear();   /* under the lock: a later push signals after it */
    pthread_mutex_unlock(&lock);
    return (unsigned char)ok;
#else
    pthread_mutex_lock(&lock); int ok = head != tail; if (ok && out) *out = messages[head++ % 32]; pthread_mutex_unlock(&lock); return (unsigned char)ok;
#endif
#endif
#endif
}
int runtime_core_away(void); void runtime_core_back(int *away);
static uint32_t pop(void) {
    __attribute__((cleanup(runtime_core_back))) int away = runtime_core_away();   /* blocks like a Horizon wait */
    pthread_mutex_lock(&lock); while (head == tail) pthread_cond_wait(&message_cv, &lock);
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    uint32_t m = messages[head++ % 32]; pthread_mutex_unlock(&lock); return m;
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    uint32_t m = messages[head++ % 32]; pthread_mutex_unlock(&lock); return m;
#else
#if defined(GAME_EOW)
    uint32_t m = messages[head++ % 32];
    if (head == tail && notification_bound) notification_clear();
    pthread_mutex_unlock(&lock);
    return m;
#else
    uint32_t m = messages[head++ % 32]; pthread_mutex_unlock(&lock); return m;
#endif
#endif
#endif
}

/* ---------- nn::prepo: play reports are not transmitted (no Nintendo servers) ---------- */
static uint64_t reports;
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
static unsigned report_save(const void *report) { (void)report; if (!(reports++ % 100)) fprintf(stderr, "[totk] play report kept local (not transmitted), count %llu\n", (unsigned long long)reports); return 0; }
#else
#if defined(GAME_PSV)
static unsigned report_save(const void *report) { (void)report; if (!(reports++ % 100)) fprintf(stderr, "[psv] play report kept local (not transmitted), count %llu\n", (unsigned long long)reports); return 0; }
#else
static unsigned report_save(const void *report) { (void)report; if (!(reports++ % 100)) fprintf(stderr, "[totk] play report kept local (not transmitted), count %llu\n", (unsigned long long)reports); return 0; }
#endif
#endif
static unsigned report_save_uid(const void *report, const void *uid) { (void)uid; return report_save(report); }
static unsigned immediate_transmission(void) { return 0; }
static unsigned connection_status(void *report, const char *a, const char *b, const char *c) { (void)report; (void)a; (void)b; (void)c; return 0; }
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
/* AddSessionId (Xenoblade Chronicles 3): the play-report session id, which only matters to a report that is sent; none is. */
static unsigned add_session_id(void *report, const char *key) { (void)report; (void)key; return 0; }
#endif
#endif

/* ---------- nn::nfp: the host has no NFC reader ---------- */
#define NFP_DEVICE_NOT_FOUND 0x8073u   /* nfp module 115, description 64 */
static int nfp_state;
static unsigned nfp_initialize(void) { nfp_state = 1; return 0; }
static unsigned nfp_finalize(void) { nfp_state = 0; return 0; }
static int nfp_get_state(void) { return nfp_state; }
static unsigned nfp_list(void *handles, int *count, int max) { (void)handles; (void)max; if (count) *count = 0; return NFP_DEVICE_NOT_FOUND; }
static unsigned nfp_attach_availability(void *event) { if (!event) runtime_fail("nfp availability event"); hle_bind_system_event(event, 0); return 0; }
static unsigned nfp_no_device(void) { return NFP_DEVICE_NOT_FOUND; }
static int nfp_device_state(const void *h) { (void)h; return 0; }

/* ---------- nn::err (nn::swkbd is in runtime/swkbd_host.c) ---------- */
static void show_error(uint32_t result) {
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    fprintf(stderr, "[totk] game error dialog: %04u-%04u (result %#x)\n", 2000 + (result & 0x1ff), (result >> 9) & 0x1fff, result);
#else
#if defined(GAME_PSV)
    fprintf(stderr, "[psv] game error dialog: %04u-%04u (result %#x)\n", 2000 + (result & 0x1ff), (result >> 9) & 0x1fff, result);
#else
    fprintf(stderr, "[totk] game error dialog: %04u-%04u (result %#x)\n", 2000 + (result & 0x1ff), (result >> 9) & 0x1fff, result);
#endif
#endif
}

#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). Exit requests are handled by the window (the section brackets change nothing);
   video recording has no Mac counterpart; the DLC shop and the DLC-version error screen are console applets. */
static void exit_section(void) {}
static void enable_recording(void) {}
static void unacceptable_aoc_version(void) { fprintf(stderr, "[botw] the game reported a DLC version it cannot use\n"); }
static uint32_t show_aoc_shop(uint64_t application, const void *user) { (void)application; (void)user; fprintf(stderr, "[botw] eShop DLC page: not available\n"); return 0; }
#endif
#elif defined(GAME_ORI)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). Exit requests are handled by the window (the section brackets change nothing);
   video recording has no Mac counterpart; the DLC shop and the DLC-version error screen are console applets. */
static void exit_section(void) {}
static void enable_recording(void) {}
static void unacceptable_aoc_version(void) { fprintf(stderr, "[botw] the game reported a DLC version it cannot use\n"); }
static uint32_t show_aoc_shop(uint64_t application, const void *user) { (void)application; (void)user; fprintf(stderr, "[botw] eShop DLC page: not available\n"); return 0; }
/* A game asking to start itself again is a restart (relaunch.c, Q74). Smash calls nn::oe::RequestToRelaunchApplication()
   after its language changes; in the SDK that goes on to nn::applet::RequestToRelaunchApplication(storage), which
   calls nn::applet::RequestToLaunchApplication(0 = this program, storage) (sdk+0x80420), so both are answered here.
   The storage (launch parameters for the new instance) is not passed on; the new instance starts as from the menu.
   Another program cannot start on the Mac and stops with its id. A Result in the SDK, which a restart never returns. */
static void relaunch_application(void) {
    fprintf(stderr, "[ssbu] applet: the game asks to start itself again\n");
    runtime_relaunch("RequestToRelaunchApplication");
}
static uint32_t launch_application(uint64_t application, uint64_t storage) {
    if (application && application != GAME_TITLE_ID) {
        fprintf(stderr, "[ssbu] applet: asked to launch application %016llx\n", (unsigned long long)application);
        runtime_fail("nn::applet::RequestToLaunchApplication for another program");
    }
    fprintf(stderr, "[ssbu] applet: the game asks to start itself again (launch storage %#llx not passed on)\n",
            (unsigned long long)storage);
    runtime_relaunch("RequestToLaunchApplication");
}
#else
#if defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
static void exit_section(void) {}
static void enable_recording(void) {}
static void oe_noop(void) {}
static void get_pseudo_device_id(uint8_t *uuid) {
    static const uint8_t k[16] = {0x78, 0x62, 0x6c, 0x00, 0x53, 0x57, 0x4e, 0x41, 0x54, 0x49, 0x56, 0x45, 0x31, 0x30, 0x30, 0x31};
    if (uuid) memcpy(uuid, k, 16);
}
static int get_region_code(void) {
    /* The region follows the game language (DM_LANG still decides first): Animal Crossing offers Chinese and Korean
       only in the Hong Kong / Taiwan / Korea region and falls back to English when the region is the Americas, so a
       fixed "en-US" here made a Mac set to Chinese start the game in English (seen on 3.0.3, 2026-11-17). */
    char lang[9] = {0}; const char *e = getenv("DM_LANG");
    if (!e || !*e) { uint64_t code = runtime_desired_language(); memcpy(lang, &code, 8); e = lang; }
    return !strncmp(e, "ja", 2) ? 0 : !strncmp(e, "ko", 2) || !strncmp(e, "zh", 2) ? 4 : !strcmp(e, "en-US") || !strcmp(e, "fr-CA") || !strcmp(e, "es-419") || !strcmp(e, "pt-BR") ? 1 : 2;
}
static uint64_t desired_language(void) { return runtime_desired_language(); }
static int get_op_mode(void) { return 1; }
static int get_perf_mode(void) { return 1; }
static int get_focus_state(void) { return 1; }

/* ---------- nn::web: the host has no browser applet ----------
   Layouts from the 1.3.0 sdk: ShowOfflineHtmlPageArg starts with a 0x2000-byte list (u16 count at +0, entries from +8,
   each u16 kind, u16 size, u32 0, then size bytes; the document path is kind 6, SetDocumentPath at sdk+0x3b5f10).
   OfflineHtmlPageReturnValue is 0x1010 bytes: exit reason at +0 (constructor stores 20, GetOfflineExitReason reads a
   32-bit value), last URL at +8 and its size at +0x1008. main's one caller (main+0x6cb5b4) treats a nonzero Result as
   failure and reads the last URL only for exit reason 3, so the page reports success, closed by the player (1). */
#define WEB_ARG_SIZE 0x2000u
#define WEB_DOCUMENT_PATH 6
#define WEB_EXIT_BACK_BUTTON 1
static unsigned show_offline_html_page(void *out, const void *arg) {
    const uint8_t *a = arg; const char *path = NULL; int path_len = 0;
    unsigned count = a ? (unsigned)(a[0] | a[1] << 8) : 0;
    for (size_t at = 8; count-- && at + 8 <= WEB_ARG_SIZE;) {
        unsigned kind = a[at] | a[at + 1] << 8, size = a[at + 2] | a[at + 3] << 8;
        if (at + 8 + size > WEB_ARG_SIZE) break;
        if (kind == WEB_DOCUMENT_PATH) { path = (const char *)a + at + 8; path_len = (int)strnlen(path, size); break; }
        at += 8 + size;
    }
    fprintf(stderr, "[totk] offline web page \"%.*s\" requested; no browser applet on the host, reported closed\n", path_len, path ? path : "");
    if (!out) runtime_fail("offline web page without a return value");
    uint8_t *r = out; memset(r, 0, 0x1010); uint64_t reason = WEB_EXIT_BACK_BUTTON; memcpy(r, &reason, sizeof reason);
    return 0;
}

#elif defined(GAME_KIRBY)
static void exit_section(void) {}
static void enable_recording(void) {}

/* ---------- nn::web: the host has no browser applet ----------
   Layouts from the 1.3.0 sdk: ShowOfflineHtmlPageArg starts with a 0x2000-byte list (u16 count at +0, entries from +8,
   each u16 kind, u16 size, u32 0, then size bytes; the document path is kind 6, SetDocumentPath at sdk+0x3b5f10).
   OfflineHtmlPageReturnValue is 0x1010 bytes: exit reason at +0 (constructor stores 20, GetOfflineExitReason reads a
   32-bit value), last URL at +8 and its size at +0x1008. main's one caller (main+0x6cb5b4) treats a nonzero Result as
   failure and reads the last URL only for exit reason 3, so the page reports success, closed by the player (1). */
#define WEB_ARG_SIZE 0x2000u
#define WEB_DOCUMENT_PATH 6
#define WEB_EXIT_BACK_BUTTON 1
static unsigned show_offline_html_page(void *out, const void *arg) {
    const uint8_t *a = arg; const char *path = NULL; int path_len = 0;
    unsigned count = a ? (unsigned)(a[0] | a[1] << 8) : 0;
    for (size_t at = 8; count-- && at + 8 <= WEB_ARG_SIZE;) {
        unsigned kind = a[at] | a[at + 1] << 8, size = a[at + 2] | a[at + 3] << 8;
        if (at + 8 + size > WEB_ARG_SIZE) break;
        if (kind == WEB_DOCUMENT_PATH) { path = (const char *)a + at + 8; path_len = (int)strnlen(path, size); break; }
        at += 8 + size;
    }
    fprintf(stderr, "[totk] offline web page \"%.*s\" requested; no browser applet on the host, reported closed\n", path_len, path ? path : "");
    if (!out) runtime_fail("offline web page without a return value");
    uint8_t *r = out; memset(r, 0, 0x1010); uint64_t reason = WEB_EXIT_BACK_BUTTON; memcpy(r, &reason, sizeof reason);
    return 0;
}

#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* ---------- nn::web: the host has no browser applet ----------
   Layouts from the 1.3.0 sdk: ShowOfflineHtmlPageArg starts with a 0x2000-byte list (u16 count at +0, entries from +8,
   each u16 kind, u16 size, u32 0, then size bytes; the document path is kind 6, SetDocumentPath at sdk+0x3b5f10).
   OfflineHtmlPageReturnValue is 0x1010 bytes: exit reason at +0 (constructor stores 20, GetOfflineExitReason reads a
   32-bit value), last URL at +8 and its size at +0x1008. main's one caller (main+0x6cb5b4) treats a nonzero Result as
   failure and reads the last URL only for exit reason 3, so the page reports success, closed by the player (1). */
#define WEB_ARG_SIZE 0x2000u
#define WEB_DOCUMENT_PATH 6
#define WEB_EXIT_BACK_BUTTON 1
static unsigned show_offline_html_page(void *out, const void *arg) {
    const uint8_t *a = arg; const char *path = NULL; int path_len = 0;
    unsigned count = a ? (unsigned)(a[0] | a[1] << 8) : 0;
    for (size_t at = 8; count-- && at + 8 <= WEB_ARG_SIZE;) {
        unsigned kind = a[at] | a[at + 1] << 8, size = a[at + 2] | a[at + 3] << 8;
        if (at + 8 + size > WEB_ARG_SIZE) break;
        if (kind == WEB_DOCUMENT_PATH) { path = (const char *)a + at + 8; path_len = (int)strnlen(path, size); break; }
        at += 8 + size;
    }
    fprintf(stderr, "[totk] offline web page \"%.*s\" requested; no browser applet on the host, reported closed\n", path_len, path ? path : "");
    if (!out) runtime_fail("offline web page without a return value");
    uint8_t *r = out; memset(r, 0, 0x1010); uint64_t reason = WEB_EXIT_BACK_BUTTON; memcpy(r, &reason, sizeof reason);
    return 0;
}

#else
#if defined(GAME_AOCX)
/* ---------- nn::web: the host has no browser applet ----------
   Layouts from the 1.3.0 sdk: ShowOfflineHtmlPageArg starts with a 0x2000-byte list (u16 count at +0, entries from +8,
   each u16 kind, u16 size, u32 0, then size bytes; the document path is kind 6, SetDocumentPath at sdk+0x3b5f10).
   OfflineHtmlPageReturnValue is 0x1010 bytes: exit reason at +0 (constructor stores 20, GetOfflineExitReason reads a
   32-bit value), last URL at +8 and its size at +0x1008. main's one caller (main+0x6cb5b4) treats a nonzero Result as
   failure and reads the last URL only for exit reason 3, so the page reports success, closed by the player (1). */
#define WEB_ARG_SIZE 0x2000u
#define WEB_DOCUMENT_PATH 6
#define WEB_EXIT_BACK_BUTTON 1
static unsigned show_offline_html_page(void *out, const void *arg) {
    const uint8_t *a = arg; const char *path = NULL; int path_len = 0;
    unsigned count = a ? (unsigned)(a[0] | a[1] << 8) : 0;
    for (size_t at = 8; count-- && at + 8 <= WEB_ARG_SIZE;) {
        unsigned kind = a[at] | a[at + 1] << 8, size = a[at + 2] | a[at + 3] << 8;
        if (at + 8 + size > WEB_ARG_SIZE) break;
        if (kind == WEB_DOCUMENT_PATH) { path = (const char *)a + at + 8; path_len = (int)strnlen(path, size); break; }
        at += 8 + size;
    }
    fprintf(stderr, "[totk] offline web page \"%.*s\" requested; no browser applet on the host, reported closed\n", path_len, path ? path : "");
    if (!out) runtime_fail("offline web page without a return value");
    uint8_t *r = out; memset(r, 0, 0x1010); uint64_t reason = WEB_EXIT_BACK_BUTTON; memcpy(r, &reason, sizeof reason);
    return 0;
}

/* Red Dead Redemption (SDK 15.3.2): the docked display's resolution, which the host keeps (the window scales the picture),
   so its change event is bound and never signalled. RestartProgram (the game asks for it after a change it cannot make
   live) is not done by the host: it stops with a message instead of looking frozen. */
static void default_display_resolution(int *w, int *h) { if (w) *w = 1920; if (h) *h = 1080; }
static void default_display_resolution_event(void *event) { if (!event) runtime_fail("display resolution event"); hle_bind_system_event(event, 0); }
static void restart_program(const void *argument, uint64_t size) { (void)argument; (void)size; runtime_fail("the game asked to restart (nn::oe::RestartProgram): start it again"); }

/* Age of Calamity (SDK 9.6.0) sets up the copyright overlay of the console's screenshots and recordings at boot
   (InitializeCopyrightFrameBuffer crashed in the SDK, which maps the buffer through the applet's display service). The host
   takes no screenshots of its own through the system: the overlay is accepted and never drawn. */
static void copyright_frame_buffer(void *buffer, uint64_t size) { (void)buffer; (void)size; }
static void copyright_image(const void *image, uint64_t size, int x, int y, int w, int h, int origin) {
    (void)image; (void)size; (void)origin;
    static int once; if (!once++) fprintf(stderr, "[totk] screenshot copyright image %dx%d at %d,%d: accepted, not drawn\n", w, h, x, y);
}
static void copyright_visibility(int visible) { (void)visible; }
/* nn::err::ShowError(ErrorCode): the error code form of the dialog above; ErrorCode {u32 category, u32 number} comes by
   value in x0 (category in the low half). */
static void show_error_code(uint64_t code) { fprintf(stderr, "[totk] game error dialog: %04u-%04u\n", (unsigned)(uint32_t)code, (unsigned)(code >> 32)); }

#elif defined(GAME_P5R) || defined(GAME_W3)
/* ---------- nn::web: the host has no browser applet ----------
   Layouts from the 1.3.0 sdk: ShowOfflineHtmlPageArg starts with a 0x2000-byte list (u16 count at +0, entries from +8,
   each u16 kind, u16 size, u32 0, then size bytes; the document path is kind 6, SetDocumentPath at sdk+0x3b5f10).
   OfflineHtmlPageReturnValue is 0x1010 bytes: exit reason at +0 (constructor stores 20, GetOfflineExitReason reads a
   32-bit value), last URL at +8 and its size at +0x1008. main's one caller (main+0x6cb5b4) treats a nonzero Result as
   failure and reads the last URL only for exit reason 3, so the page reports success, closed by the player (1). */
#define WEB_ARG_SIZE 0x2000u
#define WEB_DOCUMENT_PATH 6
#define WEB_EXIT_BACK_BUTTON 1
static unsigned show_offline_html_page(void *out, const void *arg) {
    const uint8_t *a = arg; const char *path = NULL; int path_len = 0;
    unsigned count = a ? (unsigned)(a[0] | a[1] << 8) : 0;
    for (size_t at = 8; count-- && at + 8 <= WEB_ARG_SIZE;) {
        unsigned kind = a[at] | a[at + 1] << 8, size = a[at + 2] | a[at + 3] << 8;
        if (at + 8 + size > WEB_ARG_SIZE) break;
        if (kind == WEB_DOCUMENT_PATH) { path = (const char *)a + at + 8; path_len = (int)strnlen(path, size); break; }
        at += 8 + size;
    }
    fprintf(stderr, "[totk] offline web page \"%.*s\" requested; no browser applet on the host, reported closed\n", path_len, path ? path : "");
    if (!out) runtime_fail("offline web page without a return value");
    uint8_t *r = out; memset(r, 0, 0x1010); uint64_t reason = WEB_EXIT_BACK_BUTTON; memcpy(r, &reason, sizeof reason);
    return 0;
}

/* Red Dead Redemption (SDK 15.3.2): the docked display's resolution, which the host keeps (the window scales the picture),
   so its change event is bound and never signalled. RestartProgram (the game asks for it after a change it cannot make
   live) is not done by the host: it stops with a message instead of looking frozen. */
static void default_display_resolution(int *w, int *h) { if (w) *w = 1920; if (h) *h = 1080; }
static void default_display_resolution_event(void *event) { if (!event) runtime_fail("display resolution event"); hle_bind_system_event(event, 0); }
static void restart_program(const void *argument, uint64_t size) { (void)argument; (void)size; runtime_fail("the game asked to restart (nn::oe::RestartProgram): start it again"); }

#endif
#endif
#endif
#endif
#endif
#endif
void *runtime_applet_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2oe28RequestToRelaunchApplicationEv", relaunch_application},
        {"_ZN2nn6applet26RequestToLaunchApplicationENS_3ncm13ApplicationIdENS0_13StorageHandleE", launch_application},
#else
#if defined(GAME_XCX)
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", runtime_exit_section_enter},
        {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", runtime_exit_section_leave},
#endif
#endif
#endif
        {"_ZN2nn6applet23GetPreviousProgramIndexEv", previous_program_index},
        {"_ZN2nn6applet23GetAppletResourceUserIdEv", applet_resource_user_id},
        {"_ZN2nn2am23GetAppletResourceUserIdEv", applet_resource_user_id},
        {"_ZN2nn2oe21TryPopLaunchParameterEPmPvm", try_pop_launch_parameter},
        {"_ZN2nn2oe24GetExpectedVolumeBalanceEPfS1_", get_balance}, {"_ZN2nn2oe24SetExpectedVolumeBalanceEff", set_balance},
        {"_ZN2nn2oe25GetProgramTotalActiveTimeEv", total_active_time}, {"_ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb", inactivity_extended},
        {"_ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb", inactivity_extended},
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv", inactivity_is_extended},
        {"_ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv", inactivity_extension_mode},
        {"_ZN2nn2oe33EnableAlbumImageTakenNotificationEv", album_notification}, {"_ZN2nn2oe34DisableAlbumImageTakenNotificationEv", album_notification},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
        {"_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv", inactivity_extended_get},
        {"_ZN2nn4pctl28IsFreeCommunicationAvailableEv", free_communication_available},
#endif
#endif
#endif
#endif
        {"_ZN2nn2oe17FinishStartupLogoEv", finish_startup_logo}, {"_ZN2nn2oe25TryPopNotificationMessageEPj", try_pop},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        {"_ZN2nn2oe22PopNotificationMessageEv", pop},
#elif defined(GAME_ORI)
        {"_ZN2nn2oe22PopNotificationMessageEv", pop},
        {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", pseudo_device_id},
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn2oe22PopNotificationMessageEv", pop},
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2oe22PopNotificationMessageEv", pop}, {"_ZN2nn2oe27GetNotificationMessageEventEv", notification_event},
#else
#if defined(GAME_XCX)
        {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", runtime_pseudo_device_id},
#endif
        {"_ZN2nn2oe22PopNotificationMessageEv", pop},
#if defined(GAME_DREAD)
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_request_section},
        {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_request_section},
#elif defined(GAME_EOW)
        {"_ZN2nn2oe27GetNotificationMessageEventEv", get_notification_event},
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_request_section},
        {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_request_section},
        {"_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv", is_inactivity_extended},
        {"_ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv", inactivity_extension_mode},
#elif defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
#if defined(GAME_AOCX)
        {"_ZN2nn2oe27GetDefaultDisplayResolutionEPiS1_", default_display_resolution},
        {"_ZN2nn2oe38GetDefaultDisplayResolutionChangeEventEPNS_2os11SystemEventE", default_display_resolution_event},
        {"_ZN2nn2oe14RestartProgramEPKvm", restart_program},
        {"_ZN2nn2oe30InitializeCopyrightFrameBufferEPvm", copyright_frame_buffer},
        {"_ZN2nn2oe17SetCopyrightImageEPKvmiiiiNS0_16WindowOriginModeE", copyright_image},
        {"_ZN2nn2oe22SetCopyrightVisibilityEb", copyright_visibility},
        {"_ZN2nn3err9ShowErrorENS0_9ErrorCodeE", show_error_code},
#elif defined(GAME_P5R) || defined(GAME_W3)
        {"_ZN2nn2oe27GetDefaultDisplayResolutionEPiS1_", default_display_resolution},
        {"_ZN2nn2oe38GetDefaultDisplayResolutionChangeEventEPNS_2os11SystemEventE", default_display_resolution_event},
        {"_ZN2nn2oe14RestartProgramEPKvm", restart_program},
#endif
#endif
#endif
#endif
#endif
#endif
        {"_ZN2nn5prepo10PlayReport4SaveEv", report_save}, {"_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE", report_save_uid},
        {"_ZN2nn5prepo28RequestImmediateTransmissionEv", immediate_transmission},
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
        {"_ZN2nn5prepo12AddSessionIdEPNS0_10PlayReportEPKc", add_session_id},
#endif
#endif
        {"_ZN2nn5prepo27AddInternetConnectionStatusEPNS0_10PlayReportEPKcS4_S4_", connection_status},
        {"_ZN2nn3nfp10InitializeEv", nfp_initialize}, {"_ZN2nn3nfp8FinalizeEv", nfp_finalize}, {"_ZN2nn3nfp8GetStateEv", nfp_get_state},
        {"_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii", nfp_list},
        {"_ZN2nn3nfp29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE", nfp_attach_availability},
        {"_ZN2nn3nfp14GetDeviceStateERKNS0_12DeviceHandleE", nfp_device_state},
        {"_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE", nfp_no_device},
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn3nfp7UnmountERKNS0_12DeviceHandleE", nfp_no_device},   // Super Mario Odyssey imports it (main+0x6cfa84); no device ever mounts
#endif
#endif
        {"_ZN2nn3nfp9GetNpadIdEPjRKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp14StartDetectionERKNS0_12DeviceHandleE", nfp_no_device}, {"_ZN2nn3nfp13StopDetectionERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfoERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp12GetModelInfoEPNS0_9ModelInfoERKNS0_12DeviceHandleE", nfp_no_device},
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_DREAD)
        /* Metroid Dread: the rest of its nfp calls (data, amiibo settings applets) also need a device. */
        {"_ZN2nn3nfp13GetCommonInfoEPNS0_10CommonInfoERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp13StartRestorerEPNS0_12DeviceHandleERKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE", nfp_no_device},
        {"_ZN2nn3nfp15GetRegisterInfoEPNS0_12RegisterInfoERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp18GetApplicationAreaEPvPmRKNS0_12DeviceHandleEm", nfp_no_device},
        {"_ZN2nn3nfp18SetApplicationAreaERKNS0_12DeviceHandleEPKvm", nfp_no_device},
        {"_ZN2nn3nfp19OpenApplicationAreaERKNS0_12DeviceHandleEj", nfp_no_device},
        {"_ZN2nn3nfp19StartGameDataEraserEPNS0_12DeviceHandleERKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE", nfp_no_device},
        {"_ZN2nn3nfp21CreateApplicationAreaERKNS0_12DeviceHandleERKNS0_25ApplicationAreaCreateInfoE", nfp_no_device},
        {"_ZN2nn3nfp29StartNicknameAndOwnerSettingsEPNS0_12DeviceHandleEPbPNS0_12RegisterInfoERKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE", nfp_no_device},
        {"_ZN2nn3nfp5FlushERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp7RestoreERKNS0_12DeviceHandleE", nfp_no_device},
        {"_ZN2nn3nfp7UnmountERKNS0_12DeviceHandleE", nfp_no_device},
#endif
#endif
#endif
        {"_ZN2nn3err9ShowErrorENS_6ResultE", show_error},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_section}, {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe15EnableRecordingEv", enable_recording},
        {"_ZN2nn3err40ShowUnacceptableAddOnContentVersionErrorEv", unacceptable_aoc_version},
        {"_ZN2nn2ec24ShowShopAddOnContentListENS_13ApplicationIdERKNS_7account10UserHandleE", show_aoc_shop},
#endif
#elif defined(GAME_ORI)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_section}, {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe15EnableRecordingEv", enable_recording},
        {"_ZN2nn3err40ShowUnacceptableAddOnContentVersionErrorEv", unacceptable_aoc_version},
        {"_ZN2nn2ec24ShowShopAddOnContentListENS_13ApplicationIdERKNS_7account10UserHandleE", show_aoc_shop},
#else
#if defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
        {"_ZN2nn3web19ShowOfflineHtmlPageEPNS0_26OfflineHtmlPageReturnValueERKNS0_22ShowOfflineHtmlPageArgE", show_offline_html_page},
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe15EnableRecordingEv", enable_recording},
        {"_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", get_pseudo_device_id},
        {"_ZN2nn2oe13GetRegionCodeEv", get_region_code},
        {"_ZN2nn2oe18GetDesiredLanguageEv", desired_language},
        {"_ZN2nn2oe16GetOperationModeEv", get_op_mode},
        {"_ZN2nn2oe18GetPerformanceModeEv", get_perf_mode},
        {"_ZN2nn2oe20GetCurrentFocusStateEv", get_focus_state},
        {"_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE", oe_noop},
        {"_ZN2nn2oe28SetResumeNotificationEnabledEb", oe_noop},
        {"_ZN2nn2oe42SetOperationModeChangedNotificationEnabledEb", oe_noop},
        {"_ZN2nn2oe44SetPerformanceModeChangedNotificationEnabledEb", oe_noop},
        {"_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi", oe_noop},
        {"_ZN2nn2oe10InitializeEv", oe_noop},
#elif defined(GAME_KIRBY)
        {"_ZN2nn3web19ShowOfflineHtmlPageEPNS0_26OfflineHtmlPageReturnValueERKNS0_22ShowOfflineHtmlPageArgE", show_offline_html_page},
        {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", exit_section},
        {"_ZN2nn2oe15EnableRecordingEv", enable_recording},
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        {"_ZN2nn3web19ShowOfflineHtmlPageEPNS0_26OfflineHtmlPageReturnValueERKNS0_22ShowOfflineHtmlPageArgE", show_offline_html_page},
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        {"_ZN2nn3web19ShowOfflineHtmlPageEPNS0_26OfflineHtmlPageReturnValueERKNS0_22ShowOfflineHtmlPageArgE", show_offline_html_page},
#endif
#endif
#endif
#endif
#endif
#endif
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
