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
   follows (fault, registers, the guest module and offset, the frames) goes into it too. With the log on, the report
   goes on into the log as before, and the file is still whole by itself: it takes the log's end (the last CRASH_RING
   bytes) at the crash, and at the process's end (mng_exit_end_hook, crash_log_end) all the log got since, the report
   and the reason line. It used to hold only the log's path, read when the Launcher sent it, minutes later: by then the
   player had started the game again, the launcher had made a new log, and five reports went to the site with another
   run's output and no crash in it (2026-12-14). Only open / write / read / pread / fstat / fcntl / dup2 run at the
   crash (async-signal-safe); the path is made at the start, and the log is opened for reading there.

   The header also says what the game was doing (2026-12-13, the site's first crash reports needed a second run to tell):
   how long it had run, the crashing thread (name, id, main or not), the process's memory (footprint, its peak, the
   Mac's free memory) and every graphics-*.txt setting the player picked (the folder of TOTK_CONTROLS, where all games
   keep them). Only Mach calls, open / read and the thread's own name: nothing that allocates or locks.

   MNG Launcher sends each file once, with macOS's own report of the crash (the .ips in DiagnosticReports), unless the player
   turned crash reports off (tools/builder_jobs/crash_reports.py). Nothing here on iPhone / iPad. */
#ifndef MNG_CRASH_LOG_H
#define MNG_CRASH_LOG_H
#include <TargetConditionals.h>
#include "exit_reason.h"   /* every way out says why; an end nobody asked for starts this log (mng_exit_hook) */
#if TARGET_OS_IPHONE
static inline void crash_log_start(void) {}
static inline void crash_log_begin(const char *why) { (void)why; }
static inline void crash_log_end(void) {}
#else
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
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
static int crash_log_read = -1;           /* that file, opened for reading at the start (log mode) */
static int crash_file = -1;               /* the crash file, kept open for crash_log_end (log mode) */
static uint64_t crash_log_copied;         /* the log's bytes the crash file has (log mode) */
static char crash_program[64];
static char crash_owner[32];            /* TOTK_SLOT_OWNER: a test run's crash is not sent (error_reports.py) */
static char crash_settings[PATH_MAX];   /* the settings folder (TOTK_CONTROLS's), with a trailing slash */
static uint64_t crash_started_ns;
/* every graphics setting file the games write (settings panels, 2026-12-13 grep of games/ and shared/) */
static const char *const crash_setting_files[] = {
    "graphics-output.txt", "graphics-canvas.txt", "graphics-resolution.txt", "graphics-output-size.txt",
    "graphics-window-res.txt", "graphics-aspect.txt", "graphics-overlay.txt", "graphics-frame.txt", "graphics-profile.txt",
    "graphics-mfx-target.txt", "graphics-effects.txt", "graphics-lod.txt", "graphics-far.txt", "graphics-fov.txt",
    "graphics-shadow.txt", "graphics-aniso.txt", "graphics-sharpen.txt", "graphics-aa-method.txt", "graphics-taa.txt",
    "graphics-taa-mode.txt", "graphics-fxaa.txt", "graphics-fxaa-quality.txt", "graphics-smaa-quality.txt",
    "graphics-dof.txt", "graphics-lut.txt", "graphics-fefw-render.txt", NULL};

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
static void crash_log_end(void);

static void crash_log_start(void) {
    static int started;
    if (started++) return;
    /* exit_reason.h: an end nobody asked for (mng_fail, mng_abort, a signal's) writes its reason here; signals that would
       end the game with no word get a handler; an exit() that names no reason still writes a line */
    __atomic_store_n(&mng_exit_hook, crash_log_begin, __ATOMIC_RELEASE);
    __atomic_store_n(&mng_exit_end_hook, crash_log_end, __ATOMIC_RELEASE);
    mng_exit_signals();
    mng_exit_watch();
    const char *home = getenv("HOME"), *prog = getprogname();
    if (!home || !*home) return;
    snprintf(crash_program, sizeof crash_program, "%s", prog && *prog ? prog : "game");
    const char *owner = getenv("TOTK_SLOT_OWNER");
    snprintf(crash_owner, sizeof crash_owner, "%s", owner ? owner : "");
    crash_started_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const char *controls = getenv("TOTK_CONTROLS"), *slash = controls ? strrchr(controls, '/') : NULL;
    if (slash && (size_t)(slash - controls) + 2 < sizeof crash_settings) {
        memcpy(crash_settings, controls, (size_t)(slash - controls) + 1);
        crash_settings[slash - controls + 1] = 0;
    }
    snprintf(crash_dir, sizeof crash_dir, "%s/Library", home);
    for (const char *const *d = (const char *const[]){"/Logs", "/MacNativeGames", "/crashes", NULL}; mkdir(crash_dir, 0755), *d; d++)
        strlcat(crash_dir, *d, sizeof crash_dir);
    struct stat err, null;
    if (fstat(2, &err) != 0) return;
    if (S_ISREG(err.st_mode)) {   /* the log is on: read back at a crash, whatever becomes of the log after */
        if (fcntl(2, F_GETPATH, crash_log_file) == -1) { crash_log_file[0] = 0; return; }
        struct stat same;
        crash_log_read = open(crash_log_file, O_RDONLY | O_CLOEXEC);
        if (crash_log_read >= 0 && (fstat(crash_log_read, &same) != 0 || same.st_ino != err.st_ino || same.st_dev != err.st_dev)) {
            close(crash_log_read);
            crash_log_read = -1;
        }
        return;
    }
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

/* The bytes [from, to) of a file (pread: the log, appended to meanwhile by the game's threads) to fd */
static void crash_copy(int src, uint64_t from, uint64_t to, int fd) {
    char buf[8192];
    while (from < to) {
        size_t want = to - from < sizeof buf ? (size_t)(to - from) : sizeof buf;
        ssize_t r = pread(src, buf, want, (off_t)from);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return;
        write(fd, buf, (size_t)r);
        from += (uint64_t)r;
    }
}

/* "12.3" from a count of tenths */
static void crash_put_tenths(int fd, uint64_t tenths) {
    crash_put_u64(fd, tenths / 10); crash_put(fd, "."); crash_put_u64(fd, tenths % 10);
}

/* What the game was doing: header lines (key: value), read by error_reports.py and shown on the site. */
static void crash_put_state(int fd) {
    uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (crash_started_ns && now > crash_started_ns) { crash_put(fd, "\nuptime: "); crash_put_tenths(fd, (now - crash_started_ns) / 100000000ull); crash_put(fd, " s"); }
    char name[64] = {0}; uint64_t tid = 0;
    pthread_getname_np(pthread_self(), name, sizeof name);
    pthread_threadid_np(NULL, &tid);
    crash_put(fd, "\nthread: "); crash_put(fd, name[0] ? name : "(no name)");
    crash_put(fd, " (id "); crash_put_u64(fd, tid); crash_put(fd, pthread_main_np() ? ", main)" : ")");
    task_vm_info_data_t vm; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count) == KERN_SUCCESS) {
        crash_put(fd, "\nmemory: footprint "); crash_put_u64(fd, vm.phys_footprint >> 20); crash_put(fd, " MB");
        if (count >= TASK_VM_INFO_REV4_COUNT) { crash_put(fd, ", peak "); crash_put_u64(fd, vm.ledger_phys_footprint_peak >> 20); crash_put(fd, " MB"); }
    }
    vm_statistics64_data_t vs; mach_msg_type_number_t vc = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vs, &vc) == KERN_SUCCESS) {
        crash_put(fd, ", Mac free "); crash_put_u64(fd, ((uint64_t)vs.free_count + vs.inactive_count) * vm_kernel_page_size >> 20); crash_put(fd, " MB");
        crash_put(fd, ", compressed "); crash_put_u64(fd, (uint64_t)vs.compressor_page_count * vm_kernel_page_size >> 20); crash_put(fd, " MB");
    }
    if (!crash_settings[0]) return;
    for (const char *const *s = crash_setting_files; *s; s++) {
        char path[PATH_MAX], word[64]; size_t n = strlcpy(path, crash_settings, sizeof path);
        if (n >= sizeof path || strlcat(path, *s, sizeof path) >= sizeof path) continue;
        int f = open(path, O_RDONLY | O_CLOEXEC);
        if (f < 0) continue;
        ssize_t r = read(f, word, sizeof word - 1);
        close(f);
        if (r <= 0) continue;
        word[r] = 0;
        for (ssize_t i = 0; i < r; i++) if (word[i] == '\n' || word[i] == '\r') { word[i] = 0; break; }
        crash_put(fd, "\nsetting "); crash_put(fd, *s); crash_put(fd, ": "); crash_put(fd, word);
    }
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
    crash_put_state(fd);
    if (crash_log_file[0]) {   /* the log is on: the report goes on into it, and from there into this file (crash_log_end) */
        crash_put(fd, "\nlog: "); crash_put(fd, crash_log_file);
        struct stat st;
        if (crash_log_read < 0 || fstat(crash_log_read, &st) != 0) { crash_put(fd, "\n"); close(fd); return; }
        uint64_t size = (uint64_t)st.st_size, from = size > CRASH_RING ? size - CRASH_RING : 0;
        crash_put(fd, "\noutput: "); crash_put_u64(fd, size); crash_put(fd, from ? " bytes, the last 8 MiB below\n" : " bytes, all below\n");
        crash_put(fd, "--- output ---\n");
        crash_copy(crash_log_read, from, size, fd);
        char last = '\n';
        if (size && pread(crash_log_read, &last, 1, (off_t)size - 1) == 1 && last != '\n') crash_put(fd, "\n");
        crash_put(fd, "--- crash ---\n");
        crash_log_copied = size;
        crash_file = fd;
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

/* The process's end: with the log on, what the log got since crash_log_begin (the handler's report, the reason line)
   into the crash file. mng_exit_record calls it after the reason line of an end nobody asked for (a signal handler's
   mng_exit_signal, mng_fail, mng_abort), and every abort_report before it raises SIGABRT again (its call stack, after
   an mng_abort's line). Nothing in ring mode: stderr is the file. */
static void crash_log_end(void) {
    struct stat st;
    if (crash_file < 0 || crash_log_read < 0 || fstat(crash_log_read, &st) != 0 || (uint64_t)st.st_size <= crash_log_copied) return;
    crash_copy(crash_log_read, crash_log_copied, (uint64_t)st.st_size, crash_file);
    crash_log_copied = (uint64_t)st.st_size;
}
#endif
#endif
