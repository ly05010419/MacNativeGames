/* The console's own pages (library applets), and what a game tells the console about itself, in every game.

   The eShop, web pages, error messages, the amiibo settings and so on are programs of the console, which a game opens through
   nn::applet in the library that comes with its files. This Mac has none of them, and no game here opens nn::am, the
   interface that library asks for one (nn::oe is answered function by function). Until 2026-12-22 a page the runtime had no
   answer of its own for therefore read address 0 there: Mario Kart 8 Deluxe at its shop page (players' reports 460, 1178).

   Every page goes through nn::applet, so here nn::applet itself answers: a page opens, takes what the game sends it, and the
   player closes it at once with nothing chosen. The library turns that into its own "cancelled" (or into nothing, for an
   error message), as on a console. runtime_override() asks this file last, so an answer of a game's own comes first.

   A handle is a pointer to the host's object. tests/test_console_pages.py opens pages through this in every game. */
#include "runtime.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hle_signal_system_event(void *event);   /* threads.c */
void *runtime_account_defaults(const char *name);   /* account_defaults.c: asked after this file's own answers */

enum {
    CLOSED_BY_THE_PLAYER = 1,   /* LibraryAppletExitReason. After 0 the library reads what was chosen; 2 and 10 stop the game */
    OUT_OF_RANGE = 0x3c83,      /* nn::applet's own results for a storage */
    NOT_MAPPABLE = 0x3e83,
    ERROR_PAGE = 0x0e,          /* AppletId, read from the libraries' calls: the others are in page_name() */
    USER_PAGE = 0x10,
    NO_USER_CHOSEN = 0x27c,     /* nn::account's own result when the player closes that page */
    GAMESHARE_PAGE = 0x24,
    NOT_SHARED = 0x3d1f,        /* and nn::streamplay's for that one */
};

/* ---------- storages: the blocks of bytes a page is sent ---------- */
typedef struct { uint64_t size; uint8_t *bytes; int lent; uint8_t own[]; } storage_t;   /* lent: the bytes are the game's buffer */

static storage_t *new_storage(uint64_t own, void *lent, uint64_t size) {
    storage_t *s = own > SIZE_MAX - sizeof *s ? NULL : calloc(1, sizeof *s + own);
    if (!s) runtime_fail("no memory for what a console page is sent");
    s->size = size; s->lent = lent != NULL; s->bytes = lent ? lent : s->own;
    return s;
}
static uint32_t create_storage(storage_t **out, uint64_t size) { *out = new_storage(size, NULL, size); return 0; }
static uint32_t create_large_storage(storage_t **out, void *buffer, uint64_t size) { *out = new_storage(0, buffer, size); return 0; }
static uint64_t storage_size(const storage_t *s) { return s->size; }
static int inside(const storage_t *s, int64_t at, uint64_t size) { return at >= 0 && (uint64_t)at <= s->size && size <= s->size - (uint64_t)at; }
static uint32_t write_storage(storage_t *s, int64_t at, const void *from, uint64_t size) {
    if (!inside(s, at, size)) return OUT_OF_RANGE;
    if (size) memcpy(s->bytes + at, from, size);
    return 0;
}
static uint32_t read_storage(const storage_t *s, int64_t at, void *to, uint64_t size) {
    if (!inside(s, at, size)) return OUT_OF_RANGE;
    if (size) memcpy(to, s->bytes + at, size);
    return 0;
}
static uint32_t map_storage(void **bytes, uint64_t *size, storage_t *s) {
    if (!s->lent) return NOT_MAPPABLE;
    *bytes = s->bytes; *size = s->size;
    return 0;
}
/* The kernel handle of a mapped storage: here it has none, and none of the twelve libraries looked at asks. */
static uint32_t detach_storage(uint32_t *handle, uint64_t *size, const storage_t *s) { (void)handle; (void)size; (void)s; return NOT_MAPPABLE; }
static void release_storage(storage_t *s) { free(s); }

/* ---------- pages ---------- */
typedef struct page {
    struct page *next;   /* on the list of closed ones */
    uint32_t id, mode, sent;
    char about[0x180];   /* an error message: what it says */
    _Alignas(16) uint8_t over[0x100], said[0x100];   /* two nn::os::SystemEventType: the page is not running; it says something */
} page_t;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static page_t *closed;
static _Atomic unsigned opened;

static const char *page_name(uint32_t id) {
    switch (id) {
        case 0x0a: return "parental control"; case 0x0b: return "amiibo settings"; case 0x0c: return "controller";
        case 0x0d: return "save data"; case ERROR_PAGE: return "error message"; case 0x0f: return "internet connection";
        case USER_PAGE: return "user selection"; case 0x11: return "keyboard"; case 0x12: return "Mii"; case 0x13: return "web";
        case 0x14: return "eShop"; case 0x15: return "album"; case 0x17: return "offline web"; case 0x18: return "online lobby";
        case 0x1a: return "friends"; case GAMESHARE_PAGE: case 0x64: return "GameShare"; case 0x65: return "GameChat"; default: return "system";
    }
}

/* A closed page is kept for the next one together with its events: they are made by the game's own nn::os, and in some games
   the runtime never forgets an event it has bound (threads.c). */
static page_t *new_page(uint32_t id, uint32_t mode) {
    pthread_mutex_lock(&lock); page_t *p = closed; if (p) closed = p->next; pthread_mutex_unlock(&lock);
    if (!p) {
        if (!(p = calloc(1, sizeof *p))) runtime_fail("no memory for a console page");
        hle_bind_system_event(p->over, 0); hle_bind_system_event(p->said, 0);   /* runs the game's code: not under the lock */
    }
    p->id = id; p->mode = mode; p->sent = 0; p->about[0] = 0;
    return p;
}
static uint32_t create_page(page_t **out, uint32_t id, uint32_t mode) {
    page_t *p = *out = new_page(id, mode);
    hle_signal_system_event(p->over);   /* set whenever the page is not running, as the console's is */
    return 0;
}
static void close_page(page_t *p) { pthread_mutex_lock(&lock); p->next = closed; closed = p; pthread_mutex_unlock(&lock); }
static uint32_t start_page(page_t *p, void *argument) {
    (void)argument;
    unsigned n = ++opened;
    if (n <= 20 || n % 1000 == 0)
        fprintf(stderr, "[pages] %u: the game opens the console's %s page (%#x%s), which this Mac does not have: closed by the player\n",
                n, page_name(p->id), p->id, p->about);
    hle_signal_system_event(p->over);
    return 0;
}
static void start_page_and_let_go(page_t *p) { start_page(p, NULL); close_page(p); }
static uint32_t page_id(const page_t *p) { return p->id; }
static uint32_t page_mode(const page_t *p) { return p->mode; }
static void *over_event(page_t *p) { return p->over; }
static void *said_event(page_t *p) { return p->said; }
static uint32_t exit_reason(const page_t *p) { (void)p; return CLOSED_BY_THE_PLAYER; }
/* An error message, for the log: the second block nn::err sends. Byte 0 is its kind. 0 and 1 are the console's messages, with
   an error code (two numbers) at +8, or for kind 0 without the flag at +6 a result at +0x10; 2 is the game's own, with its
   number at +8 and its text from +0x14 (as Mario Kart 8 Deluxe's and Echoes of Wisdom's libraries write them). */
static void describe_error(page_t *p, const storage_t *s) {
    char b[0x100] = {0}; uint32_t code[3];
    memcpy(b, s->bytes, s->size < sizeof b ? s->size : sizeof b - 1); memcpy(code, b + 8, sizeof code);
    if (b[0] == 2) {
        char *text = b + 0x14; size_t n = strlen(text);
        if (n == sizeof b - 1 - 0x14) while (n && (text[--n] & 0xc0) == 0x80) {}   /* cut: not inside a letter */
        text[n] = 0;
        for (size_t i = 0; i < n; i++) if ((unsigned char)text[i] < ' ') text[i] = ' ';
        snprintf(p->about, sizeof p->about, ", the game's error %u: \"%s\"", code[0], text);
    } else if (b[0] == 1 || (!b[0] && b[6])) snprintf(p->about, sizeof p->about, ", error %04u-%04u", code[0], code[1]);
    else if (!b[0]) snprintf(p->about, sizeof p->about, ", error %04u-%04u", 2000 + (code[2] & 0x1ff), code[2] >> 9 & 0x1fff);
}
static void send(page_t *to, storage_t *s) {   /* what is sent is given up */
    if (to->id == ERROR_PAGE && to->sent++ == 1) describe_error(to, s);
    release_storage(s);
}
static int receive(storage_t **out, const page_t *from) { (void)out; (void)from; return 0; }

/* ---------- nn::account's own pages: adding a user, linking a Nintendo Account ---------- */
/* The library asks the account service before it opens one of them, and no game here has that service (account_defaults.c).
   Until 2026-12-22 that read address 0: Super Mario Bros. Wonder at "add a user" (players' reports 129 to 132, 754, 911). */
static uint32_t user_page(const char *what_for) {
    page_t *p = new_page(USER_PAGE, 0);
    snprintf(p->about, sizeof p->about, ", %s", what_for);
    start_page_and_let_go(p);
    return NO_USER_CHOSEN;
}
static uint32_t add_a_user(void) { return user_page("to add a user"); }
static uint32_t link_an_account(void) { return user_page("to link a Nintendo Account"); }
static uint32_t join_online(void) { return user_page("for Nintendo Switch Online"); }
static uint32_t let_a_user_play(void) { return user_page("to let this user play"); }

/* A named channel between a game and a page (one library's keyboard with speech): the other end is never there. */
static page_t *open_channel(const char *name) { (void)name; return new_page(0, 0); }

/* ---------- GameShare: a Switch 2 game's picture on other consoles (nn::streamplay, the service stpl:u) ---------- */
/* Here nobody is there to share with: the library is ready (Donkey Kong Bananza starts it at boot), no session is open and no
   guest is connected, so whatever a game asks about its guests is answered with none.

   A session is opened by the console's own page, which the player closes like the others: the library then answers NOT_SHARED
   and leaves the game's SessionInfo as it was. That is 4 bytes. Until 2026-12-22 the answer was a session, with 0x40 bytes of
   zeros written to it: over the registers and the return address the game had saved behind it, so Donkey Kong Bananza ended
   at its GameShare button (players' reports 888 and 890). The other answers come from seedds/nxnative (commit 8dd0c98a) and
   xFractals/pokopia-native, both MIT. */
static uint32_t share(void *session, const void *config) {
    (void)session; (void)config;
    start_page_and_let_go(new_page(GAMESHARE_PAGE, 0));
    return NOT_SHARED;
}
static uint32_t share_memory(int type, int mode, int guests) { (void)type; (void)mode; (void)guests; return 0x1000; }   /* one page, as the games were played with; 0 works too */
typedef struct { uint32_t state, result; } connection_t;   /* nn::streamplay::ConnectionState: games read both */
static void share_connection(connection_t *c) { *c = (connection_t){0, 0}; }   /* not connected, and nothing went wrong */
static _Alignas(16) uint8_t share_event[0x100];   /* an nn::os::SystemEventType, never set: the connection does not change */
static void *share_connection_changed(void) {
    static atomic_int bound;
    if (!atomic_exchange(&bound, 1)) hle_bind_system_event(share_event, 0);
    return share_event;
}
/* How a guest may hold a controller: kept for the game to read back. */
static _Atomic uint32_t share_styles, share_hold;
static void set_share_styles(uint32_t styles) { share_styles = styles; }
static uint32_t get_share_styles(void) { return share_styles; }
static void set_share_hold(uint32_t hold) { share_hold = hold; }
static uint32_t get_share_hold(void) { return share_hold; }
static uint32_t guest_account(uint64_t *id) { if (id) *id = 0; return 0; }
static uint32_t guest_name(char *name) { if (name) *name = 0; return 0; }
static void guest_rumble(uint64_t *info) { *info = 0; }

/* The console is asked for another program, or for this one again. The Mac app is one program, so the game ends with that
   reason instead of going on as if it had been replaced. None of the twelve games looked at does this. */
static _Noreturn void another_program(void) { runtime_fail("the game asked the console to start another program, or itself again (nn::applet)"); }

/* nn::err::ShowUnacceptableAddOnContentForUpgradeVersionError never comes back: the console shows its message again until the
   player leaves the game, and the games have no code after the call (their next function follows it). */
static _Noreturn void unusable_upgrade_pack(void) {
    runtime_fail("the game's Nintendo Switch 2 upgrade pack (System/AoCUpgradeVersion.txt in its add-on content) is missing or too old for this version "
                 "of the game: build the App again with the upgrade pack of the same version (the console's error 2162-0102)");
}

/* ---------- what a game tells the console about itself ---------- */
/* Its buttons, pictures, recordings, lights, sleep and crash reports: a Mac app has none of these to set. */
static uint32_t nothing(void) { return 0; }
/* The library's own answer when goggles may not be used, as in shared_font.c. */
static uint32_t no_goggles(void) { return 0xd08e; }
/* The time without input until the console sleeps, UserInactivityDetectionTimeExtensionMode: kept for the game to read back. */
static _Atomic int inactivity;
static void extend_inactivity(unsigned char on) { inactivity = on & 1; }
static void extend_inactivity_more(unsigned char on) { inactivity = (on & 1) * 2; }
static int inactivity_mode(void) { return inactivity; }
static unsigned char inactivity_is_extended(void) { return inactivity != 0; }

/* A guest's Joy-Con 2 mouse (Super Mario Bros. Wonder NS2 imports these): no guest, so no handle and no state. */
static uint32_t guest_mouse_states(int *count) { if (count) *count = 0; return 0; }
static uint32_t guest_mouse_types(uint32_t *types) { if (types) *types = 0; return 0; }

static const struct { const char *name; void *answer; } answers[] = {
    {"_ZN2nn6applet13CreateStorageEPNS0_13StorageHandleEm", create_storage},
    {"_ZN2nn6applet18CreateLargeStorageEPNS0_13StorageHandleEPvmb", create_large_storage},
    {"_ZN2nn6applet21CreateTransferStorageEPNS0_13StorageHandleEPvm", create_large_storage},
    {"_ZN2nn6applet14GetStorageSizeENS0_13StorageHandleE", storage_size},
    {"_ZN2nn6applet14WriteToStorageENS0_13StorageHandleElPKvm", write_storage},
    {"_ZN2nn6applet15ReadFromStorageENS0_13StorageHandleElPvm", read_storage},
    {"_ZN2nn6applet16MapHandleStorageEPPvPmNS0_13StorageHandleE", map_storage},
    {"_ZN2nn6applet18UnmapHandleStorageENS0_13StorageHandleE", nothing},
    {"_ZN2nn6applet19DetachHandleStorageEPjPmNS0_13StorageHandleE", detach_storage},
    {"_ZN2nn6applet14ReleaseStorageENS0_13StorageHandleE", release_storage},

    {"_ZN2nn6applet19CreateLibraryAppletEPNS0_19LibraryAppletHandleENS0_8AppletIdENS0_17LibraryAppletModeE", create_page},
    {"_ZN2nn6applet18StartLibraryAppletENS0_19LibraryAppletHandleEPv", start_page},
    {"_ZN2nn6applet29StartLibraryAppletImmediatelyENS0_19LibraryAppletHandleEPv", start_page},
    {"_ZN2nn6applet33StartGlobalLibraryAppletAndDetachENS0_19LibraryAppletHandleE", start_page_and_let_go},
    {"_ZN2nn6applet17JoinLibraryAppletENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet21JoinLibraryAppletImplENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet18CloseLibraryAppletENS0_19LibraryAppletHandleE", close_page},
    {"_ZN2nn6applet18GetLibraryAppletIdENS0_19LibraryAppletHandleE", page_id},
    {"_ZN2nn6applet20GetLibraryAppletModeENS0_19LibraryAppletHandleE", page_mode},
    {"_ZN2nn6applet25GetLibraryAppletExitEventENS0_19LibraryAppletHandleE", over_event},
    {"_ZN2nn6applet26GetLibraryAppletExitReasonENS0_19LibraryAppletHandleE", exit_reason},
    {"_ZN2nn6applet30GetIndirectLayerConsumerHandleENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet15PushToInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE", send},
    {"_ZN2nn6applet26PushToInteractiveInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE", send},
    {"_ZN2nn6applet20TryPopFromOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHandleE", receive},
    {"_ZN2nn6applet31TryPopFromInteractiveOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHandleE", receive},
    {"_ZN2nn6applet36GetPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE", said_event},
    {"_ZN2nn6applet37WaitPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE", nothing},   /* false: it is over */
    {"_ZN2nn6applet24RequestExitLibraryAppletENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet31RequestExitLibraryAppletAndWaitENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet42RequestExitLibraryAppletAndWaitOrTerminateENS0_19LibraryAppletHandleENS_8TimeSpanE", nothing},
    {"_ZN2nn6applet35RequestExitLibraryAppletOrTerminateEPNS_2am7service15IAppletAccessorENS_8TimeSpanE", nothing},
    {"_ZN2nn6applet44RequestExitChildLibraryAppletOfLibraryAppletENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet55RequestExitChildLibraryAppletOfLibraryAppletOrTerminateENS0_19LibraryAppletHandleENS_8TimeSpanE", nothing},
    {"_ZN2nn6applet33RequestLibraryAppletGetForegroundENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet35PresetLibraryAppletGpuTimeSliceZeroENS0_19LibraryAppletHandleE", nothing},
    {"_ZN2nn6applet41SetOutOfFocusApplicationSuspendingEnabledENS0_19LibraryAppletHandleEb", nothing},
    {"_ZN2nn6applet25SetStreamPlayShareEnabledENS0_19LibraryAppletHandleEbb", nothing},
    /* two whose library functions first ask a service this Mac does not have: how to wear the straps, and lost add-on content */
    {"_ZN2nn3hid24ShowControllerStrapGuideEv", nothing}, {"_ZN2nn3hid24ShowControllerStrapGuideERKNS0_13StrapGuideArgE", nothing},
    {"_ZN2nn3aoc25ShowAddOnContentLostErrorEPKii", nothing},

    /* what the console and a game send each other: it takes everything and sends nothing, launch parameters included */
    {"_ZN2nn6applet26PushToSystemGeneralChannelENS0_13StorageHandleE", release_storage},
    {"_ZN2nn6applet24PushToAppletBoundChannelENS0_13StorageHandleE", release_storage},
    {"_ZN2nn6applet28TryPopFromAppletBoundChannelEPNS0_13StorageHandleE", nothing},
    {"_ZN2nn6applet37TryPopFromApplicationParameterChannelEPNS0_13StorageHandleENS0_19LaunchParameterKindE", nothing},
    {"_ZN2nn6applet23OpenNamedChannelAsChildEPKc", open_channel}, {"_ZN2nn6applet24OpenNamedChannelAsParentEPKc", open_channel},
    {"_ZN2nn6applet15GetChannelEventENS0_13ChannelHandleE", said_event},
    {"_ZN2nn6applet13PushToChannelENS0_13ChannelHandleENS0_13StorageHandleE", send},
    {"_ZN2nn6applet17TryPopFromChannelEPNS0_13StorageHandleENS0_13ChannelHandleE", receive},
    {"_ZN2nn6applet12CloseChannelENS0_13ChannelHandleE", close_page},

    {"_ZN2nn10streamplay21GetRequiredMemorySizeENS0_14StreamPlayTypeENS0_13StreamingModeEi", share_memory},
    {"_ZN2nn10streamplay20GetGuestNmouseStatesEPiPNS0_16GuestNmouseStateEiRKNS0_17GuestNmouseHandleE", guest_mouse_states},
    {"_ZN2nn10streamplay21GetGuestNmouseTypeSetEPNS_4util10BitFlagSetILi32ENS0_15GuestNmouseTypeEEERKNS0_17GuestNmouseHandleE", guest_mouse_types},
    {"_ZN2nn10streamplay21GetGuestNmouseHandlesEPNS0_17GuestNmouseHandleEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay20GuestVibrationTargetC1Ev", nothing},
    {"_ZN2nn10streamplay20GuestVibrationTarget29SetGuestVibrationDeviceHandleERKNS0_26GuestVibrationDeviceHandleE", nothing},
    {"_ZN2nn10streamplay20GuestVibrationTarget31UnsetGuestVibrationDeviceHandleEv", nothing},
    {"_ZN2nn10streamplay23SendGuestVibrationValueERKNS0_26GuestVibrationDeviceHandleERKNS_3hid14VibrationValueE", nothing},
    {"_ZN2nn10streamplay27SetGuestNmousePointerRangesEii", nothing},
    {"_ZN2nn10streamplay31SetGuestMergedNmouseSourceTypesENS_4util10BitFlagSetILi32ENS0_15GuestNmouseTypeEEE", nothing},
    {"_ZN2nn10streamplay37SetGuestNmouseButtonConfigJoyLeftJcmsERKNS_3hid29NmouseButtonConfigJoyLeftJcmsE", nothing},
    {"_ZN2nn10streamplay38SetGuestNmouseButtonConfigJoyRightJcmsERKNS_3hid30NmouseButtonConfigJoyRightJcmsE", nothing},
    {"_ZN2nn10streamplay10InitializeENS0_14StreamPlayTypeENS0_13StreamingModeEPvm", nothing}, {"_ZN2nn10streamplay8FinalizeEv", nothing},
    {"_ZN2nn10streamplay31OpenSessionWithMatchmakeSupportEPNS0_11SessionInfoERKNS0_15MatchmakeConfigE", share},
    {"_ZN2nn10streamplay12CloseSessionEv", nothing}, {"_ZN2nn10streamplay14StartStreamingEv", nothing},
    {"_ZN2nn10streamplay18GetConnectionStateEPNS0_15ConnectionStateE", share_connection},
    {"_ZN2nn10streamplay30GetConnectionStateChangedEventEv", share_connection_changed},
    {"_ZN2nn10streamplay24CreateIndividualDisplaysEi", nothing}, {"_ZN2nn10streamplay21GetNativeWindowHandleENS0_7GuestIdE", nothing},
    {"_ZN2nn10streamplay21WriteGuestAudioStreamENS0_7GuestIdEPKvi", nothing},
    {"_ZN2nn10streamplay13GetGuestNsaIdEPNS_7account23NetworkServiceAccountIdENS0_7GuestIdE", guest_account},
    {"_ZN2nn10streamplay16GetGuestNicknameEPNS_7account8NicknameENS0_7GuestIdE", guest_name},
    {"_ZN2nn10streamplay29SetSupportedGuestNpadStyleSetENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", set_share_styles},
    {"_ZN2nn10streamplay29GetSupportedGuestNpadStyleSetEv", get_share_styles},
    {"_ZN2nn10streamplay23SetGuestNpadJoyHoldTypeENS_3hid15NpadJoyHoldTypeE", set_share_hold},
    {"_ZN2nn10streamplay23GetGuestNpadJoyHoldTypeEv", get_share_hold},
    {"_ZN2nn10streamplay25SetSupportedHidFeatureSetENS_4util10BitFlagSetILi32ENS0_13HidFeatureTagEEE", nothing},
    {"_ZN2nn10streamplay19GetGuestPadStyleSetERKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadFullKeyStateEEEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadHandheldStateEEEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyDualStateEEEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadJoyRightStateEEEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyLeftStateEEEiRKNS0_10GuestPadIdE", nothing},
    {"_ZN2nn10streamplay28GetGuestSixAxisSensorHandlesEPNS0_24GuestSixAxisSensorHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", nothing},
    {"_ZN2nn10streamplay27GetGuestSixAxisSensorStatesEPNS0_23GuestSixAxisSensorStateEiRKNS0_24GuestSixAxisSensorHandleE", nothing},
    {"_ZN2nn10streamplay30GetGuestVibrationDeviceHandlesEPNS0_26GuestVibrationDeviceHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE", nothing},
    {"_ZN2nn10streamplay27GetGuestVibrationDeviceInfoEPNS_3hid19VibrationDeviceInfoERKNS0_26GuestVibrationDeviceHandleE", guest_rumble},
    {"_ZN2nn10streamplay18GetGuestJcmsHandleERKNS0_10GuestPadIdERKNS_3hid8JcmsTypeE", nothing},
    {"_ZN2nn10streamplay18GetGuestJcmsStatesEPNS0_14GuestJcmsStateEiRKNS0_15GuestJcmsHandleE", nothing},

    {"_ZN2nn6applet14RestartProgramENS0_13StorageHandleE", another_program}, {"_ZN2nn6applet14ExecuteProgramEhNS0_13StorageHandleE", another_program},
    {"_ZN2nn6applet28RequestToRelaunchApplicationENS0_13StorageHandleE", another_program},
    {"_ZN2nn6applet26RequestToLaunchApplicationENS_3ncm13ApplicationIdENS0_13StorageHandleE", another_program},
    {"_ZN2nn6applet34RequestToLaunchApplicationForQuestENS_3ncm13ApplicationIdENS0_13StorageHandleEPKNS0_28ApplicationAttributeForQuestE", another_program},
    {"_ZN2nn6applet41JumpToSubApplicationProgramForDevelopmentENS_3ncm13ApplicationIdENS0_13StorageHandleE", another_program},
    {"_ZN2nn6applet17JumpLibraryAppletENS0_19LibraryAppletHandleE", another_program},

    {"_ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb", extend_inactivity},
    {"_ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb", extend_inactivity_more},
    {"_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv", inactivity_is_extended},
    {"_ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv", inactivity_mode},
    {"_ZN2nn2oe31EnterExitRequestHandlingSectionEv", nothing}, {"_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", nothing},
    {"_ZN2nn2oe15EnableRecordingEv", nothing}, {"_ZN2nn2oe16DisableRecordingEv", nothing},
    {"_ZN2nn2oe13MuteRecordingEv", nothing}, {"_ZN2nn2oe15UnmuteRecordingEv", nothing},
    {"_ZN2nn2oe16EnableScreenShotEv", nothing}, {"_ZN2nn2oe17DisableScreenShotEv", nothing},
    {"_ZN2nn2oe33EnableAlbumImageTakenNotificationEv", nothing}, {"_ZN2nn2oe34DisableAlbumImageTakenNotificationEv", nothing},
    {"_ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE", nothing},
    {"_ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE", nothing},
    {"_ZN2nn2oe30InitializeCopyrightFrameBufferEPvm", nothing}, {"_ZN2nn2oe22SetCopyrightVisibilityEb", nothing},
    {"_ZN2nn2oe17SetCopyrightImageEPKvmiiiiNS0_16WindowOriginModeE", nothing},
    {"_ZN2nn2oe17EnableCrashReportEv", nothing}, {"_ZN2nn2oe18DisableCrashReportEv", nothing},
    {"_ZN2nn2oe23BeginBlockingHomeButtonEv", nothing}, {"_ZN2nn2oe21EndBlockingHomeButtonEv", nothing},
    {"_ZN2nn2oe35BeginBlockingHomeButtonShortPressedEv", nothing}, {"_ZN2nn2oe35BeginBlockingHomeButtonShortPressedENS_8TimeSpanE", nothing},
    {"_ZN2nn2oe33EndBlockingHomeButtonShortPressedEv", nothing},
    {"_ZN2nn2oe38BeginHandlingCaptureButtonShortPressedEv", nothing}, {"_ZN2nn2oe36EndHandlingCaptureButtonShortPressedEv", nothing},
    {"_ZN2nn2oe25BeginMediaPlaybackSectionEv", nothing}, {"_ZN2nn2oe23EndMediaPlaybackSectionEv", nothing},
    {"_ZN2nn2oe29BeginAutoSleepDisabledSectionEv", nothing}, {"_ZN2nn2oe27EndAutoSleepDisabledSectionEv", nothing},
    {"_ZN2nn2oe33SuppressDisablingSleepTemporarilyENS_8TimeSpanE", nothing}, {"_ZN2nn2oe18ReportUserIsActiveEv", nothing},
    {"_ZN2nn2oe20SwitchLcdBacklightOnEv", nothing}, {"_ZN2nn2oe21SwitchLcdBacklightOffEv", nothing},
    {"_ZN2nn2oe27SetTvPowerStateMatchingModeENS0_24TvPowerStateMatchingModeE", nothing},
    {"_ZN2nn2oe23SetWirelessPriorityModeENS0_20WirelessPriorityModeE", nothing},
    {"_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeE", nothing},
    {"_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeES2_", nothing},
    {"_ZN2nn3err21ReportMultimediaErrorENS_6ResultERKN5movie25MultimediaTelemetryReportE", nothing},
    {"_ZN2nn3err50ShowUnacceptableAddOnContentForUpgradeVersionErrorEv", unusable_upgrade_pack},
    {"_ZN2nn2pl11BeginVrModeEv", no_goggles}, {"_ZN2nn2pl9EndVrModeEv", nothing}, {"_ZN2nn2pl8IsVrModeEv", nothing},

    {"_ZN2nn7account15ShowUserCreatorEv", add_a_user},
    {"_ZN2nn7account29ShowUserQualificationPromoterERKNS0_3UidE", let_a_user_play},
    {"_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE", link_an_account},
    {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_3UidE", join_online},
    {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_3UidERKNS_3err9ErrorCodeE", join_online},
    {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleE", join_online},
    {"_ZN2nn7account40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleERKNS_3err9ErrorCodeE", join_online},
};

void *runtime_page_override(const char *name) {
    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) if (!strcmp(name, answers[i].name)) return answers[i].answer;
    return runtime_account_defaults(name);
}
