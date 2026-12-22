/* Opens the console's pages the way the library in the games' files does (nn::err, nn::web, nn::swkbd, nn::ec), through the
   answers of a game's real runtime_override(). Built once for every game by tests/test_console_pages.py; its arguments are
   names to look up. Prints "unanswered: <name>" and "wrong: <what>", and at the end how many checks it made. */
#include <malloc/malloc.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *runtime_override(const char *);
void *runtime_page_override(const char *);   /* console_pages.c alone */

typedef uint64_t handle;   /* a page, a storage or a channel: the library passes each by value */
enum { ERROR_PAGE = 0x0e, KEYBOARD_PAGE = 0x11, WEB_PAGE = 0x13, CLOSED_BY_THE_PLAYER = 1, OUT_OF_RANGE = 0x3c83, NOT_MAPPABLE = 0x3e83 };

static int wrong; static unsigned checks;
static void check(const char *what, int ok) { checks++; if (!ok) { wrong++; printf("wrong: %s\n", what); } }
static void *answer(const char *name) {
    void *f = runtime_override(name);
    if (!f) { printf("unanswered: %s\n", name); fflush(stdout); exit(3); }
    return f;
}

/* The runtime's events, counted: made with the game's own nn::os in a game. */
static struct event { void *at; int autoclear, made, set; } events[64]; static int n_events;
static pthread_mutex_t events_lock = PTHREAD_MUTEX_INITIALIZER;
static struct event *event_at(void *at) { for (int i = 0; i < n_events; i++) if (events[i].at == at) return &events[i]; return NULL; }
void hle_bind_system_event(void *at, int autoclear) {
    pthread_mutex_lock(&events_lock);
    struct event *e = event_at(at);
    if (!e && n_events < 64) { e = &events[n_events++]; e->at = at; }
    if (e) { e->made++; e->autoclear = autoclear; }
    pthread_mutex_unlock(&events_lock);
}
void hle_signal_system_event(void *at) {
    pthread_mutex_lock(&events_lock); struct event *e = event_at(at); if (e) e->set++; pthread_mutex_unlock(&events_lock);
}
static struct event *made(void *at) {
    pthread_mutex_lock(&events_lock); struct event *e = event_at(at); pthread_mutex_unlock(&events_lock);
    return e && e->made == 1 && !e->autoclear ? e : NULL;
}

/* A game that ends: with its reason. */
static jmp_buf ended; static char reason[200];
_Noreturn void runtime_fail(const char *message) { snprintf(reason, sizeof reason, "%s", message); longjmp(ended, 1); }
_Noreturn void runtime_relaunch(const char *why) { snprintf(reason, sizeof reason, "asked to start again: %s", why); longjmp(ended, 1); }

static struct {
    unsigned (*create)(handle *, unsigned, unsigned), (*start)(handle, void *), (*start_now)(handle, void *);
    void (*join)(handle), (*close)(handle), (*push)(handle, handle), (*push_interactive)(handle, handle);
    unsigned (*reason)(handle), (*id)(handle), (*mode)(handle);
    void *(*exit_event)(handle), *(*answer_event)(handle);
    int (*pop)(handle *, handle), (*pop_interactive)(handle *, handle), (*wait_interactive)(handle);
    uint64_t (*picture)(handle);
} page;
static struct {
    unsigned (*create)(handle *, uint64_t), (*large)(handle *, void *, uint64_t, int), (*transfer)(handle *, void *, uint64_t);
    unsigned (*write)(handle, int64_t, const void *, uint64_t), (*read)(handle, int64_t, void *, uint64_t);
    unsigned (*map)(void **, uint64_t *, handle), (*detach)(unsigned *, uint64_t *, handle);
    uint64_t (*size)(handle); void (*unmap)(handle), (*release)(handle);
} storage;
#define A(rest) answer("_ZN2nn6applet" rest)
#define PAGE "ENS0_19LibraryAppletHandleE"
static void look_up(void) {
    page.create = A("19CreateLibraryAppletEPNS0_19LibraryAppletHandleENS0_8AppletIdENS0_17LibraryAppletModeE");
    page.start = A("18StartLibraryApplet" PAGE "Pv"); page.start_now = A("29StartLibraryAppletImmediately" PAGE "Pv");
    page.join = A("17JoinLibraryApplet" PAGE); page.close = A("18CloseLibraryApplet" PAGE);
    page.push = A("15PushToInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE");
    page.push_interactive = A("26PushToInteractiveInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE");
    page.reason = A("26GetLibraryAppletExitReason" PAGE); page.id = A("18GetLibraryAppletId" PAGE); page.mode = A("20GetLibraryAppletMode" PAGE);
    page.exit_event = A("25GetLibraryAppletExitEvent" PAGE); page.answer_event = A("36GetPopFromInteractiveOutChannelEvent" PAGE);
    page.pop = A("20TryPopFromOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHandleE");
    page.pop_interactive = A("31TryPopFromInteractiveOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHandleE");
    page.wait_interactive = A("37WaitPopFromInteractiveOutChannelEvent" PAGE);
    page.picture = A("30GetIndirectLayerConsumerHandle" PAGE);
    storage.create = A("13CreateStorageEPNS0_13StorageHandleEm"); storage.large = A("18CreateLargeStorageEPNS0_13StorageHandleEPvmb");
    storage.transfer = A("21CreateTransferStorageEPNS0_13StorageHandleEPvm"); storage.size = A("14GetStorageSizeENS0_13StorageHandleE");
    storage.write = A("14WriteToStorageENS0_13StorageHandleElPKvm"); storage.read = A("15ReadFromStorageENS0_13StorageHandleElPvm");
    storage.map = A("16MapHandleStorageEPPvPmNS0_13StorageHandleE"); storage.unmap = A("18UnmapHandleStorageENS0_13StorageHandleE");
    storage.detach = A("19DetachHandleStorageEPjPmNS0_13StorageHandleE"); storage.release = A("14ReleaseStorageENS0_13StorageHandleE");
}

/* A storage holds what was written to it and nothing past its end. */
static void storages(void) {
    static char buffer[0x3000]; char data[8] = "abcdefg", back[32]; memset(back, 0x55, sizeof back);
    handle s = 0; void *at = NULL; uint64_t size = 0; unsigned native = 0;
    check("a storage is made", storage.create(&s, 32) == 0 && s && storage.size(s) == 32);
    check("a new storage is zero", storage.read(s, 0, back, 32) == 0 && !back[0] && !memcmp(back, back + 1, 31));
    check("a storage is written", storage.write(s, 24, data, 8) == 0 && storage.read(s, 0, back, 32) == 0 && !back[23] && !memcmp(back + 24, data, 8));
    check("writing past the end", storage.write(s, 25, data, 8) == OUT_OF_RANGE && storage.write(s, 33, data, 0) == OUT_OF_RANGE);
    check("writing before the start", storage.write(s, -1, data, 1) == OUT_OF_RANGE);
    check("a size that wraps around", storage.write(s, 8, data, UINT64_MAX - 4) == OUT_OF_RANGE && storage.read(s, 8, back, UINT64_MAX - 4) == OUT_OF_RANGE);
    check("nothing written by those", storage.read(s, 0, back, 32) == 0 && !back[0] && !memcmp(back + 24, data, 8));
    check("a plain storage has no memory to map", storage.map(&at, &size, s) == NOT_MAPPABLE && !at && !size && storage.detach(&native, &size, s) == NOT_MAPPABLE);
    storage.release(s);
    for (int transfer = 0; transfer < 2; transfer++) {   /* on the game's buffer */
        memset(buffer, 7, sizeof buffer); at = NULL; size = 0;
        check("a storage on the game's buffer", (transfer ? storage.transfer(&s, buffer, sizeof buffer) : storage.large(&s, buffer, sizeof buffer, 1)) == 0);
        check("it is that buffer", storage.map(&at, &size, s) == 0 && at == buffer && size == sizeof buffer && storage.size(s) == sizeof buffer && buffer[0x2fff] == 7);
        check("and is written there", storage.write(s, 0x2ff8, data, 8) == 0 && !memcmp(buffer + 0x2ff8, data, 8));
        storage.unmap(s); storage.release(s);
        check("which stays the game's", buffer[0] == 7 && !memcmp(buffer + 0x2ff8, data, 8));
    }
}

/* One page from nn::la::CommonArgumentsWriter to CloseLibraryApplet: nothing comes back from it, and the player closed it. */
static void open_a_page(unsigned id, unsigned mode, int now, int say) {
    static char work[0x2000]; handle h = 0, s = 0, untouched = 0x1234; char bytes[32] = {0};
    int ok = page.create(&h, id, mode) == 0 && h && page.id(h) == id && page.mode(h) == mode;
    if (say) check("a page is made", ok);
    struct event *over = made(page.exit_event(h)), *said = made(page.answer_event(h));
    if (say) check("its two events are made", over && said && over != said);
    if (say) check("it does not run before it starts", over && over->set);
    ok = storage.create(&s, 0x20) == 0 && storage.write(s, 0, bytes, sizeof bytes) == 0; page.push(h, s);
    ok = ok && storage.large(&s, work, sizeof work, 0) == 0; page.push(h, s);
    int before = over ? over->set : 0;
    ok = ok && (now ? page.start_now : page.start)(h, NULL) == 0;
    if (say) check("it starts", ok);
    if (say) check("and is over at once", over && over->set > before);
    ok = storage.create(&s, 8) == 0; page.push_interactive(h, s); s = untouched;
    if (say) check("it takes what the game says", ok);
    if (say) check("it says nothing", !page.wait_interactive(h) && !page.pop_interactive(&s, h) && s == untouched && said && !said->set);
    page.join(h);
    if (say) check("closed by the player", page.reason(h) == CLOSED_BY_THE_PLAYER);
    if (say) check("with nothing chosen", !page.pop(&s, h) && s == untouched);
    if (say) check("no picture of it", page.picture(h) == 0);
    page.close(h);
}

/* The error message page's second block, as nn::err writes it: the log says which error the game wanted to show. */
static void an_error(const char *what, const void *bytes, uint64_t size) {
    handle h = 0, s = 0; page.create(&h, ERROR_PAGE, 0);
    storage.create(&s, 0x20); page.push(h, s);
    storage.create(&s, size); storage.write(s, 0, bytes, size); page.push(h, s);
    check(what, page.start(h, NULL) == 0); page.close(h);
}
static void errors(void) {
    static const uint8_t code[0x20] = {0, 1, 1, 0, 0, 0, 1, 0, 0x78, 8, 0, 0, 2, 0, 0, 0}, result[0x14] = {0, 1, [0x10] = 2, 2}, system[0x40] = {1, 1, 0, 0, 1, 0, 0, 0, 0x79, 8, 0, 0, 3};
    static uint8_t own[0x1014] = {2, [8] = 7, [0x0c] = 'e', 'n'}, long_own[0x1014] = {2, [8] = 8};
    memcpy(own + 0x14, "The data\ncannot be read.", 24);
    for (int i = 0; i + 3 < 0x700; i += 3) memcpy(long_own + 0x14 + i, "\xe5\x90\x8d", 3);
    an_error("an error code", code, sizeof code); an_error("a result", result, sizeof result); an_error("a system error", system, sizeof system);
    an_error("the game's own error", own, sizeof own); an_error("a long one", long_own, sizeof long_own);
    an_error("an empty one", code, 0); an_error("a cut one", own, 9);
}

static void two_pages(void) {
    handle a = 0, b = 0;
    check("two pages at once", page.create(&a, WEB_PAGE, 0) == 0 && page.create(&b, KEYBOARD_PAGE, 3) == 0 && a != b);
    check("each with its own number", page.id(a) == WEB_PAGE && page.id(b) == KEYBOARD_PAGE && page.mode(a) == 0 && page.mode(b) == 3);
    check("and its own events", page.exit_event(a) != page.exit_event(b) && page.answer_event(a) != page.answer_event(b));
    check("not running yet: the event of its end is set", made(page.exit_event(a)) && made(page.exit_event(a))->set > 0);
    page.close(a); page.close(b);
}

static void *many_pages(void *number) {
    for (unsigned i = 0; i < 400; i++) {
        handle h = 0; unsigned id = 0x20 + (unsigned)(uintptr_t)number;
        if (page.create(&h, id, i & 3) || page.id(h) != id || page.mode(h) != (i & 3) || !made(page.exit_event(h))) return "wrong";
        page.start(h, NULL);
        if (page.id(h) != id) return "wrong";
        page.close(h);
    }
    return NULL;
}

static unsigned blocks(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.blocks_in_use; }

/* What a page leaves behind: no memory, and no more events than were in use at once (a runtime has room for 512). */
static void a_thousand_pages(void) {
    void (*to_system)(handle) = A("26PushToSystemGeneralChannelENS0_13StorageHandleE"), (*to_applet)(handle) = A("24PushToAppletBoundChannelENS0_13StorageHandleE");
    unsigned before = blocks(); int had = n_events;
    for (int i = 0; i < 1000; i++) {
        handle s; open_a_page(i & 1 ? ERROR_PAGE : WEB_PAGE, 0, i & 2, 0);
        storage.create(&s, 64); to_system(s); storage.create(&s, 64); to_applet(s);
    }
    check("a thousand pages leave no memory behind", blocks() <= before + 16);
    check("nor events", n_events == had);
    pthread_t threads[8]; void *said; int bad = 0;
    for (uintptr_t i = 0; i < 8; i++) pthread_create(&threads[i], NULL, many_pages, (void *)i);
    for (int i = 0; i < 8; i++) { pthread_join(threads[i], &said); bad += said != NULL; }
    check("eight threads with a page each", !bad && n_events <= 32);
}

static void channels(void) {
    handle s = 0x1234; int (*bound)(handle *) = A("28TryPopFromAppletBoundChannelEPNS0_13StorageHandleE");
    int (*parameter)(handle *, unsigned) = A("37TryPopFromApplicationParameterChannelEPNS0_13StorageHandleENS0_19LaunchParameterKindE");
    check("the system sends nothing", !bound(&s) && !parameter(&s, 1) && !parameter(&s, 2) && s == 0x1234);
    handle (*child)(const char *) = A("23OpenNamedChannelAsChildEPKc"), (*parent)(const char *) = A("24OpenNamedChannelAsParentEPKc");
    void *(*event)(handle) = A("15GetChannelEventENS0_13ChannelHandleE"); void (*send)(handle, handle) = A("13PushToChannelENS0_13ChannelHandleENS0_13StorageHandleE");
    int (*receive)(handle *, handle) = A("17TryPopFromChannelEPNS0_13StorageHandleENS0_13ChannelHandleE"); void (*close)(handle) = A("12CloseChannelENS0_13ChannelHandleE");
    handle c = child("one"), p = parent("two"); struct event *e = made(event(c));
    check("a named channel", c && p && c != p && e && event(c) != event(p));
    storage.create(&s, 8); send(c, s); s = 0x1234;
    check("on which nobody answers", !receive(&s, c) && s == 0x1234 && e && !e->set);
    close(c); close(p);
}

/* What the library may ask of a page, whatever it is: each returns. */
static void requests(void) {
    static const char *const names[] = {"24RequestExitLibraryApplet" PAGE, "31RequestExitLibraryAppletAndWait" PAGE, "42RequestExitLibraryAppletAndWaitOrTerminateENS0_19LibraryAppletHandleENS_8TimeSpanE",
        "44RequestExitChildLibraryAppletOfLibraryApplet" PAGE, "55RequestExitChildLibraryAppletOfLibraryAppletOrTerminateENS0_19LibraryAppletHandleENS_8TimeSpanE",
        "33RequestLibraryAppletGetForeground" PAGE, "35PresetLibraryAppletGpuTimeSliceZero" PAGE, "41SetOutOfFocusApplicationSuspendingEnabled" PAGE "b", "25SetStreamPlayShareEnabled" PAGE "bb",
        "21JoinLibraryAppletImpl" PAGE};
    handle h = 0; page.create(&h, WEB_PAGE, 0); page.start(h, NULL);
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
        char name[200]; snprintf(name, sizeof name, "_ZN2nn6applet%s", names[i]);
        ((void (*)(handle, uint64_t, uint64_t))answer(name))(h, 0, 0); checks++;
    }
    check("it is still that page", page.id(h) == WEB_PAGE && page.reason(h) == CLOSED_BY_THE_PLAYER);
    page.close(h);
    page.create(&h, WEB_PAGE, 0); ((void (*)(handle))A("33StartGlobalLibraryAppletAndDetach" PAGE))(h); checks++;
}

/* Asking for another program, or for this one again, ends the game and says so. */
static void endings(void) {
    static const struct { const char *name; int before; } asks[] = {{"14RestartProgramENS0_13StorageHandleE", 0}, {"14ExecuteProgramEhNS0_13StorageHandleE", 1},
        {"28RequestToRelaunchApplicationENS0_13StorageHandleE", 0}, {"26RequestToLaunchApplicationENS_3ncm13ApplicationIdENS0_13StorageHandleE", 1},
        {"34RequestToLaunchApplicationForQuestENS_3ncm13ApplicationIdENS0_13StorageHandleEPKNS0_28ApplicationAttributeForQuestE", 1},
        {"41JumpToSubApplicationProgramForDevelopmentENS_3ncm13ApplicationIdENS0_13StorageHandleE", 1}, {"17JumpLibraryApplet" PAGE, 0}};
    for (volatile unsigned i = 0; i < sizeof asks / sizeof *asks; i++) {
        char name[200]; snprintf(name, sizeof name, "_ZN2nn6applet%s", asks[i].name);
        void (*ask)(uint64_t, uint64_t, uint64_t) = answer(name); handle s = 0; storage.create(&s, 8); reason[0] = 0;
        if (!setjmp(ended)) { if (asks[i].before) ask(0, s, 0); else ask(s, 0, 0); }
        check(name, strstr(reason, "asked") != NULL);
    }
    /* This one the library never comes back from, and the games have no code after it: an answer that returned ran on into
       whatever function comes next. */
    void (*unusable)(void) = answer("_ZN2nn3err50ShowUnacceptableAddOnContentForUpgradeVersionErrorEv"); reason[0] = 0;
    if (!setjmp(ended)) unusable();
    check("a missing upgrade pack ends the game and says so", strstr(reason, "upgrade pack") != NULL);
}

/* nn::oe's own setting, as the library keeps it: the plain setter 0 or 1, the "unsafe" one 0 or 2. */
static void inactivity(void) {
    void (*set)(unsigned char) = answer("_ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb"), (*set_more)(unsigned char) = answer("_ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb");
    int (*mode)(void) = answer("_ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv"); unsigned char (*is)(void) = answer("_ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv");
    check("the time before sleep starts plain", !is() && mode() == 0);
    set(1); check("is extended", is() == 1 && mode() == 1); set_more(1); check("is extended more", is() == 1 && mode() == 2);
    set_more(0); check("is plain again", !is() && mode() == 0); set(1); set(0); check("is plain again too", !is() && mode() == 0);
    /* some games have their own answer for the goggles; this is the one for the others */
    check("goggles may not be used", ((unsigned (*)(void))runtime_page_override("_ZN2nn2pl11BeginVrModeEv"))() == 0xd08e);
}

/* GameShare, as Donkey Kong Bananza and Pokemon Pokopia use it: the library's answers go to small structs on the game's stack,
   with the game's saved registers right behind them. What is written is held to the size the library writes. */
#define S(rest) answer("_ZN2nn10streamplay" rest)
#define GUEST "RKNS0_10GuestPadIdE"
static uint8_t around[0x200];
static uint8_t *room(void) { memset(around, 0xa5, sizeof around); return around + 0x100; }
/* Exactly the first `size` bytes were set to 0, and nothing around them was touched. */
static int only(unsigned size) {
    for (unsigned i = 0; i < sizeof around; i++) if (around[i] != (i - 0x100 < size ? 0 : 0xa5)) return 0;
    return 1;
}
static void gameshare(void) {
    unsigned (*open_session)(void *, const void *) = S("31OpenSessionWithMatchmakeSupportEPNS0_11SessionInfoERKNS0_15MatchmakeConfigE");
    unsigned (*start)(int, int, void *, uint64_t) = S("10InitializeENS0_14StreamPlayTypeENS0_13StreamingModeEPvm"); void (*end)(void) = S("8FinalizeEv");
    uint64_t (*memory)(int, int, int) = S("21GetRequiredMemorySizeENS0_14StreamPlayTypeENS0_13StreamingModeEi");
    void (*connection)(void *) = S("18GetConnectionStateEPNS0_15ConnectionStateE"); void *(*changed)(void) = S("30GetConnectionStateChangedEventEv");
    static uint8_t work[0x1000]; static const uint8_t config[0x20] = {1, 1, 1, 1, [12] = 3};
    for (int type = 0; type < 2; type++) {   /* GameShare next to each other, and over the internet */
        check("GameShare is ready", memory(type, 0, 1) <= sizeof work && start(type, 0, work, sizeof work) == 0);
        check("its page is closed by the player", open_session(room(), config) == 0x3d1f);
        check("and the game's session is left alone", only(0));
        connection(room()); check("not connected, and no error", only(8));
        struct event *e = made(changed()); check("which does not change", e && !e->set && changed() == changed());
        end();
    }
    unsigned (*close)(void) = S("12CloseSessionEv"), (*stream)(void) = S("14StartStreamingEv"); check("no session to close or to start", close() == 0 && stream() == 0);
    static const char *const guests[] = {"17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadFullKeyStateEEEi" GUEST, "17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadHandheldStateEEEi" GUEST,
        "17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyDualStateEEEi" GUEST, "17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid17NpadJoyRightStateEEEi" GUEST,
        "17GetGuestPadStatesEPNS0_13GuestPadStateINS_3hid16NpadJoyLeftStateEEEi" GUEST, "27GetGuestSixAxisSensorStatesEPNS0_23GuestSixAxisSensorStateEiRKNS0_24GuestSixAxisSensorHandleE",
        "28GetGuestSixAxisSensorHandlesEPNS0_24GuestSixAxisSensorHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE",
        "30GetGuestVibrationDeviceHandlesEPNS0_26GuestVibrationDeviceHandleEiRKNS0_10GuestPadIdENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE",
        "18GetGuestJcmsStatesEPNS0_14GuestJcmsStateEiRKNS0_15GuestJcmsHandleE"};
    static const uint32_t guest[4] = {1};
    for (unsigned i = 0; i < sizeof guests / sizeof *guests; i++) {
        char name[250]; snprintf(name, sizeof name, "_ZN2nn10streamplay%s", guests[i]);
        check(name, ((int (*)(void *, int, const void *, unsigned))answer(name))(room(), 4, guest, 1) == 0 && only(0));
    }
    unsigned (*styles)(const void *) = S("19GetGuestPadStyleSetE" GUEST), (*account)(void *, unsigned) = S("13GetGuestNsaIdEPNS_7account23NetworkServiceAccountIdENS0_7GuestIdE");
    unsigned (*name)(void *, unsigned) = S("16GetGuestNicknameEPNS_7account8NicknameENS0_7GuestIdE"); void (*rumble)(void *, const void *) = S("27GetGuestVibrationDeviceInfoEPNS_3hid19VibrationDeviceInfoERKNS0_26GuestVibrationDeviceHandleE");
    check("a guest holds nothing", styles(guest) == 0);
    check("has no account", account(room(), 1) == 0 && only(8)); check("no name", name(room(), 1) == 0 && only(1)); rumble(room(), guest); check("and does not rumble", only(8));
    void (*set)(unsigned) = S("29SetSupportedGuestNpadStyleSetENS_4util10BitFlagSetILi32ENS_3hid12NpadStyleTagEEE"), (*hold)(unsigned) = S("23SetGuestNpadJoyHoldTypeENS_3hid15NpadJoyHoldTypeE");
    unsigned (*supported)(void) = S("29GetSupportedGuestNpadStyleSetEv"), (*held)(void) = S("23GetGuestNpadJoyHoldTypeEv");
    set(0x1f); hold(1); check("how guests may play is kept", supported() == 0x1f && held() == 1);
}

int main(int count, char **names) {
    char *log = NULL; size_t size = 0; FILE *was = stderr; stderr = open_memstream(&log, &size);
    for (int i = 1; i < count; i++) if (!runtime_override(names[i])) { wrong++; printf("unanswered: %s\n", names[i]); }
    if (wrong) return 3;
    look_up(); storages(); open_a_page(ERROR_PAGE, 0, 0, 1); open_a_page(WEB_PAGE, 0, 1, 1); errors(); two_pages(); requests(); channels(); inactivity(); gameshare(); endings();
    a_thousand_pages();
    fflush(stderr); int lines = 0; for (const char *p = log; (p = strstr(p, "[pages] ")); p++) lines++;
    check("the log says which page", strstr(log, "web page") != NULL && strstr(log, "closed by the player") != NULL);
    check("and which error", strstr(log, "(0xe, error 2168-0002)") && strstr(log, "(0xe, error 2002-0001)") && strstr(log, "(0xe, error 2169-0003)"));
    check("GameShare is one of them", strstr(log, "the console's GameShare page (0x24)") != NULL);
    check("in the game's own words", strstr(log, "(0xe, the game's error 7: \"The data cannot be read.\")") != NULL);
    const char *cut = strstr(log, "the game's error 8: \""), *end = cut ? strstr(cut, "\")") : NULL;
    check("a page after it is told without it", strstr(log, "web page (0x13)") && !strstr(log, "web page (0x13,"));
    check("cut between two letters", end && (end - cut - 21) % 3 == 0 && end - cut > 200);
    check("but not five thousand times", lines > 2 && lines < 100);
    fclose(stderr); stderr = was; free(log);
    printf("%u checks, %d wrong\n", checks, wrong);
    return wrong != 0;
}
