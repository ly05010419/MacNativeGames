/* Every way out of a game's process says why (user 2026-12-13: "代码里不允许 无声退出，退出都要有原因").

   Why: a player's Tears of the Kingdom NS2 ended one or two minutes after each of five starts, and nothing said why. The
   log is off for players (the app's launcher sends stdout / stderr to /dev/null unless TOTK_DEBUG_LOG, or to the crash
   log's memory ring, crash_log.h), so runtime_fail's line, die()'s line, the memory watchdog's line and the window's
   "window closed" were lost, and macOS only records that the process quit "voluntarily". Our own long run at 4K then
   ended with "window closed" and no word on who closed the window.

   Every exit of a game's process goes through one of these; tests/test_exit_reasons.py refuses a plain exit(), _exit(),
   _Exit(), quick_exit(), abort(), terminate: or kill(getpid(), ...) anywhere in a game's code:

     mng_exit(code, why, fmt, ...)    an end the player or a test asked for, through exit(): atexit handlers run.
     mng__exit(code, why, fmt, ...)   the same through _exit(): nothing else runs (the window's close, the game's threads
                                      still running and maybe holding a lock an atexit handler takes).
     mng_fail(code, why, fmt, ...)    an end nobody asked for (runtime_fail, die(), a watchdog), through exit().
     mng__fail(code, why, fmt, ...)   the same through _exit().
     mng_abort(why, fmt, ...)         an end nobody asked for, through abort() (macOS's crash report and the host stack);
                                      through _exit() when the player has just read the reason on the screen (4.).
     mng_exit_signal(code, why, text) in a signal handler: async-signal-safe (write() and friends only), through _exit().
     mng_quit(why, fmt, ...)          an AppKit app's end through [NSApp terminate:] (Objective-C, macOS).

   Each, before the process ends, first waits while another thread's crash report is being written (mng_exit_turn_hook,
   crash_log.h: an end in the middle of one left the site half a report), then:
     1. writes the reason line "[exit] <why> (code N): <reason>" on stderr: the game's log with the log on, the crash
        log's memory ring with it off;
     2. appends the same line, with the time, the program and its pid, to ~/Library/Logs/MacNativeGames/exits.log (at
        1 MiB it moves to exits.previous.log), so every end leaves a word on the disk, the log on or off;
     3. for an end nobody asked for (mng_fail, mng__fail, mng_abort, mng_exit_signal): starts the crash log
        (mng_exit_hook, which crash_log_start sets to crash_log_begin): crashes/<program>-<seconds>.txt with the game's
        whole output, this reason its last line (2b's error_reports.py sends it to the site with that line as its
        message). Without the crash log (tools, probes, an app's launcher) 1 and 2 only.
     4. for an end nobody asked for whose thread has something the player can act on: tells the player, on the screen
        (mng_exit_notice_hook, start_notice.h). That is while the game reads the player's own files (mods, a patch file),
        and when the renderer stops for want of memory or because the GPU no longer answers. Never in a signal handler.
        mng_abort then leaves out abort(): macOS answers that with a window of its own, "quit unexpectedly", its Reopen
        button on top, 2.6 s later and right over the notice (Tears of the Kingdom NS2 on 2026-12-22, Metal answering
        as on a Mac with 8 GB). The crash file is complete by then; only the host stack and macOS's report are missing.

   why: "exit-" and a short name, only [A-Za-z0-9._-], at most 20 characters (the site groups the reports by it).

   The window's close (frontend.m windowWillClose) names who asked for it, mng_close_reason(): whoever called
   mng_close_because() first (the input file's close, the test slot's watchdog, the settings page's restart, the Quit
   menu, ...), or, when nobody did, the window's close button. mng_exit_signals() (crash_log_start) gives every signal
   that would end the process with no word (SIGTERM, SIGHUP, SIGINT, SIGQUIT, SIGPIPE, SIGALRM, SIGXCPU, ...) and still
   has macOS's default action a handler that writes its reason, with the sender's pid and name, and then ends the process
   by the same signal, so the exit status is what it was. */
#ifndef MNG_EXIT_REASON_H
#define MNG_EXIT_REASON_H
#include <TargetConditionals.h>
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <limits.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if !TARGET_OS_IPHONE
#include <libproc.h>
#endif

/* crash_log.h crash_log_begin once the game's loader has started the crash log; NULL in tools, probes and launchers.
   Weak: one definition per program, wherever this header is included (Mach-O coalesces them). */
__attribute__((weak)) void (*mng_exit_hook)(const char *why);
/* crash_log.h crash_log_end: at the end of an end nobody asked for, after its reason line (the log on: the crash file
   takes what the log got since the crash) */
__attribute__((weak)) void (*mng_exit_end_hook)(void);
/* crash_log.h crash_exit_turn, before an end writes anything: another thread's crash report is finished first */
__attribute__((weak)) void (*mng_exit_turn_hook)(int failed);
/* start_notice.h: what the player reads on the screen when an end nobody asked for comes from the player's own files, from
   this Mac's memory or from a GPU that stopped answering, once the reason is on the disk; NULL otherwise. Not in a signal
   handler (mng_exit_signal). */
__attribute__((weak)) void (*mng_exit_notice_hook)(const char *reason);
/* start_notice.h: macOS shows that notice (mng_abort) */
__attribute__((weak)) int mng_exit_told;
/* Who asked the window to close (mng_close_because); NULL: nobody did, so its close button. */
__attribute__((weak)) const char *mng_close_why;
/* mng_quit has written the line of the app's end: applicationWillTerminate: (mng_quit_noted) writes no second one */
__attribute__((weak)) int mng_quit_recorded;
/* an end has written its reason: the atexit catch-all (mng_exit_watch) writes no second one */
__attribute__((weak)) int mng_exit_named;
/* the game's window runs (mng_game_window_runs): an exit() that names no reason is then an end nobody asked for */
__attribute__((weak)) int mng_exit_in_game;
/* the window closed with no reason named and no key or click being handled (mng_window_close_reason): an end nobody
   asked for, which the crash log takes (mng_window_closed, mng_quit_noted) */
__attribute__((weak)) int mng_close_unasked;

#define MNG_EXIT_LEDGER_MAX (1 << 20)

/* Who opened this game: "user" from its launcher, another name for a test run, NULL for a tool or a probe. Pokemon Scarlet
   and Violet's launcher and runtime write PSV_ where the others write TOTK_. */
static inline const char *mng_slot_owner(void) {
    const char *owner = getenv("TOTK_SLOT_OWNER");
    return owner && *owner ? owner : getenv("PSV_SLOT_OWNER");
}

/* async-signal-safe string building */
static inline void mng_exit_cat(char *dst, size_t cap, size_t *n, const char *s) {
    for (; s && *s && *n + 1 < cap; s++) dst[(*n)++] = *s;
    dst[*n] = 0;
}
static inline void mng_exit_num(char *dst, size_t cap, size_t *n, long long v) {
    char b[24]; int k = sizeof b; unsigned long long u = v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;
    do { b[--k] = (char)('0' + u % 10); u /= 10; } while (u && k > 1);
    if (v < 0) b[--k] = '-';
    for (; k < (int)sizeof b && *n + 1 < cap; k++) dst[(*n)++] = b[k];
    dst[*n] = 0;
}
static inline void mng_exit_two(char *dst, size_t cap, size_t *n, unsigned v) {
    char b[3] = {(char)('0' + v / 10 % 10), (char)('0' + v % 10), 0};
    mng_exit_cat(dst, cap, n, b);
}
/* UTC, 2026-12-13T14:28:24Z, from the seconds alone (gmtime may take a lock; this is arithmetic) */
static inline void mng_exit_time(char *dst, size_t cap, size_t *n, long long t) {
    long long days = t / 86400, s = t % 86400;
    if (s < 0) { s += 86400; days--; }
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1,
             m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    mng_exit_num(dst, cap, n, y); mng_exit_cat(dst, cap, n, "-"); mng_exit_two(dst, cap, n, m);
    mng_exit_cat(dst, cap, n, "-"); mng_exit_two(dst, cap, n, d); mng_exit_cat(dst, cap, n, "T");
    mng_exit_two(dst, cap, n, (unsigned)(s / 3600)); mng_exit_cat(dst, cap, n, ":");
    mng_exit_two(dst, cap, n, (unsigned)(s / 60 % 60)); mng_exit_cat(dst, cap, n, ":");
    mng_exit_two(dst, cap, n, (unsigned)(s % 60)); mng_exit_cat(dst, cap, n, "Z");
}

/* "[exit] <why> (code N): <reason>\n" */
static inline size_t mng_exit_line(char *dst, size_t cap, int code, const char *why, const char *reason) {
    size_t n = 0;
    mng_exit_cat(dst, cap, &n, "[exit] "); mng_exit_cat(dst, cap, &n, why && *why ? why : "exit-unnamed");
    if (code == INT_MIN) mng_exit_cat(dst, cap, &n, ": ");   /* exit()'s code is not known to an atexit handler */
    else { mng_exit_cat(dst, cap, &n, " (code "); mng_exit_num(dst, cap, &n, code); mng_exit_cat(dst, cap, &n, "): "); }
    mng_exit_cat(dst, cap, &n, reason && *reason ? reason : "(no reason given)");
    if (n + 2 > cap) n = cap - 2;
    dst[n++] = '\n'; dst[n] = 0;
    return n;
}

/* ~/Library/Logs/MacNativeGames/exits.log: one line per end, every game; async-signal-safe (getenv reads environ) */
static inline void mng_exit_ledger(const char *line, size_t len) {
    const char *home = getenv("HOME");
    if (!home || !*home) return;
    char dir[PATH_MAX], path[PATH_MAX], old[PATH_MAX], rec[1400];
    size_t n = 0;
    mng_exit_cat(dir, sizeof dir, &n, home);
    static const char *const parts[] = {"/Library", "/Logs", "/MacNativeGames"};
    for (unsigned i = 0; i < 3; i++) { mng_exit_cat(dir, sizeof dir, &n, parts[i]); mkdir(dir, 0755); }
    n = 0; mng_exit_cat(path, sizeof path, &n, dir); mng_exit_cat(path, sizeof path, &n, "/exits.log");
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > MNG_EXIT_LEDGER_MAX) {   /* keep it small: the last 1 to 2 MiB */
        n = 0; mng_exit_cat(old, sizeof old, &n, dir); mng_exit_cat(old, sizeof old, &n, "/exits.previous.log");
        close(fd);
        rename(path, old);
        fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd < 0) return;
    }
    const char *prog = getprogname();
    n = 0;
    mng_exit_time(rec, sizeof rec, &n, (long long)time(NULL)); mng_exit_cat(rec, sizeof rec, &n, " ");
    mng_exit_cat(rec, sizeof rec, &n, prog && *prog ? prog : "?"); mng_exit_cat(rec, sizeof rec, &n, "[");
    mng_exit_num(rec, sizeof rec, &n, (long long)getpid()); mng_exit_cat(rec, sizeof rec, &n, "] ");
    for (size_t i = 0; i < len && n + 1 < sizeof rec; i++) rec[n++] = line[i];
    if (n && rec[n - 1] != '\n') { if (n + 1 >= sizeof rec) n = sizeof rec - 2; rec[n++] = '\n'; }
    write(fd, rec, n);
    close(fd);
}

/* The line on stderr, then the ledger, then (an end nobody asked for) the crash log. */
static inline void mng_exit_turn(int failed) {
    void (*turn)(int) = __atomic_load_n(&mng_exit_turn_hook, __ATOMIC_ACQUIRE);
    if (turn) turn(failed);
}
static inline void mng_exit_record(int code, const char *why, const char *reason, int failed) {
    mng_exit_turn(failed);
    __atomic_store_n(&mng_exit_named, 1, __ATOMIC_RELEASE);
    /* a stderr nobody reads any more (a closed pipe) returns EPIPE here instead of ending the process before the ledger
       has the line, also in a program that never called mng_exit_signals; the process ends right after, so SIGPIPE stays
       blocked */
    sigset_t pipe_only;
    sigemptyset(&pipe_only);
    sigaddset(&pipe_only, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_only, NULL);
    char line[1200];
    size_t n = mng_exit_line(line, sizeof line, code, why, reason);
    mng_exit_ledger(line, n);
    write(2, line, n);
    void (*hook)(const char *) = __atomic_load_n(&mng_exit_hook, __ATOMIC_ACQUIRE);
    if (failed && hook) {
        /* the crash log's reader thread copies stderr into its ring: give it the line before the ring is written out */
        struct timespec ts = {0, 20 * 1000 * 1000};
        nanosleep(&ts, NULL);
        struct stat before, after;
        int had = fstat(2, &before) == 0;
        hook(why && *why ? why : "exit-unnamed");
        /* the crash log put its file on stderr (the log was off): the line once more after its "--- crash ---" mark, in
           case the ring had not taken it yet; with the log on stderr is still the log, which has it */
        if (had && fstat(2, &after) == 0 && (after.st_ino != before.st_ino || after.st_dev != before.st_dev)) write(2, line, n);
    }
    void (*end)(void) = __atomic_load_n(&mng_exit_end_hook, __ATOMIC_ACQUIRE);
    if (failed && end) end();
}

__attribute__((format(printf, 3, 0))) static inline void mng_exit_vtext(char *dst, size_t cap, const char *fmt, va_list ap) {
    if (!fmt) { dst[0] = 0; return; }
    vsnprintf(dst, cap, fmt, ap);
    for (char *c = dst; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';   /* one line */
}

#define MNG_EXIT_BODY(failed)                                                                                           \
    char text_[1000];                                                                                                   \
    va_list ap_;                                                                                                        \
    va_start(ap_, fmt);                                                                                                 \
    mng_exit_vtext(text_, sizeof text_, fmt, ap_);                                                                      \
    va_end(ap_);                                                                                                        \
    fflush(stdout);                                                                                                     \
    fflush(stderr);                                                                                                     \
    mng_exit_record(code, why, text_, failed);                                                                          \
    void (*tell_)(const char *) = __atomic_load_n(&mng_exit_notice_hook, __ATOMIC_ACQUIRE);                             \
    if ((failed) && tell_) tell_(text_)

__attribute__((noreturn, format(printf, 3, 4))) static inline void mng_exit(int code, const char *why, const char *fmt, ...) {
    MNG_EXIT_BODY(0);
    exit(code);
}
__attribute__((noreturn, format(printf, 3, 4))) static inline void mng__exit(int code, const char *why, const char *fmt, ...) {
    MNG_EXIT_BODY(0);
    _exit(code);
}
__attribute__((noreturn, format(printf, 3, 4))) static inline void mng_fail(int code, const char *why, const char *fmt, ...) {
    MNG_EXIT_BODY(1);
    exit(code);
}
__attribute__((noreturn, format(printf, 3, 4))) static inline void mng__fail(int code, const char *why, const char *fmt, ...) {
    MNG_EXIT_BODY(1);
    _exit(code);
}
__attribute__((noreturn, format(printf, 2, 3))) static inline void mng_abort(const char *why, const char *fmt, ...) {
    int code = 128 + SIGABRT;
    MNG_EXIT_BODY(1);
    if (__atomic_load_n(&mng_exit_told, __ATOMIC_ACQUIRE)) _exit(code);
    abort();
}
/* The game's window closed (windowWillClose:, after mng_window_close_reason): code 0 through _exit(), why exit-close; an
   end nobody asked for when nobody named a reason and no key or click closed it. */
__attribute__((noreturn, format(printf, 1, 2))) static inline void mng_window_closed(const char *fmt, ...) {
    int code = 0;
    const char *why = "exit-close";
    MNG_EXIT_BODY(__atomic_load_n(&mng_close_unasked, __ATOMIC_ACQUIRE));
    _exit(code);
}
#undef MNG_EXIT_BODY

/* In a signal handler: no stdio, no malloc. */
__attribute__((noreturn)) static inline void mng_exit_signal(int code, const char *why, const char *text) {
    mng_exit_record(code, why, text, 1);
    _exit(code);
}

/* Name who asks the window to close, before asking; the first name stays (the close it started is the one that runs). */
static inline void mng_close_because(const char *who) {
    const char *none = NULL;
    __atomic_compare_exchange_n(&mng_close_why, &none, who, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
static inline const char *mng_close_reason(void) {
    const char *who = __atomic_load_n(&mng_close_why, __ATOMIC_ACQUIRE);
    return who ? who : "nobody named a reason";
}

/* Append the functions this was called from, innermost first, leaving out those up to the last one of `past`. */
static inline void mng_exit_callers(char *text, size_t cap, size_t *n, const char *past) {
    void *frames[40];
    const char *names[40];
    int k = backtrace(frames, 40), from = 1;
    for (int i = 1; i < k; i++) {
        Dl_info d;
        names[i] = NULL;
        if (!dladdr(frames[i], &d)) continue;
        names[i] = d.dli_sname ? d.dli_sname : d.dli_fname ? strrchr(d.dli_fname, '/') : NULL;
        if (names[i] && strstr(names[i], past)) from = i + 1;
    }
    for (int i = from; i < k; i++) {
        if (!names[i]) continue;
        mng_exit_cat(text, cap, n, " ");
        mng_exit_cat(text, cap, n, names[i][0] == '/' ? names[i] + 1 : names[i]);
    }
}
/* The catch-all: an exit() that came through none of the above (a return from main, a library's exit(), AppKit's
   terminate: when mng_quit_watch was not set) still writes a line, naming the functions that called exit(). The code
   exit() was given is not known here. crash_log_start sets it for a game; a launcher's main calls it first. */
static inline void mng_exit_unnamed(void) {
    mng_exit_turn(0);   /* the last of the atexit handlers: the process ends right after it */
    if (__atomic_load_n(&mng_exit_named, __ATOMIC_ACQUIRE)) return;
    char text[700];
    size_t n = 0;
    mng_exit_cat(text, sizeof text, &n, "main returned or exit() was called with no reason line; the callers:");
    mng_exit_callers(text, sizeof text, &n, "mng_exit_unnamed");
    /* in the game (its window runs) nobody asked for this end: the crash log takes it; a tool's or probe's end is a line */
    mng_exit_record(INT_MIN, "exit-unnamed", text, __atomic_load_n(&mng_exit_in_game, __ATOMIC_ACQUIRE));
}
static inline void mng_exit_watch(void) {
    static int watching;
    if (watching++) return;
    atexit(mng_exit_unnamed);
}

/* AppKit's own end (terminate:, which ends in exit()): macOS ending the app (the Dock's Quit, logout, shutdown, an
   Apple event from another app) writes its line; an end through mng_quit has written its own already. terminate:
   closes the app's windows after this notification (windowWillClose: runs with an event of AppKit's own, type 13), so
   the close is named here: it is the quit's, not one nobody asked for (players' quits came to the site as crashes,
   2026-12-14). */
#define MNG_MACOS_QUIT "macOS asked the app to quit (the Dock's or menu's Quit, logout, shutdown, or an Apple event from " \
                       "another app)"
static inline void mng_quit_noted(void) {
    if (__atomic_load_n(&mng_quit_recorded, __ATOMIC_ACQUIRE)) return;
    const char *who = __atomic_load_n(&mng_close_why, __ATOMIC_ACQUIRE);
    if (who) {   /* an app that ends with its last window (applicationShouldTerminateAfterLastWindowClosed:) */
        char text[400];
        snprintf(text, sizeof text, "the window closed (%s), and the app ends with its last window", who);
        mng_exit_record(0, "exit-close", text, __atomic_load_n(&mng_close_unasked, __ATOMIC_ACQUIRE));
        return;
    }
    mng_close_because(MNG_MACOS_QUIT);
    mng_exit_record(0, "exit-macos-quit", MNG_MACOS_QUIT, 0);
}

#if !TARGET_OS_IPHONE
/* The signals that end a process with no word. Each gets a handler that writes the reason and ends the process by the
   same signal; only those still at macOS's default action (a runtime's own handler, or an ignore from nohup, stays).
   asked: a request to end from someone (a terminal, kill, another program); it is a failure (the crash log, the site)
   only while a game window runs: in a tool mode it is a cancel (packaging's pipeline-archive and seed-shaders runs get
   the build's SIGINT when the player stops the build, tools/builder_jobs/build_job.py). loginwindow's SIGTERM is never
   one: the session ends. The rest always fail. */
__attribute__((unused)) static const struct { int sig; const char *name, *why, *what; int asked; } mng_exit_signal_table[] = {
    {SIGHUP, "SIGHUP", "exit-sighup", "the terminal it ran in went away", 1},
    {SIGINT, "SIGINT", "exit-sigint", "interrupted (Control-C in its terminal, or a build stopped)", 1},
    {SIGQUIT, "SIGQUIT", "exit-sigquit", "asked to quit with a core dump (Control-\\ in its terminal)", 1},
    {SIGEMT, "SIGEMT", "exit-sigemt", "an emulator trap", 0},
    {SIGSYS, "SIGSYS", "exit-sigsys", "a bad system call", 0},
    {SIGALRM, "SIGALRM", "exit-sigalrm", "an alarm timer went off with nobody to take it", 0},
    {SIGTERM, "SIGTERM", "exit-sigterm", "asked to end (kill, Activity Monitor's Quit, another program)", 1},
    {SIGXCPU, "SIGXCPU", "exit-sigxcpu", "over its CPU time limit", 0},
    {SIGXFSZ, "SIGXFSZ", "exit-sigxfsz", "over its file size limit", 0},
    {SIGVTALRM, "SIGVTALRM", "exit-sigvtalrm", "a virtual timer went off with nobody to take it", 0},
    {SIGPROF, "SIGPROF", "exit-sigprof", "a profiling timer went off with nobody to take it", 0},
    {SIGUSR1, "SIGUSR1", "exit-sigusr1", "a user signal 1 nobody takes", 0},
    {SIGUSR2, "SIGUSR2", "exit-sigusr2", "a user signal 2 nobody takes", 0},
};

static inline void mng_exit_on_signal(int sig, siginfo_t *info, void *context) {
    (void)context;
    /* Called while another handler is the signal's: a library that put its own in front of this one (mng_exit_signals
       found the signal at macOS's default and gave it this one first) and passes each signal it takes on to the handler
       it replaced. The signal was taken: nothing to record, nothing ends. .NET NativeAOT does so with SIGUSR1, its
       thread-suspension signal on macOS, at every GC: OoT's write-proof analyzer (oot_write_proof.dylib, which the game
       loads during the opening movie, nvn_raw_write_auto.inc) ended the game with "exit-sigusr1 ... the game itself" at
       the movie's frame 188 (2026-12-13; 4 threads calling that library for 0.6 s passed SIGUSR1 on 271 times, macOS
       handed it here 0 times). Only while this is the handler did nobody else take the signal. */
    struct sigaction now;
    if (!sigaction(sig, NULL, &now) && now.sa_sigaction != mng_exit_on_signal) return;
    /* The default action back at once, as SA_RESETHAND would have put it: that flag is not used, since the handler it
       resets is what tells a signal from macOS from one passed on (above) */
    struct sigaction dfl;
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, NULL);
    unsigned i = 0, count = sizeof mng_exit_signal_table / sizeof mng_exit_signal_table[0];
    while (i < count && mng_exit_signal_table[i].sig != sig) i++;
    char text[400];
    size_t n = 0;
    mng_exit_cat(text, sizeof text, &n, i < count ? mng_exit_signal_table[i].name : "a signal");
    mng_exit_cat(text, sizeof text, &n, " (");
    mng_exit_num(text, sizeof text, &n, sig);
    mng_exit_cat(text, sizeof text, &n, "): ");
    mng_exit_cat(text, sizeof text, &n, i < count ? mng_exit_signal_table[i].what : "");
    int session = 0;   /* macOS ends the session: the player logs out, restarts or shuts down (the site's report 260, 2026-12-15) */
    if (info && info->si_pid > 0) {   /* who sent it: its pid and program name */
        char who[2 * MAXCOMLEN + 1] = "";
        mng_exit_cat(text, sizeof text, &n, "; sent by pid ");
        mng_exit_num(text, sizeof text, &n, (long long)info->si_pid);
        if (proc_name(info->si_pid, who, sizeof who) > 0) {
            mng_exit_cat(text, sizeof text, &n, " (");
            mng_exit_cat(text, sizeof text, &n, who);
            mng_exit_cat(text, sizeof text, &n, ")");
            session = sig == SIGTERM && !strcmp(who, "loginwindow");
            if (session) mng_exit_cat(text, sizeof text, &n, ": the Mac logs out, restarts or shuts down");
        }
        if (info->si_pid == getpid()) mng_exit_cat(text, sizeof text, &n, ", the game itself");
    }
    int failed = !session && (!(i < count && mng_exit_signal_table[i].asked) || __atomic_load_n(&mng_exit_in_game, __ATOMIC_ACQUIRE));
    mng_exit_record(128 + sig, i < count ? mng_exit_signal_table[i].why : "exit-signal", text, failed);
    /* The default action is back (above) and SA_NODEFER left the signal unblocked: this ends the process as the signal
       would have, so the exit status is the same as before */
    raise(sig);
    _exit(128 + sig);
}

/* SIGPIPE ends nothing: a write to a pipe or socket whose other end is gone fails with EPIPE, and its caller answers that
   as any other failed write. macOS sends the signal as well, to the process and not to the thread that wrote, and by
   default it ends the program: a game ended so 0.7 s after its start, and nothing could say which write it was (the
   site's report 1930, 2026-12-26). A handler and not SIG_IGN: a child program would inherit SIG_IGN, a handler goes back
   to the default there. Said once; the write below may itself raise SIGPIPE, which then finds it said. */
static inline void mng_broken_pipe(int sig) {
    (void)sig;
    static int said;
    if (__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED)) return;
    const int was = errno;
    static const char line[] = "[pipe] SIGPIPE: a write to a pipe or socket nobody reads failed; the program goes on\n";
    write(2, line, sizeof line - 1);
    errno = was;
}

static inline void mng_exit_signals(void) {
    struct sigaction pipe_now;
    if (!sigaction(SIGPIPE, NULL, &pipe_now) && !(pipe_now.sa_flags & SA_SIGINFO) && pipe_now.sa_handler == SIG_DFL) {
        struct sigaction a;
        memset(&a, 0, sizeof a);
        a.sa_handler = mng_broken_pipe;
        a.sa_flags = SA_ONSTACK | SA_RESTART;
        sigemptyset(&a.sa_mask);
        sigaction(SIGPIPE, &a, NULL);
    }
    for (unsigned i = 0; i < sizeof mng_exit_signal_table / sizeof mng_exit_signal_table[0]; i++) {
        struct sigaction now;
        if (sigaction(mng_exit_signal_table[i].sig, NULL, &now) || (now.sa_flags & SA_SIGINFO) || now.sa_handler != SIG_DFL)
            continue;
        struct sigaction a;
        memset(&a, 0, sizeof a);
        a.sa_sigaction = mng_exit_on_signal;
        a.sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK;   /* no SA_RESETHAND: mng_exit_on_signal */
        sigemptyset(&a.sa_mask);
        sigaction(mng_exit_signal_table[i].sig, &a, NULL);
    }
}
#else
static inline void mng_exit_signals(void) {}
#endif
#endif

/* The AppKit part, for an Objective-C file on macOS that imports AppKit (or Cocoa): its own guard, so a file that
   included this header before its AppKit import still gets it from a later include. */
#if defined(__OBJC__) && TARGET_OS_OSX && defined(APPKIT_EXTERN) && !defined(MNG_EXIT_REASON_APPKIT_H)
#define MNG_EXIT_REASON_APPKIT_H
/* AppKit is in this file (APPKIT_EXTERN), but maybe only part of it: GameController defines APPKIT_EXTERN without the
   window classes (an input probe that builds gamepad.m and input.c as one file, games/odyssey/tests/test_input.py), and
   AppKit's headers define no macro to tell. The few headers these use, each imported once (a no-op after Cocoa.h). */
#import <AppKit/NSApplication.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSWindow.h>
/* An AppKit app's end through terminate: (its delegate's applicationWillTerminate: and the rest run); for a file that
   imports AppKit before this header. */
__attribute__((noreturn, format(printf, 2, 3))) static inline void mng_quit(const char *why, const char *fmt, ...) {
    char text[1000];
    va_list ap;
    va_start(ap, fmt);
    mng_exit_vtext(text, sizeof text, fmt, ap);
    va_end(ap);
    fflush(stdout);
    fflush(stderr);
    /* terminate: closes the windows: their close is this quit's (mng_quit_noted) */
    static char closing[1100];
    snprintf(closing, sizeof closing, "the app quit (%s): %s", why ? why : "", text);
    mng_close_because(closing);
    mng_exit_record(0, why, text, 0);
    __atomic_store_n(&mng_quit_recorded, 1, __ATOMIC_RELEASE);
    [NSApp terminate:nil];
    exit(0);   /* terminate: does not return; were it to, end here as it would have */
}
/* macOS saves an app's windows and opens them again at its next start; when the app crashed in its first seconds, it asks
   at every later start until somebody answers: "The last time you opened ..., it unexpectedly quit while reopening windows.
   Do you want to try to reopen its windows again?". It asks inside [NSApp run]: the game plays on behind the question, but
   its close button, its menu, Command-Q and a test's close command do nothing (2026-12-22; five starts of a player's game
   crashed with it up). A game has nothing to open again (macOS never put back a window the player had moved), so AppKit
   leaves what it saved alone and asks nothing. NSWindow.restorable = NO does not help: the question is about what is
   already saved. tests/test_windows_not_reopened.py */
static inline void mng_windows_not_reopened(void) {
    [[NSUserDefaults standardUserDefaults] registerDefaults:@{@"ApplePersistenceIgnoreState": @YES}];
}
/* Before [NSApp run] (tests/test_exit_reasons.py checks every one): AppKit's terminate: writes its line, and macOS does not
   ask about the windows of an earlier start. */
static inline void mng_quit_watch(void) {
    static int watching;
    if (watching++) return;
    mng_windows_not_reopened();
    [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationWillTerminateNotification object:nil queue:nil
                                                  usingBlock:^(NSNotification *note) { (void)note; mng_quit_noted(); }];
}
/* The menu's Quit, by the mouse or by Command-Q: every frontend's item sends its window performClose:, and AppKit says so
   just before (tests/test_exit_reasons.py checks the items). Until 2026-12-22 the reason was read off AppKit's current
   event, which is an old one while a menu's action runs (the menu is gone by then), so a quit was sent to the site as a
   crash: 92 of its reports are a window closed by neither a key nor a click, 29 of them since 1.2.6. */
static inline void mng_menu_quit_watch(void) {
    static int watching;
    if (watching++) return;
    [[NSNotificationCenter defaultCenter] addObserverForName:NSMenuWillSendActionNotification object:nil queue:nil
                                                  usingBlock:^(NSNotification *note) {
        NSMenuItem *item = note.userInfo[@"MenuItem"];
        if (item.action == @selector(performClose:)) mng_close_because("the menu's Quit");
    }];
}
/* The game's frontend, before its [NSApp run]: AppKit's terminate: writes its line, the menu's Quit names itself, and an
   exit() that names no reason from here on is an end nobody asked for (mng_exit_unnamed starts the crash log). */
static inline void mng_game_window_runs(void) {
    mng_quit_watch();
    mng_menu_quit_watch();
    __atomic_store_n(&mng_exit_in_game, 1, __ATOMIC_RELEASE);
}
/* The window's close (windowWillClose:): who asked (mng_close_because), or else what AppKit was handling when it closed: a
   key or a click (on the window's close button or not). The button's and a key's close run inside that event's handling,
   so the event is the one that closed it. Any other event is only the last one AppKit took and closed nothing: the
   functions the close came through say who did. */
static inline const char *mng_window_close_reason(NSWindow *closing) {
    const char *who = __atomic_load_n(&mng_close_why, __ATOMIC_ACQUIRE);
    if (who) return who;
    static char text[900];
    NSEvent *e = NSApp.currentEvent;
    if (!e) snprintf(text, sizeof text, "nobody named a reason, and AppKit was handling no event");
    else if (e.type == NSEventTypeKeyDown || e.type == NSEventTypeKeyUp) {
        const char *key = e.charactersIgnoringModifiers.UTF8String;
        NSEventModifierFlags m = e.modifierFlags;
        snprintf(text, sizeof text, "nobody named a reason; AppKit was handling a key %s: %s%s%s%s%s", e.type == NSEventTypeKeyDown ? "down" : "up",
                 (m & NSEventModifierFlagControl) ? "Control-" : "", (m & NSEventModifierFlagOption) ? "Option-" : "",
                 (m & NSEventModifierFlagShift) ? "Shift-" : "", (m & NSEventModifierFlagCommand) ? "Command-" : "", key && *key ? key : "?");
    } else if (e.type == NSEventTypeLeftMouseDown || e.type == NSEventTypeLeftMouseUp) {
        NSButton *button = [closing standardWindowButton:NSWindowCloseButton];
        BOOL on = button && e.window == closing && NSPointInRect([button convertPoint:e.locationInWindow fromView:nil], button.bounds);
        snprintf(text, sizeof text, "nobody named a reason; AppKit was handling a click %s the window's close button", on ? "on" : "not on");
    } else
        snprintf(text, sizeof text, "nobody named a reason; AppKit was handling an event of type %ld", (long)e.type);
    BOOL user = e && (e.type == NSEventTypeKeyDown || e.type == NSEventTypeKeyUp || e.type == NSEventTypeLeftMouseDown ||
                      e.type == NSEventTypeLeftMouseUp);
    if (!user) {
        __atomic_store_n(&mng_close_unasked, 1, __ATOMIC_RELEASE);
        size_t n = strlen(text);
        mng_exit_cat(text, sizeof text, &n, "; the callers:");
        mng_exit_callers(text, sizeof text, &n, "[NSWindow ");
    }
    return text;
}
#endif
