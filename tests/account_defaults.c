/* Asks a game's real runtime_override() for every nn::account function a game may call, and calls the answers. Built once
   for every game by tests/test_account_defaults.py; its arguments are the names. Prints "unanswered: <name>" and
   "wrong: <what>", and at the end how many checks it made.

   What an answer may write is checked with bytes around it. A few checks are for shared/runtime/account_defaults.c alone
   (own() is false for a game's older answer of its own, which is left as it is). */
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *runtime_override(const char *);
void *runtime_page_override(const char *);   /* console_pages.c alone: the pages, then account_defaults.c */
void *runtime_account_defaults(const char *) __attribute__((weak));

typedef struct { uint64_t half[2]; } user_t;
typedef struct { user_t user; uint64_t token; } handle_t_;   /* nn::account::UserHandle, 0x18 bytes */
enum { FILL = 0xa5, CANCELLED = 0x27c, NO_INTERNET = 0x767c, NO_SUCH_USER = 0xc87c };

static int wrong; static unsigned checks;
static void check(const char *name, const char *what, int ok) { checks++; if (!ok) { wrong++; printf("wrong: %s: %s\n", name, what); } }
static int own(const char *name) { return runtime_account_defaults && runtime_override(name) == runtime_account_defaults(name); }
static int no_network_account(unsigned r) { return (r & 0x1ff) == 124 && r >> 9 >= 200 && r >> 9 < 270; }

/* The runtime's events, counted: made with the game's own nn::os in a game. */
static void *event_made, *event_set; static int events;
void hle_bind_system_event(void *at, int autoclear) { event_made = autoclear ? NULL : at; events++; }
void hle_signal_system_event(void *at) { event_set = at; }
static jmp_buf ended; static char reason[200];
_Noreturn void runtime_fail(const char *message) { snprintf(reason, sizeof reason, "%s", message); longjmp(ended, 1); }

/* Bytes for an answer to write to: only the first n may change. */
static uint8_t room[0x400];
static void *fresh(void) { memset(room, FILL, sizeof room); return room; }
static int only(size_t n) { for (size_t i = n; i < sizeof room; i++) if (room[i] != FILL) return 0; return 1; }
static int untouched(void) { return only(0); }

#define NAME(rest) "_ZN2nn7account" rest
#define LOOK(type, name) ((type)runtime_override(name))
typedef unsigned (*list_fn)(int *, user_t *, int);
static user_t me, other = {{0x1234, 0x5678}};
static int is_me(const user_t *u) { return !memcmp(u, &me, sizeof me); }

static void users(void) {
    static const char *const lists[] = {NAME("12ListAllUsersEPiPNS0_3UidEi"), NAME("13ListOpenUsersEPiPNS0_3UidEi"), NAME("18ListQualifiedUsersEPiPNS0_3UidEi")};
    for (int i = 0; i < 3; i++) {
        int count = -1; user_t *out = fresh();
        check(lists[i], "one user", LOOK(list_fn, lists[i])(&count, out, 4) == 0 && count == 1 && is_me(out));
        check(lists[i], "no more than it was given room for", only(4 * sizeof *out));
        if (own(lists[i])) check(lists[i], "the rest is empty, as the library leaves it", !out[1].half[0] && !out[3].half[1]);
        count = -1; fresh();
        check(lists[i], "room for none", LOOK(list_fn, lists[i])(&count, (user_t *)room, 0) == 0 && untouched());
        if (own(lists[i])) check(lists[i], "but it says how many there are", count == 1);
    }
    const char *name = NAME("12GetUserCountEPi"); int *count = fresh();
    check(name, "one user", LOOK(unsigned (*)(int *), name)(count) == 0 && *count == 1 && only(4));
    name = NAME("17GetLastOpenedUserEPNS0_3UidE"); user_t *u = fresh();
    check(name, "this one", LOOK(unsigned (*)(user_t *), name)(u) == 0 && is_me(u) && only(sizeof *u));
    name = NAME("16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE"); u = fresh(); static const char settings[0x100];
    check(name, "it is chosen", LOOK(unsigned (*)(user_t *, const void *), name)(u, settings) == 0 && is_me(u) && only(sizeof *u));
    name = NAME("23TrySelectUserImplicitlyEPNS0_3UidERKNS0_29ImplicitUserSelectionSettingsE"); u = fresh();
    check(name, "it is chosen", (LOOK(unsigned (*)(user_t *, const void *), name)(u, settings) & 0xff) == 1 && is_me(u) && only(sizeof *u));
    name = NAME("23TrySelectUserImplicitlyEPNS0_3UidENS0_20UserSelectionPurposeERKNS0_29ImplicitUserSelectionSettingsE"); u = fresh();
    check(name, "it is chosen", (LOOK(unsigned (*)(user_t *, int, const void *), name)(u, 1, settings) & 0xff) == 1 && is_me(u) && only(sizeof *u));
    name = NAME("20PromoteQualificationERKNS0_3UidE"); unsigned (*promote)(const user_t *) = runtime_override(name);
    check(name, "it may play", promote(&me) == 0);
    check(name, "nobody else may", promote(&other) != 0);
    name = NAME("34IsUserRegistrationRequestPermittedEPb"); uint8_t *yes = fresh();
    check(name, "a yes", LOOK(unsigned (*)(uint8_t *), name)(yes) == 0 && *yes == 1 && only(1));
}

/* A handle works with the game's own GetUserId and CloseUser. */
static int works(const handle_t_ *h) {
    user_t u = {{0, 0}};
    int ok = LOOK(unsigned (*)(user_t *, const handle_t_ *), NAME("9GetUserIdEPNS0_3UidERKNS0_10UserHandleE"))(&u, h) == 0 && is_me(&u);
    LOOK(void (*)(const handle_t_ *), NAME("9CloseUserERKNS0_10UserHandleE"))(h);
    return ok;
}
static void handles(void) {
    const char *name = NAME("8OpenUserEPNS0_10UserHandleERKNS0_3UidE");
    unsigned (*open_user)(handle_t_ *, const user_t *) = runtime_override(name); handle_t_ *h;
    int ok = 1;
    for (int i = 0; i < 200; i++) { h = fresh(); ok = ok && open_user(h, &me) == 0 && only(sizeof *h) && works(h); }
    check(name, "the user opens, again and again", ok);
    h = fresh(); check(name, "nobody else does", open_user(h, &other) != 0 && untouched());
    if (own(name)) check(name, "with the library's result", open_user(h, &other) == NO_SUCH_USER);
    name = NAME("19OpenPreselectedUserEPNS0_10UserHandleE"); h = fresh();
    if (own(name)) check(name, "the user opens", LOOK(unsigned (*)(handle_t_ *), name)(h) == 0);
    else LOOK(void (*)(handle_t_ *), name)(h);
    check(name, "with a handle that works", only(sizeof *h) && works(h));

    /* users handed over by the program that started this one: a fresh start has none, and two older answers give the one user */
    LOOK(void (*)(void), NAME("13PushOpenUsersEv"))();
    name = NAME("12PopOpenUsersEPiPNS0_10UserHandleEi"); int count = -1; h = fresh();
    LOOK(void (*)(int *, handle_t_ *, int), name)(&count, h, 2);
    check(name, "none, or the one user", count == 0 ? untouched() : count == 1 && only(sizeof *h) && works(h));
    if (own(name)) check(name, "none at a fresh start", count == 0);
    name = NAME("19ListPushedOpenUsersEPNS0_3UidEi"); user_t *u = fresh();
    check(name, "none", LOOK(int (*)(user_t *, int), name)(u, 3) == 0 && only(3 * sizeof *u) && !u[0].half[0] && !u[2].half[1]);
    fresh(); check(name, "and no room for any", LOOK(int (*)(user_t *, int), name)((user_t *)room, 0) == 0 && untouched());
}

static void profile(void) {
    static const char *const pictures[] = {NAME("16LoadProfileImageEPmPvmRKNS0_3UidE"), NAME("21LoadProfileLargeImageEPmPvmRKNS0_3UidE")};
    static uint8_t image[0x20000];   /* what the console asks a game to have for one */
    for (int i = 0; i < 2; i++) {
        unsigned (*load)(uint64_t *, void *, uint64_t, const user_t *) = runtime_override(pictures[i]);
        uint64_t size = 0, again = 0;
        check(pictures[i], "its size", load(&size, NULL, 0, &me) == 0 && size > 100 && size < sizeof image);
        memset(image, FILL, sizeof image);
        check(pictures[i], "a whole JPEG", load(&again, image, sizeof image, &me) == 0 && again == size && image[0] == 0xff && image[1] == 0xd8
              && image[size - 2] == 0xff && image[size - 1] == 0xd9);
        check(pictures[i], "and nothing after it", image[size] == FILL && image[sizeof image - 1] == FILL);
        if (!own(pictures[i])) continue;
        memset(image, FILL, sizeof image);
        check(pictures[i], "no more than there is room for", load(&again, image, 64, &me) == 0 && again == size && image[63] != FILL && image[64] == FILL);
        check(pictures[i], "none of somebody else", load(&again, image, sizeof image, &other) == NO_SUCH_USER);
    }
    const char *name = NAME("16GetProfileDigestEPNS0_13ProfileDigestERKNS0_3UidE");
    unsigned (*digest)(void *, const user_t *) = runtime_override(name); uint8_t first[16];
    uint8_t *d = fresh(); unsigned result = digest(d, &me); memcpy(first, d, sizeof first);
    check(name, "sixteen bytes", result == 0 && only(16) && memcmp(d, room + 16, 8) && memcmp(d + 8, room + 16, 8));
    d = fresh(); check(name, "the same every time", digest(d, &me) == 0 && !memcmp(first, d, sizeof first));
    d = fresh(); check(name, "none of somebody else", digest(d, &other) == NO_SUCH_USER && untouched());
    name = NAME("27StoreSaveDataThumbnailImageERKNS0_3UidEPKvm"); check(name, "taken", LOOK(unsigned (*)(const user_t *, const void *, uint64_t), name)(&me, image, 0x24000) == 0);
    name = NAME("28DeleteSaveDataThumbnailImageERKNS0_3UidE"); check(name, "gone", LOOK(unsigned (*)(const user_t *), name)(&me) == 0);
}

static void network(void) {
    handle_t_ h; LOOK(unsigned (*)(handle_t_ *), NAME("22TryOpenPreselectedUserEPNS0_10UserHandleE"))(&h);
    const char *name = NAME("32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE"); uint8_t *out = fresh();
    check(name, "no", LOOK(unsigned (*)(uint8_t *, const handle_t_ *), name)(out, &h) == 0 && *out == 0 && only(1));
    /* {name, where the handle is among its arguments, what the library says}: a request that fails leaves its context alone */
    static const struct { const char *name; int at; unsigned says; } calls[] = {
        {NAME("26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE"), 1, 0},
        {NAME("44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE"), 1, NO_INTERNET},
        {NAME("37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE"), 3, 0},
        {NAME("29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm"), 1, 0},
        {NAME("34LoadNetworkServiceLicenseInfoAsyncEPNS0_37AsyncNetworkServiceLicenseInfoContextERKNS0_10UserHandleE"), 1, 0},
        {NAME("41CreateNintendoAccountAuthorizationRequestEPNS0_42NintendoAccountAuthorizationRequestContextERKNS0_10UserHandleERKNS0_45NintendoAccountAuthorizationRequestParametersEPvm"), 1, NO_INTERNET},
        {NAME("36CheckNetworkServiceAvailabilityAsyncEPNS0_12AsyncContextE"), 1, NO_INTERNET},
    };
    for (size_t i = 0; i < sizeof calls / sizeof *calls; i++) {
        void *at[4] = {fresh(), room + 0x100, (void *)0x80, room + 0x200}; at[calls[i].at] = &h;
        unsigned r = LOOK(unsigned (*)(void *, void *, void *, void *, uint64_t), calls[i].name)(at[0], at[1], at[2], at[3], 0x80);
        check(calls[i].name, "it fails, and writes nothing", r != 0 && untouched());
        if (own(calls[i].name)) check(calls[i].name, "with the library's result", calls[i].says ? r == calls[i].says : no_network_account(r));
    }
    /* a request that was never made is over: nothing to wait for, and it failed */
    char *request = calloc(1, 0x20);   /* nn::account::AsyncContext as its constructor leaves it */
    name = NAME("12AsyncContext7HasDoneEPb"); out = fresh();
    check(name, "it is over", LOOK(unsigned (*)(void *, uint8_t *), name)(request, out) == 0 && *out == 1 && only(1));
    name = NAME("12AsyncContext9GetResultEv"); check(name, "it failed", LOOK(unsigned (*)(void *), name)(request) != 0);
    name = NAME("12AsyncContext6CancelEv"); check(name, "it can be stopped", LOOK(unsigned (*)(void *), name)(request) == 0);
    name = NAME("12AsyncContext14GetSystemEventEPNS_2os11SystemEventE"); void *event = fresh(); events = 0;
    check(name, "its event is set", LOOK(unsigned (*)(void *, void *), name)(request, event) == 0 && events == 1 && event_made == event && event_set == event);
    free(request);
    LOOK(void (*)(const handle_t_ *), NAME("9CloseUserERKNS0_10UserHandleE"))(&h);
}

/* The console's own pages for users: opened, and closed by the player. */
static void pages(void) {
    static const char *const names[] = {
        NAME("15ShowUserCreatorEv"), NAME("36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE"), NAME("29ShowUserQualificationPromoterERKNS0_3UidE"),
        NAME("40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleE"), NAME("40ShowLicenseRequirementsForNetworkServiceERKNS0_10UserHandleERKNS_3err9ErrorCodeE"),
        NAME("40ShowLicenseRequirementsForNetworkServiceERKNS0_3UidE"), NAME("40ShowLicenseRequirementsForNetworkServiceERKNS0_3UidERKNS_3err9ErrorCodeE")};
    handle_t_ h = {me, 1}; static const uint32_t error[2] = {2124, 1};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        unsigned (*show)(const void *, const void *) = runtime_page_override(names[i]);
        check(names[i], "closed by the player", show && show(&h, error) == CANCELLED);
    }
    unsigned (*new_user)(void) = runtime_override(names[0]);   /* Super Mario Bros. Wonder's (reports 129-132, 754, 911) */
    check(names[0], "nobody is added", new_user() != 0);
}

int main(int argc, char **argv) {
    int missing = 0;
    for (int i = 1; i < argc; i++) { checks++; if (!runtime_override(argv[i])) { missing++; printf("unanswered: %s\n", argv[i]); } }
    if (missing) return 3;
    if (setjmp(ended)) { printf("wrong: the runtime ended the game: %s\n", reason); return 4; }
    LOOK(void (*)(void), NAME("10InitializeEv"))();
    handle_t_ h; memset(&h, FILL, sizeof h);
    check("TryOpenPreselectedUser", "a user", (LOOK(unsigned (*)(handle_t_ *), NAME("22TryOpenPreselectedUserEPNS0_10UserHandleE"))(&h) & 0xff) == 1);
    me = h.user; check("TryOpenPreselectedUser", "a handle that works", works(&h) && (me.half[0] || me.half[1]));
    users(); handles(); profile(); network(); pages();
    printf("%u checks, %d wrong\n", checks, wrong);
    return wrong != 0;
}
