// The audren update lock: measured before either mutex pair is resolved, and never guessed.
//
// This game's second boot died here (2026-11-30): render_once took the SdkMutexType pair with gsym() -- which
// die()s on a missing symbol -- and only afterwards called update_lock(), the one thing that knows which pair
// the SDK in hand actually uses. SDK 3.5.1 exports no SdkMutexType at all, so the host aborted
// ("FATAL audren: missing SDK symbol _ZN2nn2os12SdkMutexType4LockEv", SIGABRT at 0.9 s on the render thread)
// three lines before the measurement that would have chosen nn::os::LockMutex instead. What this test holds:
//
//   * THE REAL PROLOGUE IS READ. g_update below is the actual instruction stream of this game's
//     nn::audio::server::AudioRenderSystem::Update (sdk+0x188054, 24 words, copied out of the card's own sdk
//     module), with only the first bl retargeted so it lands on this test's stand-in for nn::os::LockMutex.
//     update_lock() has to report +0x1f8 and the nn::os::MutexType pair from it -- not SDK 16's +0x1f0.
//   * THE SdkMutexType PAIR IS NEVER ASKED FOR once the measurement names the other one. Every guest_sym()
//     query is recorded, and that is the check the old order fails: it asked first and measured second.
//   * NO FALLBACK. A prologue this cannot read is a stop. update_lock() leaves the offset untouched when it
//     fails, and resolve_update_lock() dies rather than carry on at +0x1f0.
//   * A MISSING PAIR IS NAMED. If the measurement says nn::os::MutexType and the SDK exports neither half,
//     the message says so, instead of the bare mangled name gsym() would have printed.
//
// The three die() paths run in forked children: die() is a macro around abort(), so the only way to test it is
// to let it happen and read the child's stderr.
//
// Build and run:  make -C runtime/host/tests GAME=0100AE00096EA000 build/t_audren_lock && runtime/host/tests/build/t_audren_lock
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

// ---- what hle_audren.c reaches for outside itself. None of it is exercised here: this test calls
// ---- update_lock() and resolve_update_lock(), which touch nothing but guest_sym() and the word array
static const char *g_want[8]; static void *g_have[8]; static int g_nsym;          // the SDK's exports, per scenario
static const char *g_asked[16]; static int g_nasked;                              // every query, in order
void *guest_sym(const char *name) {
    if (g_nasked < 16) g_asked[g_nasked++] = name;
    for (int i = 0; i < g_nsym; i++) if (!strcmp(g_want[i], name)) return g_have[i];
    return NULL;
}
static void sdk(const char *name, void *addr) { g_want[g_nsym] = name; g_have[g_nsym++] = addr; }
static void reset(void) { g_nsym = 0; g_nasked = 0; }
static int asked_for(const char *needle) {
    for (int i = 0; i < g_nasked; i++) if (strstr(g_asked[i], needle)) return 1;
    return 0;
}
uint64_t now_ns(void) { return 0; }
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t sz) { (void)fn; (void)arg; (void)prio; (void)sz; return NULL; }
void dm_guest_thread_join(void *tt) { (void)tt; }
void *dm_pcmout_open(int ch) { (void)ch; return NULL; }
void dm_pcmout_close(void *k) { (void)k; }
void dm_pcmout_start(void *k) { (void)k; }
int dm_pcmout_append(void *k, void *b, void *p, uint64_t n) { (void)k; (void)b; (void)p; (void)n; return 0; }
void *dm_pcmout_released(void *k) { (void)k; return NULL; }
void dm_pcmout_wait(void *k, int ms) { (void)k; (void)ms; }
void hle_bind_system_event(void *g, int autoclear) { (void)g; (void)autoclear; }
#include "../hle_audren.c"

#define LOCK_SYM   "_ZN2nn2os9LockMutexEPNS0_9MutexTypeE"
#define UNLOCK_SYM "_ZN2nn2os11UnlockMutexEPNS0_9MutexTypeE"
#define SDKLOCK_SYM   "_ZN2nn2os12SdkMutexType4LockEv"
#define SDKUNLOCK_SYM "_ZN2nn2os12SdkMutexType6UnlockEv"
#define UPDATE_SYM "_ZN2nn5audio6server17AudioRenderSystem6UpdateEPvmS3_mPKvm"

// Stand-ins for the SDK's functions: addresses, never called. Zero words, so plt_target() sees no
// adrp/ldr stub in front of them and hands back the address itself, as it does for a direct call
static uint32_t f_lock[4], f_unlock[4], f_sdklock[4], f_sdkunlock[4];

// nn::audio::server::AudioRenderSystem::Update, sdk+0x188054, the card's own bytes. Reading down:
//   +0x20 mov x20, x0        `this`
//   +0x24 add x19, x20, #0x1f8   <- the update lock, 8 bytes past where SDK 16 would have put it
//   +0x28 mov x0, x19
//   +0x44 bl   PLT:nn::os::LockMutex(nn::os::MutexType *)   (index 17; retargeted below)
static const uint32_t g_update_orig[24] = {
    0xd102c3ff, 0xa9056ffc, 0xa90667fa, 0xa9075ff8, 0xa90857f6, 0xa9094ff4, 0xa90a7bfd, 0x910283fd,
    0xaa0003f4, 0x9107e293, 0xaa1303e0, 0xaa0603f9, 0xaa0503fa, 0xaa0403f6, 0xaa0303f7, 0xaa0203fb,
    0xaa0103fc, 0x940929ac, 0x94094eb7, 0xaa0003f5, 0xaa1c03e0, 0x2a1f03e1, 0xaa1b03e2, 0x940938ea,
};
enum { BL = 17 };
static uint32_t g_update[24];
static void prologue(void *bl_target) {        // the card's words, with the first bl aimed at bl_target
    memcpy(g_update, g_update_orig, sizeof g_update);
    long d = ((char *)bl_target - (char *)&g_update[BL]) / 4;
    g_update[BL] = 0x94000000u | ((uint32_t)d & 0x03ffffffu);
}

static int g_fail, g_n;
#define EXPECT(name, want, got) do { long long w_ = (long long)(want), g_ = (long long)(got); g_n++;                      \
    printf("%-62s expected %-12lld → got %-12lld %s\n", name, w_, g_, w_ == g_ ? "✓" : "✗"); if (w_ != g_) g_fail++; } while (0)

// Run fn() in a child with stderr captured: it must abort(), and the message must contain `needle`
static void expect_die(const char *name, void (*fn)(void), const char *needle) {
    int fd[2]; if (pipe(fd)) { printf("%-62s ✗ pipe\n", name); g_fail++; g_n++; return; }
    fflush(stdout);                    // the child inherits this buffer, and abort() flushes it: every line so far would print twice
    pid_t p = fork();
    if (p == 0) { dup2(fd[1], 2); close(fd[0]); close(fd[1]); fn(); _exit(0); }   // _exit(0) = it did NOT die
    close(fd[1]);
    char buf[4096]; size_t n = 0; ssize_t r;
    while (n < sizeof buf - 1 && (r = read(fd[0], buf + n, sizeof buf - 1 - n)) > 0) n += (size_t)r;
    buf[n] = 0; close(fd[0]);
    int st; waitpid(p, &st, 0);
    int died = WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT;
    int said = strstr(buf, needle) != NULL;
    g_n++; printf("%-62s %s\n", name, died && said ? "✓" : "✗");
    if (!(died && said)) { g_fail++; printf("    died=%d (status %#x), looked for \"%s\" in: %s", died, st, needle, buf); }
}

// ---- the three scenarios that must die, as functions so the children can run them
static void die_unreadable(void) {             // a prologue update_lock() cannot read, and not the inlined layout
    size_t off = 0; void (*lk)(void *) = NULL, (*un)(void *) = NULL; int os = 0;
    resolve_update_lock(0, &off, &lk, &un, &os);
}
static void die_no_os_pair(void) {             // measured as nn::os::MutexType, but the SDK exports neither half
    size_t off = 0; void (*lk)(void *) = NULL, (*un)(void *) = NULL; int os = 0;
    resolve_update_lock(0, &off, &lk, &un, &os);
}
static void die_no_sdk_pair(void) {            // the inlined (SDK 20) layout, with no SdkMutexType to resolve
    size_t off = 0; void (*lk)(void *) = NULL, (*un)(void *) = NULL; int os = 0;
    resolve_update_lock(1, &off, &lk, &un, &os);
}

int main(void) {
    // ---------- 1. the measurement itself, over this game's real prologue ----------
    reset(); prologue(f_lock);
    sdk(UPDATE_SYM, g_update); sdk(LOCK_SYM, f_lock); sdk(UNLOCK_SYM, f_unlock);   // SDK 3.5.1: no SdkMutexType
    size_t off = 0xdead; int os = -1;
    EXPECT("update_lock reads this game's Update prologue", 1, update_lock(&off, &os));
    EXPECT("the update lock is at +0x1f8, not SDK 16's +0x1f0", 0x1f8, off);
    EXPECT("the pair it names is nn::os::MutexType", 1, os);

    // ---------- 2. the whole resolution, as the render thread runs it ----------
    reset(); prologue(f_lock);
    sdk(UPDATE_SYM, g_update); sdk(LOCK_SYM, f_lock); sdk(UNLOCK_SYM, f_unlock);
    off = 0; os = -1; void (*lk)(void *) = NULL, (*un)(void *) = NULL;
    resolve_update_lock(0, &off, &lk, &un, &os);              // must not die: this is the boot that aborted
    EXPECT("resolve_update_lock survives an SDK with no SdkMutexType", 1, 1);
    EXPECT("  offset", 0x1f8, off);
    EXPECT("  lock is nn::os::LockMutex", 1, lk == (void (*)(void *))f_lock);
    EXPECT("  unlock is nn::os::UnlockMutex", 1, un == (void (*)(void *))f_unlock);
    // The ordering, stated as what it does NOT do. update_lock() looks both pairs up to compare bl targets,
    // so SdkMutexType::Lock is asked about once, by the measurement -- but ::Unlock belongs to the resolve
    // step alone, and the old order asked for it before measuring anything
    EXPECT("SdkMutexType::Unlock is never asked for", 0, asked_for("SdkMutexType6Unlock"));
    EXPECT("Update is asked for before either lock is resolved", 1,
           g_nasked > 0 && strstr(g_asked[0], "AudioRenderSystem6Update") != NULL);

    // ---------- 3. no fallback to SDK 16's +0x1f0 ----------
    reset(); memset(g_update, 0, sizeof g_update);            // no mov/add/bl: nothing to read
    sdk(UPDATE_SYM, g_update); sdk(LOCK_SYM, f_lock); sdk(UNLOCK_SYM, f_unlock);
    off = 0xdead; os = -1;
    EXPECT("an unreadable prologue measures nothing", 0, update_lock(&off, &os));
    EXPECT("  and leaves the offset untouched", 0xdead, off);
    expect_die("an unreadable prologue stops the host, it does not default", die_unreadable, "does not fall back");
    // and the decisive one: with the SdkMutexType pair fully exported there is a default to fall into, so this
    // is the case a silent +0x1f0 would survive. It must still stop
    sdk(SDKLOCK_SYM, f_sdklock); sdk(SDKUNLOCK_SYM, f_sdkunlock);
    expect_die("  even when SdkMutexType is there to fall back onto", die_unreadable, "does not fall back");

    // ---------- 4. a measured pair the SDK does not export is named ----------
    reset(); prologue(f_lock);
    sdk(UPDATE_SYM, g_update); sdk(LOCK_SYM, f_lock);         // LockMutex alone: enough to measure, not enough to run
    expect_die("a half-exported nn::os pair is named in the message", die_no_os_pair, "nn::os::LockMutex / UnlockMutex");

    // ---------- 5. the inlined (SDK 20) layout is unchanged, and still checked ----------
    reset(); sdk(SDKLOCK_SYM, f_sdklock); sdk(SDKUNLOCK_SYM, f_sdkunlock);
    off = 0; os = -1; lk = NULL; un = NULL;
    resolve_update_lock(1, &off, &lk, &un, &os);
    EXPECT("the inlined layout keeps +0x2d0", 0x2d0, off);
    EXPECT("  and the SdkMutexType pair", 1, lk == (void (*)(void *))f_sdklock && un == (void (*)(void *))f_sdkunlock);
    EXPECT("  without reading any prologue", 0, asked_for("AudioRenderSystem6Update"));
    reset();                                                  // nothing exported at all
    expect_die("the inlined layout with no SdkMutexType is named too", die_no_sdk_pair, "SdkMutexType::Lock / Unlock");

    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
