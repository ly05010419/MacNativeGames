/* A crash's whole story in one file, for the site's crash log (user 2026-12-13: "奔溃错误 也发送到网站来， log要全
   方便我们优化和改进"). Included once by every loader.c (the shared one and the games' own).

   The game's log is off for players (the app's launcher sends stdout / stderr to /dev/null unless TOTK_DEBUG_LOG: log
   writes once lined up with long frames, 2026-10-23). crash_log_start(), where the crash handlers are installed, then
   joins stdout and stderr to a pipe that one thread copies into a ring in memory (CRASH_RING bytes; nothing touches the
   disk, the pages are used only as the output fills them). The pipe's write end does not block: were the thread ever
   behind, a line would be lost rather than a game thread held up. With the log on (stderr a file) it only notes the
   log's path.

   crash_log_begin(why) is the first thing a real crash does (the signal handler where its report starts, abort_report):
   it creates ~/Library/Logs/MacNativeGames/crashes/<program>-<seconds>.txt, writes a header, the ring (the game's output
   so far, oldest first) and what is still in the pipe, then puts the file on stderr, so the handler's report that
   follows (fault, registers, the guest module and offset, the frames) goes into it too. With the log on, the file holds
   the header and the log's path, and the report goes on into the log as before. Only open / write / read / fcntl / dup2
   run at the crash (async-signal-safe); the path is made at the start.

   MNG Launcher sends each file once, with macOS's own report of the crash (the .ips in DiagnosticReports), unless the player
   turned crash reports off (tools/builder_jobs/crash_reports.py). Nothing here on iPhone / iPad. */
#ifndef MNG_CRASH_LOG_H
#define MNG_CRASH_LOG_H
#include <TargetConditionals.h>
#include "exit_reason.h"   /* every way out says why; an end nobody asked for starts this log (mng_exit_hook) */
#if TARGET_OS_IPHONE
static inline void crash_log_start(void) {}
static inline void crash_log_begin(const char *why) { (void)why; }
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CRASH_RING (8u << 20)
static char *crash_ring;
static uint64_t crash_ring_head;          /* bytes ever written; the ring holds the last CRASH_RING of them */
static int crash_pipe = -1;               /* the pipe's read end, ring mode only */
static char crash_dir[PATH_MAX];
static char crash_log_file[PATH_MAX];     /* stderr's file with the log on */
static char crash_program[64];
static char crash_owner[32];            /* TOTK_SLOT_OWNER: a test run's crash is not sent (error_reports.py) */

static void *crash_ring_reader(void *arg) {
    (void)arg;
    char buf[65536];
    for (;;) {
        ssize_t n = read(crash_pipe, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return NULL;
        uint64_t h = __atomic_load_n(&crash_ring_head, __ATOMIC_RELAXED);
        for (ssize_t i = 0; i < n;) {
            size_t at = (size_t)((h + (uint64_t)i) % CRASH_RING), room = CRASH_RING - at, part = (size_t)(n - i) < room ? (size_t)(n - i) : room;
            memcpy(crash_ring + at, buf + i, part);
            i += (ssize_t)part;
        }
        __atomic_store_n(&crash_ring_head, h + (uint64_t)n, __ATOMIC_RELEASE);
    }
}

static void crash_log_begin(const char *why);

static void crash_log_start(void) {
    static int started;
    if (started++) return;
    /* exit_reason.h: an end nobody asked for (mng_fail, mng_abort, a signal's) writes its reason here; signals that would
       end the game with no word get a handler; an exit() that names no reason still writes a line */
    __atomic_store_n(&mng_exit_hook, crash_log_begin, __ATOMIC_RELEASE);
    mng_exit_signals();
    mng_exit_watch();
    const char *home = getenv("HOME"), *prog = getprogname();
    if (!home || !*home) return;
    snprintf(crash_program, sizeof crash_program, "%s", prog && *prog ? prog : "game");
    const char *owner = getenv("TOTK_SLOT_OWNER");
    snprintf(crash_owner, sizeof crash_owner, "%s", owner ? owner : "");
    snprintf(crash_dir, sizeof crash_dir, "%s/Library", home);
    for (const char *const *d = (const char *const[]){"/Logs", "/MacNativeGames", "/crashes", NULL}; mkdir(crash_dir, 0755), *d; d++)
        strlcat(crash_dir, *d, sizeof crash_dir);
    struct stat err, null;
    if (fstat(2, &err) != 0) return;
    if (S_ISREG(err.st_mode)) { if (fcntl(2, F_GETPATH, crash_log_file) == -1) crash_log_file[0] = 0; return; }
    if (stat("/dev/null", &null) != 0 || !S_ISCHR(err.st_mode) || err.st_rdev != null.st_rdev) return;   /* a terminal, a pipe: left alone */
    int p[2];
    if (pipe(p) != 0) return;
    crash_ring = (char *)malloc(CRASH_RING);
    if (!crash_ring) { close(p[0]); close(p[1]); return; }
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK);   /* a full pipe drops a line, never holds a game thread up */
    crash_pipe = p[0];
    pthread_t t;
    if (pthread_create(&t, NULL, crash_ring_reader, NULL) != 0) { close(p[0]); close(p[1]); crash_pipe = -1; return; }
    pthread_detach(t);
    fflush(stdout); fflush(stderr);
    dup2(p[1], 1);
    dup2(p[1], 2);
    close(p[1]);
    setvbuf(stdout, NULL, _IOLBF, 0);   /* lines reach the ring as they are printed, as they reached the log file */
}

static void crash_put(int fd, const char *s) { if (s) write(fd, s, strlen(s)); }

static void crash_put_u64(int fd, uint64_t v) {
    char b[24]; int n = sizeof b;
    do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v && n);
    write(fd, b + n, sizeof b - (size_t)n);
}

static void crash_log_begin(const char *why) {
    static int begun;
    if (__atomic_fetch_add(&begun, 1, __ATOMIC_SEQ_CST) || !crash_dir[0]) return;
    char path[PATH_MAX]; size_t n = 0;
    uint64_t now = (uint64_t)time(NULL);
    char num[24]; int k = sizeof num; uint64_t v = now;
    do { num[--k] = (char)('0' + v % 10); v /= 10; } while (v && k);
    for (const char *parts[] = {crash_dir, "/", crash_program, "-", NULL}, **q = parts; *q; q++)
        for (const char *c = *q; *c && n < sizeof path - 40; c++) path[n++] = *c;
    for (int i = k; i < (int)sizeof num; i++) path[n++] = num[i];
    memcpy(path + n, ".txt", 5);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) return;
    crash_put(fd, "MNG crash report 1\nprogram: "); crash_put(fd, crash_program);
    crash_put(fd, "\nwhy: "); crash_put(fd, why);
    crash_put(fd, "\ntime: "); crash_put_u64(fd, now);
    if (crash_owner[0]) { crash_put(fd, "\nowner: "); crash_put(fd, crash_owner); }
    if (crash_log_file[0]) {   /* the log is on: the report goes on into it */
        crash_put(fd, "\nlog: "); crash_put(fd, crash_log_file); crash_put(fd, "\n");
        close(fd);
        return;
    }
    uint64_t head = __atomic_load_n(&crash_ring_head, __ATOMIC_ACQUIRE);
    crash_put(fd, "\noutput: "); crash_put_u64(fd, head); crash_put(fd, head > CRASH_RING ? " bytes, the last 8 MiB below\n" : " bytes, all below\n");
    crash_put(fd, "--- output ---\n");
    if (crash_ring && head) {
        uint64_t from = head > CRASH_RING ? head - CRASH_RING : 0;
        size_t at = (size_t)(from % CRASH_RING), len = (size_t)(head - from);
        size_t first = len < CRASH_RING - at ? len : CRASH_RING - at;
        write(fd, crash_ring + at, first);
        if (len > first) write(fd, crash_ring, len - first);
    }
    if (crash_pipe >= 0) {   /* what the reader has not taken yet */
        int fl = fcntl(crash_pipe, F_GETFL);
        if (fl != -1 && fcntl(crash_pipe, F_SETFL, fl | O_NONBLOCK) != -1) {
            char buf[4096]; ssize_t r;
            while ((r = read(crash_pipe, buf, sizeof buf)) > 0) write(fd, buf, (size_t)r);
        }
    }
    crash_put(fd, "--- crash ---\n");
    dup2(fd, 2);   /* the handler's report follows into the file */
    dup2(fd, 1);
    close(fd);
}
#endif
#endif
