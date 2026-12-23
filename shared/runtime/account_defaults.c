/* nn::account in every game: the answers a game's own lists (account.c, system_services.c, lm3_hle.c) leave out.

   No game here opens the console's account service: account.c answers nn::account::Initialize. In the library that comes with
   a game, any other account function then reads address 0. Each game's list was made from what that game had been seen to
   call and left out 12 to 31 functions; Super Mario Bros. Wonder ended at one of them, the console's "add a user" page
   (players' reports 129 to 132, 754 and 911).

   There is one user, the one this run opened with; no Nintendo Account belongs to it, and there is no internet. The results
   and the sizes are the library's own for that, read from SDK 4 to 22. console_pages.c, which has nn::account's own pages,
   asks this file last of all, so an answer of a game's own comes first. tests/test_account_defaults.py asks every game for
   every function a game may call, and calls the answers. */
#include "runtime.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <pthread.h>
#include <stdbool.h>
#include <string.h>

typedef struct { uint64_t half[2]; } user_t;   /* nn::account::Uid */
void runtime_account_uid(uint64_t out[2]);     /* account.c: the user this run opened with */
int runtime_account_open(void *handle);
void hle_signal_system_event(void *event);     /* threads.c */

#define RESULT_OF_ACCOUNT(description) (124 | (description) << 9)
enum {
    CANCELLED = RESULT_OF_ACCOUNT(1),
    NO_INTERNET = RESULT_OF_ACCOUNT(59),
    NO_SUCH_USER = RESULT_OF_ACCOUNT(100),
    NO_NETWORK_ACCOUNT = RESULT_OF_ACCOUNT(210),   /* the library and the games take all of 200 to 269 as this */
};

static user_t local_user(void) { user_t u; runtime_account_uid(u.half); return u; }
static bool is_local(const user_t *user) { user_t u = local_user(); return !memcmp(user, &u, sizeof u); }

/* ---------- the users ---------- */
static uint32_t user_count(int *count) { *count = 1; return 0; }
static uint32_t the_user(user_t *out) { *out = local_user(); return 0; }
static uint32_t list_users(int *count, user_t *out, int max) {   /* the places left over are cleared */
    for (int i = 0; i < max; i++) out[i] = i ? (user_t){{0, 0}} : local_user();
    *count = 1;
    return 0;
}
static uint32_t choose_user(user_t *out, const void *settings) { (void)settings; return the_user(out); }
static bool choose_user_silently(user_t *out) { the_user(out); return true; }
static uint32_t may_play(const user_t *user) { return is_local(user) ? 0 : CANCELLED; }   /* the library opens a page for anybody else */
static uint32_t may_add_users(uint8_t *yes) { *yes = 1; return 0; }

static uint32_t open_user(void *handle, const user_t *user) {
    if (!is_local(user)) return NO_SUCH_USER;
    if (!runtime_account_open(handle)) runtime_fail("the game opened its user 64 times and closed none");
    return 0;
}
static uint32_t open_preselected(void *handle) { user_t u = local_user(); return open_user(handle, &u); }

/* The users a program hands over to the next one of the same game (nn::oe::ExecuteProgram). A fresh start is handed none. */
static void hand_over(void) {}
static uint32_t handed_over(int *count) { *count = 0; return 0; }
static int list_handed_over(user_t *out, int max) { if (max > 0) memset(out, 0, (size_t)max * sizeof *out); return 0; }

/* ---------- the user's picture: a 256x256 JPEG on a console, here a plain one, made once ---------- */
static CFMutableDataRef picture;
static void make_picture(void) {
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 256, 256, 8, 0, rgb, kCGImageAlphaNoneSkipLast);
    CGContextSetRGBFillColor(c, 0.85, 0.15, 0.15, 1); CGContextFillRect(c, CGRectMake(0, 0, 256, 256));
    CGImageRef image = CGBitmapContextCreateImage(c);
    picture = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef out = CGImageDestinationCreateWithData(picture, CFSTR("public.jpeg"), 1, NULL);
    if (out && image) CGImageDestinationAddImage(out, image, NULL);
    if (!out || !image || !CGImageDestinationFinalize(out)) runtime_fail("the local user's picture could not be made");
    CFRelease(out); CGImageRelease(image); CGContextRelease(c); CGColorSpaceRelease(rgb);
}
static uint32_t user_picture(uint64_t *size, void *out, uint64_t room, const user_t *user) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    if (!is_local(user)) return NO_SUCH_USER;
    pthread_once(&once, make_picture);
    uint64_t n = (uint64_t)CFDataGetLength(picture);
    *size = n;
    if (out) memcpy(out, CFDataGetBytePtr(picture), n < room ? n : room);
    return 0;
}
/* Sixteen bytes that change when the user's name or picture does: here neither does. */
static uint32_t user_digest(void *digest, const user_t *user) {
    if (!is_local(user)) return NO_SUCH_USER;
    memcpy(digest, user, 16);
    return 0;
}

/* ---------- the network: none of it ---------- */
static uint32_t has_network_account(uint8_t *yes) { *yes = 0; return 0; }
static uint32_t no_network_account(void) { return NO_NETWORK_ACCOUNT; }
static uint32_t no_internet(void) { return NO_INTERNET; }
/* A request (nn::account::AsyncContext) that was never made, as the ones above are: over, and failed. */
static uint32_t request_over(const void *request, uint8_t *yes) { (void)request; *yes = 1; return 0; }
static uint32_t request_event(const void *request, void *event) {
    (void)request;
    hle_bind_system_event(event, 0); hle_signal_system_event(event);
    return 0;
}
static uint32_t nothing(void) { return 0; }

#define USERS "EPiPNS0_3UidEi"
#define OF_USER "RKNS0_3UidE"
#define OF_HANDLE "RKNS0_10UserHandleE"
#define SETTINGS "RKNS0_29ImplicitUserSelectionSettingsE"
#define APPLICATION "RKNS_13ApplicationIdE"
static const struct { const char *name; void *answer; } answers[] = {
    {"12GetUserCountEPi", user_count},
    {"12ListAllUsers" USERS, list_users},
    {"13ListOpenUsers" USERS, list_users}, {"13ListOpenUsers" USERS "RKNS_3arp21ApplicationInstanceIdE", list_users},
    {"18ListQualifiedUsers" USERS, list_users}, {"18ListQualifiedUsers" USERS APPLICATION, list_users},
    {"17GetLastOpenedUserEPNS0_3UidE", the_user},
    {"16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE", choose_user},
    {"23TrySelectUserImplicitlyEPNS0_3UidE" SETTINGS, choose_user_silently},
    {"23TrySelectUserImplicitlyEPNS0_3UidENS0_20UserSelectionPurposeE" SETTINGS, choose_user_silently},
    {"20PromoteQualificationE" OF_USER, may_play},
    {"34IsUserRegistrationRequestPermittedEPb", may_add_users},

    {"8OpenUserEPNS0_10UserHandleE" OF_USER, open_user}, {"19OpenPreselectedUserEPNS0_10UserHandleE", open_preselected},
    {"13PushOpenUsersEv", hand_over}, {"12PopOpenUsersEPiPNS0_10UserHandleEi", handed_over},
    {"19ListPushedOpenUsersEPNS0_3UidEi", list_handed_over},

    {"16LoadProfileImageEPmPvm" OF_USER, user_picture}, {"21LoadProfileLargeImageEPmPvm" OF_USER, user_picture},
    {"16GetProfileDigestEPNS0_13ProfileDigestE" OF_USER, user_digest},
    /* the picture of a save, for the console's menus */
    {"27StoreSaveDataThumbnailImageE" OF_USER "PKvm", nothing}, {"27StoreSaveDataThumbnailImageE" OF_USER APPLICATION "PKvm", nothing},
    {"28DeleteSaveDataThumbnailImageE" OF_USER, nothing}, {"28DeleteSaveDataThumbnailImageE" OF_USER APPLICATION, nothing},

    {"32IsNetworkServiceAccountAvailableEPb" OF_HANDLE, has_network_account},
    {"26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdE" OF_HANDLE, no_network_account},
    {"37LoadNetworkServiceAccountIdTokenCacheEPmPcm" OF_HANDLE, no_network_account},
    {"29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoE" OF_HANDLE "Pvm", no_network_account},
    {"34LoadNetworkServiceLicenseInfoAsyncEPNS0_37AsyncNetworkServiceLicenseInfoContextE" OF_HANDLE, no_network_account},
    {"44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextE" OF_HANDLE, no_internet},
    {"41CreateNintendoAccountAuthorizationRequestEPNS0_42NintendoAccountAuthorizationRequestContextE" OF_HANDLE
     "RKNS0_45NintendoAccountAuthorizationRequestParametersEPvm", no_internet},
    {"36CheckNetworkServiceAvailabilityAsyncEPNS0_12AsyncContextE", no_internet},
    {"36CheckNetworkServiceAvailabilityAsyncEPNS0_12AsyncContextERKNS0_27SystemProgramIdentificationE", no_internet},
    {"12AsyncContext7HasDoneEPb", request_over}, {"12AsyncContext9GetResultEv", no_internet}, {"12AsyncContext6CancelEv", nothing},
    {"12AsyncContext14GetSystemEventEPNS_2os11SystemEventE", request_event},
};

void *runtime_account_defaults(const char *name) {
    static const char account[] = "_ZN2nn7account";
    if (strncmp(name, account, sizeof account - 1)) return NULL;
    name += sizeof account - 1;
    for (size_t i = 0; i < sizeof answers / sizeof *answers; i++) if (!strcmp(name, answers[i].name)) return answers[i].answer;
    return NULL;
}
