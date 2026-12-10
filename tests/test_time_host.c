/* The host's nn::time clocks that the SDK's libc reads (games/totk/runtime/time_host.c), compiled without the game.
   Once nntimeStartup has run, the SDK's clock_gettime(CLOCK_REALTIME) (and time() and gettimeofday() through it) reads
   nn::time::GetStandardUserSystemClockCurrentTimespec, or the adjustable clock's; the SDK's timespec is two 64-bit words.
   TOTK_TIME_OFFSET (seconds) shifts every clock the game sees: the harness reads the same variable. */
#include "../games/totk/runtime/time_host.c"
#include <stdio.h>

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "runtime_fail: %s\n", message); exit(2); }
void hle_bind_system_event(void *event, int autoclear) { (void)event; (void)autoclear; }
void hle_signal_system_event(void *event) { (void)event; }

typedef struct { int64_t sec, nsec; } SdkTimespec;
typedef unsigned (*TimespecClock)(SdkTimespec *);
typedef unsigned (*PosixClock)(int64_t *);

static int cases, failures;
static void check(int ok, const char *what, const char *clock) {
    cases++;
    if (!ok) { failures++; fprintf(stderr, "FAIL %s: %s\n", clock, what); }
}

static void timespec_clock(const char *name, long offset) {
    TimespecClock clock = (TimespecClock)runtime_time_override(name);
    check(clock != NULL, "the host provides it", name);
    if (!clock) return;
    PosixClock user = (PosixClock)runtime_time_override("_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE");
    int64_t before = 0, after = 0;
    SdkTimespec t = {-1, -1};
    time_t mac_before = time(NULL);
    user(&before);
    unsigned result = clock(&t);
    user(&after);
    time_t mac_after = time(NULL);
    check(result == 0, "succeeds", name);
    check(t.nsec >= 0 && t.nsec < 1000000000, "nanoseconds below one second", name);
    check(t.sec >= before && t.sec <= after, "the second the user clock's GetCurrentTime gives", name);
    check(t.sec >= (int64_t)mac_before + offset && t.sec <= (int64_t)mac_after + offset, "the Mac's wall clock, shifted by TOTK_TIME_OFFSET", name);
    check(clock(NULL) == R_INVALID, "a null timespec is an invalid argument", name);
}

int main(void) {
    const char *e = getenv("TOTK_TIME_OFFSET");
    long offset = e ? atol(e) : 0;
    timespec_clock("_ZN2nn4time41GetStandardUserSystemClockCurrentTimespecEP8timespec", offset);
    timespec_clock("_ZN2nn4time43GetAdjustableUserSystemClockCurrentTimespecEP8timespec", offset);
    printf("%d time host cases\n", cases);
    return failures != 0;
}
