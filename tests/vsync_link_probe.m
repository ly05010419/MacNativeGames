/* shared/runtime/vsync_link.h with CoreVideo's calls replaced: each call fails in turn, then the screens come back. */
#include <CoreGraphics/CoreGraphics.h>
#include <CoreVideo/CoreVideo.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>

static int fail_at;        /* 1 create, 2 callback, 3 start, 0 none */
static int made, released;
static _Atomic int ticks;
static CVReturn fake_create(CVDisplayLinkRef *l) { if (fail_at == 1) return kCVReturnInvalidDisplay; made++; *l = (CVDisplayLinkRef)(uintptr_t)0x1000; return 0; }
static CVReturn fake_callback(CVDisplayLinkRef l, CVDisplayLinkOutputCallback c, void *u) { (void)l; (void)c; (void)u; return fail_at == 2 ? kCVReturnInvalidArgument : 0; }
static CVReturn fake_start(CVDisplayLinkRef l) { (void)l; return fail_at == 3 ? kCVReturnError : 0; }
static void fake_release(CVDisplayLinkRef l) { (void)l; released++; }
#define CVDisplayLinkCreateWithActiveCGDisplays fake_create
#define CVDisplayLinkSetOutputCallback fake_callback
#define CVDisplayLinkStart fake_start
#define CVDisplayLinkRelease fake_release
#include "../shared/runtime/vsync_link.h"

static void tick(void) { ticks++; }
static CVReturn callback(CVDisplayLinkRef l, const CVTimeStamp *a, const CVTimeStamp *b, CVOptionFlags f, CVOptionFlags *o, void *u) {
    (void)l; (void)a; (void)b; (void)f; (void)o; (void)u; return 0;
}
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    CVDisplayLinkRef link = NULL;
    CHECK(vsync_link_start(&link, callback, tick) == 1 && link && !vsync_link_timer);   /* the usual start: no timer */
    CHECK(vsync_link_retry(&link, callback) == 0 && made == 1);                   /* a screen change makes no second link */
    for (fail_at = 1; fail_at <= 3;) {
        int step = fail_at, had = released;
        link = NULL; ticks = 0;
        CHECK(vsync_link_start(&link, callback, tick) == 1 && !link && vsync_link_timer);
        CHECK(released - had == (step > 1));                                  /* a link that did not start is let go */
        uint64_t from = clock_gettime_nsec_np(CLOCK_UPTIME_RAW), spent = 0;
        while (ticks < 15 && spent < 20 * NSEC_PER_SEC) { usleep(10000); spent = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - from; }
        CHECK(ticks >= 15);                                                   /* it keeps going, however busy the Mac is */
        CHECK(ticks <= spent * 60 / NSEC_PER_SEC + 3);                        /* and never faster than 60 a second */
        CHECK(vsync_link_retry(&link, callback) == 0 && vsync_link_timer);        /* still failing: the timer stays */
        fail_at = 0;
        CHECK(vsync_link_retry(&link, callback) == 1 && link && !vsync_link_timer);
        usleep(50000);
        int after = ticks;
        usleep(200000);
        CHECK(ticks - after <= 1);                                            /* the timer ended (one may have been under way) */
        fail_at = step + 1;
    }
    puts("vsync_link: pass");
    return 0;
}
