/* A crash's whole story in one file, for the site's crash log (user 2026-12-13: "奔溃错误 也发送到网站来， log要全
   方便我们优化和改进"). Included once by every loader.c (the shared one and the games' own).

   The game's log is off for players (the app's launcher sends stdout / stderr to /dev/null unless TOTK_DEBUG_LOG: log
   writes once lined up with long frames, 2026-10-23). crash_log_start(), where the crash handlers are installed, then
   joins stdout and stderr to a pipe that one thread copies into a ring in memory (CRASH_RING bytes; nothing touches the
   disk, the pages are used only as the output fills them). The pipe's write end does not block: were the thread ever
   behind, a line would be lost rather than a game thread held up. With the log on (stderr a file) it only notes the
   log's path. A crash takes the pipe over from that thread and waits for the bytes it had taken out and not yet put in the
   ring (crash_ring_take_over): they are the last lines before the crash, and were in neither place (2026-12-22: a test's
   report ended 1,451 lines early on a busy Mac).

   crash_log_begin(why) is the first thing a real crash does (the signal handler where its report starts, abort_report):
   it creates ~/Library/Logs/MacNativeGames/crashes/<program>-<seconds>.txt, writes a header, the ring (the game's output
   so far, oldest first) and what is still in the pipe, then puts the file on stderr, so the handler's report that
   follows (fault, registers, the guest module and offset, the frames) goes into it too. Of an output longer than the
   ring the first CRASH_HEAD bytes are kept as well: the commit, the settings and the start's lines are there, and 35
   reports of long games were without them (2026-12-22). With the log on, the report goes on into the log as before, and
   the file is still whole by itself: it takes the same two parts of the log at the crash, and at the process's end
   (mng_exit_end_hook, crash_log_end) all the log got since, the report and the reason line. It used to hold only the log's path, read when the Launcher sent it, minutes later: by then the
   player had started the game again, the launcher had made a new log, and five reports went to the site with another
   run's output and no crash in it (2026-12-14). Only open / write / read / pread / fstat / fcntl / dup2 run at the
   crash (async-signal-safe); the path is made at the start, and the log is opened for reading there.

   The header names the commit the app was built from (crash_find_commit) and says what the game was doing (2026-12-13,
   the site's first crash reports needed a second run to tell): how long it had run, the crashing thread (name, id, main or not), where the app's own code lies in memory (a crash in
   it, and not in the game's modules, is a place in the app's binary only with that), the process's memory (footprint, its
   peak, the Mac's free memory) and every graphics-*.txt setting the player picked (the folder of TOTK_CONTROLS, where all games
   keep them). Only Mach calls, open / read and the thread's own name: nothing that allocates or locks.

   One report at a time (2026-12-22). Threads that read the same bad data crash within a millisecond of each other, and the
   first to finish ended the process: the second found the file begun, printed its own report across the first one's and
   called _exit (reports 190 and 789 on the site; a window closed at that moment did the same). Now a thread that ends the
   game waits while another's report is being written (crash_take_turn) and puts its own below it, under
   "--- another thread's crash ---"; the last one ends the process. An end that was asked for (the window's close, exit())
   waits too (mng_exit_turn_hook) and writes nothing into the report. No wait is longer than CRASH_TURN_MS: a handler that
   is stuck, on a lock its own crash left held, must not keep the game on the screen.

   crash_put_memory(context), each signal handler's last call before it ends the game, adds the memory the crashing code was
   working on (user 2026-12-15: four crashes of one player showed a bad pointer in a register and nothing of the data it
   was read from): the crashed function's stack, the registers its callers saved, what each register points at and what
   that points at in turn. Words only, bytes that read as text are masked (a player's name must not be in a report), and
   only into a crash file. See CRASH_MEM_BUDGET for how much.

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
static inline void crash_put_memory(const void *context) { (void)context; }
#else
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

#define CRASH_RING (8u << 20)
#define CRASH_HEAD (256u << 10)
#ifndef CRASH_TURN_MS
#define CRASH_TURN_MS 10000   /* the longest wait for another thread's report; one takes some tens of milliseconds */
#endif
static char *crash_ring;                  /* and after it the output's first CRASH_HEAD bytes */
static uint64_t crash_ring_head;          /* bytes ever written; the ring holds the last CRASH_RING of them */
static int crash_pipe = -1;               /* the pipe's read end, ring mode only */
static int crash_ring_busy;               /* the reader may hold bytes that are neither in the pipe nor in the ring */
static int crash_ring_stop;               /* a crash has taken the pipe over: the reader leaves it alone */
static char crash_dir[PATH_MAX];
static char crash_log_file[PATH_MAX];     /* stderr's file with the log on */
static int crash_log_read = -1;           /* that file, opened for reading at the start (log mode) */
static int crash_file = -1;               /* the crash file, kept open for crash_log_end (log mode) */
static uint64_t crash_log_copied;         /* the log's bytes the crash file has (log mode) */
static int crash_writing;                 /* a crash file takes what goes to stderr from here on */
static char crash_program[64];
static char crash_commit[8];            /* seven digits: 32 and more are taken out of a report before it is sent (build_errors.py) */
static char crash_owner[32];            /* mng_slot_owner: a test run's crash is not sent (error_reports.py) */
static char crash_settings[PATH_MAX];   /* the settings folder (TOTK_CONTROLS's), with a trailing slash */
static uint64_t crash_started_ns;
static uint64_t crash_code[2];          /* the app's own code (its __TEXT): from, to */
static uint64_t crash_turn;             /* the thread whose report is being written (its id); 0: nobody's */
static uint64_t crash_last;             /* the thread whose turn it was last */
static unsigned crash_waiting;          /* threads that wait to write theirs */
static int crash_begun;                 /* the crash file was begun: a report after it goes below */
static int crash_memory_put;            /* crash_put_memory has run for the thread whose turn it is */
static int crash_stuck;                 /* a wait lasted CRASH_TURN_MS: nobody waits any more */
/* every graphics setting file the games write (settings panels, 2026-12-13 grep of games/ and shared/) */
static const char *const crash_setting_files[] = {
    "graphics-output.txt", "graphics-canvas.txt", "graphics-resolution.txt", "graphics-output-size.txt",
    "graphics-window-res.txt", "graphics-aspect.txt", "graphics-overlay.txt", "graphics-frame.txt", "graphics-profile.txt",
    "graphics-mfx-target.txt", "graphics-effects.txt", "graphics-lod.txt", "graphics-far.txt", "graphics-fov.txt",
    "graphics-shadow.txt", "graphics-aniso.txt", "graphics-sharpen.txt", "graphics-aa-method.txt", "graphics-taa.txt",
    "graphics-taa-mode.txt", "graphics-fxaa.txt", "graphics-fxaa-quality.txt", "graphics-smaa-quality.txt",
    "graphics-dof.txt", "graphics-lut.txt", "graphics-fefw-render.txt", NULL};

static void crash_ring_add(const char *b, size_t n) {
    uint64_t h = __atomic_load_n(&crash_ring_head, __ATOMIC_RELAXED);
    for (size_t i = 0; i < n;) {
        size_t at = (size_t)((h + i) % CRASH_RING), room = CRASH_RING - at, part = n - i < room ? n - i : room;
        memcpy(crash_ring + at, b + i, part);
        i += part;
    }
    if (h < CRASH_HEAD) memcpy(crash_ring + CRASH_RING + h, b, n < CRASH_HEAD - h ? n : (size_t)(CRASH_HEAD - h));
    __atomic_store_n(&crash_ring_head, h + n, __ATOMIC_RELEASE);
}

static void *crash_ring_reader(void *arg) {
    (void)arg;
    char buf[65536];
    for (;;) {
        struct pollfd p = {.fd = crash_pipe, .events = POLLIN};
        if (poll(&p, 1, -1) <= 0) { if (errno == EINTR) continue; return NULL; }
        /* in this order, and the other way round in crash_ring_take_over: one of the two sees the other */
        __atomic_store_n(&crash_ring_busy, 1, __ATOMIC_SEQ_CST);
        ssize_t n = __atomic_load_n(&crash_ring_stop, __ATOMIC_SEQ_CST) ? 0 : read(crash_pipe, buf, sizeof buf);
        const int done = n == 0 || (n < 0 && errno != EINTR);
        if (n > 0) crash_ring_add(buf, (size_t)n);
        __atomic_store_n(&crash_ring_busy, 0, __ATOMIC_SEQ_CST);
        if (done) return NULL;
    }
}

/* From here on the pipe is the caller's, and the ring holds everything the reader took out of it */
static void crash_ring_take_over(void) {
    const uint64_t from = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const struct timespec nap = {0, 100 * 1000};
    __atomic_store_n(&crash_ring_stop, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&crash_ring_busy, __ATOMIC_SEQ_CST) && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - from < CRASH_TURN_MS * 1000000ull) nanosleep(&nap, NULL);
}

/* What is in the pipe, to fd */
static void crash_pipe_drain(int fd) {
    char buf[4096]; ssize_t r;
    while ((r = read(crash_pipe, buf, sizeof buf)) > 0) write(fd, buf, (size_t)r);
}

static void crash_log_begin(const char *why);
static void crash_log_end(void);
static void crash_exit_turn(int failed);

static void crash_find_code(void) {
    const struct mach_header_64 *h = (const struct mach_header_64 *)_dyld_get_image_header(0);   /* the program itself */
    if (!h || h->magic != MH_MAGIC_64) return;
    const struct load_command *c = (const struct load_command *)(h + 1);
    for (uint32_t i = 0; i < h->ncmds; i++, c = (const struct load_command *)((const char *)c + c->cmdsize)) {
        const struct segment_command_64 *s = (const struct segment_command_64 *)c;
        if (c->cmd != LC_SEGMENT_64 || strcmp(s->segname, "__TEXT")) continue;
        crash_code[0] = (uint64_t)(uintptr_t)h;
        crash_code[1] = crash_code[0] + s->vmsize;
        return;
    }
}

/* The commit the app was built from: what its launcher hands over, else MNGSourceCommit in the Info.plist of the app this
   program lies in (every packager writes it, tests/test_packaging_standard.py). The game's own line and the HUD box read
   TOTK_SOURCE_COMMIT, so they have it from here on too. The code's number (MNGCodeNumber) goes the same way into
   TOTK_CODE_NUMBER, which the settings panel shows. */
static void crash_app_value(const char *info, const char *key, const char *digits, const char *name, char *out, size_t room) {
    const char *said = getenv(name);
    if (!said || !*said) {
        said = strstr(info, key);
        said = said ? strstr(said, "<string>") : NULL;
        if (!said) return;
        said += strlen("<string>");
    }
    snprintf(out, room, "%.*s", (int)strspn(said, digits), said);
    if (out[0]) setenv(name, out, 1);
}

static void crash_find_commit(void) {
    char path[PATH_MAX], info[32768] = "", number[12] = ""; uint32_t room = sizeof path;
    char *in = _NSGetExecutablePath(path, &room) == 0 ? strstr(path, ".app/Contents/") : NULL;
    if (in && strlcpy(in, ".app/Contents/Info.plist", sizeof path - (size_t)(in - path)) < sizeof path - (size_t)(in - path)) {
        const int f = open(path, O_RDONLY | O_CLOEXEC);
        const ssize_t n = f >= 0 ? read(f, info, sizeof info - 1) : -1;
        if (f >= 0) close(f);
        info[n > 0 ? n : 0] = 0;
    }
    crash_app_value(info, "<key>MNGSourceCommit</key>", "0123456789abcdef", "TOTK_SOURCE_COMMIT", crash_commit, sizeof crash_commit);
    crash_app_value(info, "<key>MNGCodeNumber</key>", "0123456789", "TOTK_CODE_NUMBER", number, sizeof number);
}

static void crash_log_start(void) {
    static int started;
    if (started++) return;
    /* exit_reason.h: an end nobody asked for (mng_fail, mng_abort, a signal's) writes its reason here; signals that would
       end the game with no word get a handler; an exit() that names no reason still writes a line */
    __atomic_store_n(&mng_exit_hook, crash_log_begin, __ATOMIC_RELEASE);
    __atomic_store_n(&mng_exit_end_hook, crash_log_end, __ATOMIC_RELEASE);
    __atomic_store_n(&mng_exit_turn_hook, crash_exit_turn, __ATOMIC_RELEASE);
    mng_exit_signals();
    mng_exit_watch();
    const char *home = getenv("HOME"), *prog = getprogname();
    if (!home || !*home) return;
    snprintf(crash_program, sizeof crash_program, "%s", prog && *prog ? prog : "game");
    const char *owner = mng_slot_owner();
    snprintf(crash_owner, sizeof crash_owner, "%s", owner ? owner : "");
    crash_started_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    crash_find_code();
    crash_find_commit();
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
    crash_ring = (char *)malloc(CRASH_RING + CRASH_HEAD);
    if (!crash_ring) { close(p[0]); close(p[1]); return; }
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK);   /* a full pipe drops a line, never holds a game thread up */
    crash_pipe = p[0];
    pthread_t t; sigset_t all, mask;   /* no signal's handler runs on the reader: it would wait there for the reader itself */
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &mask);
    const int failed = pthread_create(&t, NULL, crash_ring_reader, NULL);
    pthread_sigmask(SIG_SETMASK, &mask, NULL);
    if (failed) { close(p[0]); close(p[1]); crash_pipe = -1; return; }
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

static void crash_put_hex(int fd, uint64_t v) {
    char b[18]; int n = sizeof b;
    do { b[--n] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v);
    b[--n] = 'x'; b[--n] = '0';
    write(fd, b + n, sizeof b - (size_t)n);
}

static uint64_t crash_me(void) { uint64_t id = 0; pthread_threadid_np(NULL, &id); return id ? id : 1; }

/* "GameWorker (id 1234, main)" */
static void crash_put_thread(int fd) {
    char name[64] = {0};
    pthread_getname_np(pthread_self(), name, sizeof name);
    crash_put(fd, name[0] ? name : "(no name)");
    crash_put(fd, " (id "); crash_put_u64(fd, crash_me()); crash_put(fd, pthread_main_np() ? ", main)" : ")");
}

/* One step of a wait that began at `from`; 0 when it has lasted CRASH_TURN_MS, or another one has: an end waits in up to
   three places, and the thread that is stuck is the same in each */
static int crash_wait_more(uint64_t from) {
    if (__atomic_load_n(&crash_stuck, __ATOMIC_ACQUIRE)) return 0;
    if (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - from >= CRASH_TURN_MS * 1000000ull) { __atomic_store_n(&crash_stuck, 1, __ATOMIC_RELEASE); return 0; }
    const struct timespec nap = {0, 5 * 1000 * 1000};
    nanosleep(&nap, NULL);
    return 1;
}

/* This thread's turn to write its report: at once when it has it already (a later step of the same end) or nobody has it,
   else once the threads before it are done. 0: one of them is stuck; the caller goes on without a turn. */
static int crash_take_turn(void) {
    const uint64_t me = crash_me(), from = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (__atomic_load_n(&crash_turn, __ATOMIC_ACQUIRE) == me) return 1;
    __atomic_add_fetch(&crash_waiting, 1, __ATOMIC_SEQ_CST);
    int got; uint64_t nobody = 0;
    while (!(got = __atomic_compare_exchange_n(&crash_turn, &nobody, me, 0, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE)) && crash_wait_more(from)) nobody = 0;
    __atomic_sub_fetch(&crash_waiting, 1, __ATOMIC_SEQ_CST);
    if (!got) return 0;
    if (crash_last != me) {   /* the same thread again: abort_report after mng_abort's own line */
        crash_memory_put = 0;
        if (crash_begun) { crash_put(2, "--- another thread's crash ---\nthread: "); crash_put_thread(2); crash_put(2, "\n"); }
        crash_last = me;
    }
    return 1;
}

/* Another thread writes its report, or waits to. In this order: a thread that waits takes the turn first and only then
   stops waiting, so nobody waiting means that its turn, if it still has it, is seen here. */
static int crash_others(uint64_t me) {
    if (__atomic_load_n(&crash_waiting, __ATOMIC_SEQ_CST)) return 1;
    const uint64_t turn = __atomic_load_n(&crash_turn, __ATOMIC_SEQ_CST);
    return turn && turn != me;
}

/* This thread's report is done: the threads that wait write theirs before the process ends */
static void crash_pass_turn(void) {
    const uint64_t me = crash_me(), from = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (__atomic_load_n(&crash_turn, __ATOMIC_ACQUIRE) != me) return;
    __atomic_store_n(&crash_turn, 0, __ATOMIC_SEQ_CST);
    while (crash_others(me) && crash_wait_more(from)) {}
}

/* mng_exit_turn_hook, before an end writes its reason: an end nobody asked for takes its turn, any other waits until no
   report is being written (the crash then ends the process, with its own reason) */
static void crash_exit_turn(int failed) {
    if (!crash_dir[0]) return;
    if (failed) { crash_take_turn(); return; }
    const uint64_t me = crash_me(), from = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (__atomic_load_n(&crash_turn, __ATOMIC_ACQUIRE) == me) return;   /* a SIGTERM in this thread's own handler */
    while (crash_others(me) && crash_wait_more(from)) {}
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
    crash_put(fd, "\nthread: "); crash_put_thread(fd);
    if (crash_code[0]) { crash_put(fd, "\nprogram at: "); crash_put_hex(fd, crash_code[0]); crash_put(fd, "-"); crash_put_hex(fd, crash_code[1]); }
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

/* The output's line in the header, and of a longer output its beginning. from: where the last CRASH_RING bytes begin */
static void crash_put_beginning(int fd, uint64_t size, uint64_t from) {
    const uint64_t first = from < CRASH_HEAD ? from : CRASH_HEAD;
    crash_put(fd, "\noutput: "); crash_put_u64(fd, size);
    crash_put(fd, from > first ? " bytes, the first 256 KiB and the last 8 MiB below\n" : " bytes, all below\n");
    crash_put(fd, "--- output ---\n");
    if (crash_log_file[0]) crash_copy(crash_log_read, 0, first, fd);
    else if (first) write(fd, crash_ring + CRASH_RING, (size_t)first);
    if (from > first) { crash_put(fd, "\n--- "); crash_put_u64(fd, from - first); crash_put(fd, " bytes left out ---\n"); }
}

static void crash_log_begin(const char *why) {
    if (!crash_dir[0] || !crash_take_turn() || crash_begun) return;
    crash_begun = 1;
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
    if (crash_commit[0]) { crash_put(fd, "\ncommit: "); crash_put(fd, crash_commit); }
    if (crash_owner[0]) { crash_put(fd, "\nowner: "); crash_put(fd, crash_owner); }
    crash_put_state(fd);
    if (crash_log_file[0]) {   /* the log is on: the report goes on into it, and from there into this file (crash_log_end) */
        crash_put(fd, "\nlog: "); crash_put(fd, crash_log_file);
        struct stat st;
        if (crash_log_read < 0 || fstat(crash_log_read, &st) != 0) { crash_put(fd, "\n"); close(fd); return; }
        uint64_t size = (uint64_t)st.st_size, from = size > CRASH_RING ? size - CRASH_RING : 0;
        crash_put_beginning(fd, size, from);
        crash_copy(crash_log_read, from, size, fd);
        char last = '\n';
        if (size && pread(crash_log_read, &last, 1, (off_t)size - 1) == 1 && last != '\n') crash_put(fd, "\n");
        crash_put(fd, "--- crash ---\n");
        crash_log_copied = size;
        crash_file = fd;
        crash_writing = 1;
        return;
    }
    if (crash_pipe >= 0) crash_ring_take_over();
    uint64_t head = __atomic_load_n(&crash_ring_head, __ATOMIC_ACQUIRE);
    const uint64_t from = head > CRASH_RING ? head - CRASH_RING : 0;
    crash_put_beginning(fd, head, from);
    if (crash_ring && head) {
        size_t at = (size_t)(from % CRASH_RING), len = (size_t)(head - from);
        size_t first = len < CRASH_RING - at ? len : CRASH_RING - at;
        write(fd, crash_ring + at, first);
        if (len > first) write(fd, crash_ring, len - first);
    }
    int fl = crash_pipe >= 0 ? fcntl(crash_pipe, F_GETFL) : -1;
    const int drain = fl != -1 && fcntl(crash_pipe, F_SETFL, fl | O_NONBLOCK) != -1;
    if (drain) crash_pipe_drain(fd);   /* what the reader has not taken */
    dup2(fd, 2);   /* the handler's report follows into the file, and what the other threads print from here on */
    dup2(fd, 1);
    if (drain) crash_pipe_drain(fd);   /* what they printed until then */
    crash_put(fd, "--- crash ---\n");
    close(fd);
    crash_writing = 1;
}

/* The memory near the crash. All reads go through mach_vm_read_overwrite, which answers for an address that is not mapped
   instead of faulting; nothing here allocates or locks. One line is an address and the four words from there; a line of
   zeros is left out, one that cannot be read says so. */
#define CRASH_MEM_BUDGET (128u << 10)   /* bytes of memory shown at most, about 300 KB of text */
#define CRASH_MEM_BLOCK 64u
#define CRASH_MEM_WINDOW 1024u
static struct {
    uint64_t from[1024], to[1024];      /* what was shown: nothing is shown twice */
    unsigned shown, left, n;
    char out[8192];
} crash_mem;

static void crash_mem_flush(void) { write(2, crash_mem.out, crash_mem.n); crash_mem.n = 0; }
static void crash_mem_text(const char *t) {
    while (*t) { if (crash_mem.n == sizeof crash_mem.out) crash_mem_flush(); crash_mem.out[crash_mem.n++] = *t++; }
}
static void crash_mem_hex(uint64_t v) {
    char b[19]; int n = sizeof b - 1;
    b[n] = 0;
    do { b[--n] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v);
    b[--n] = 'x'; b[--n] = '0';
    crash_mem_text(b + n);
}
static void crash_mem_dec(uint64_t v) {
    char b[21]; int n = sizeof b - 1;
    b[n] = 0;
    do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v);
    crash_mem_text(b + n);
}

static int crash_mem_read(uint64_t at, void *to, size_t size) {
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), at, size, (mach_vm_address_t)(uintptr_t)to, &got) == KERN_SUCCESS && got == size;
}

/* Data of this process: readable, and not code (the games' code is the same for everyone and is not sent) */
static int crash_mem_is_data(uint64_t at) {
    if (at < 0x100000000ull || at >= 0x800000000000ull) return 0;
    mach_vm_address_t a = at; mach_vm_size_t size = 0; mach_port_t object = MACH_PORT_NULL;
    vm_region_basic_info_data_64_t info; mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    if (mach_vm_region(mach_task_self(), &a, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object) != KERN_SUCCESS) return 0;
    return a <= at && (info.protection & VM_PROT_READ) && !(info.protection & VM_PROT_EXECUTE);
}

/* One character of UTF-8 at b[i]: its length, 0 when it is none; *wide for one of three bytes (Chinese, kana, Hangul) */
static unsigned crash_utf8(const uint8_t *b, size_t i, size_t n, int *letter, int *wide) {
    uint8_t c = b[i];
    *wide = 0;
    *letter = (c | 32) >= 'a' && (c | 32) <= 'z';
    if (c >= 0x20 && c < 0x7f) return 1;
    *letter = 1;
    if (c >= 0xc3 && c <= 0xd3 && i + 1 < n && (b[i + 1] & 0xc0) == 0x80) return 2;
    if (c >= 0xe3 && c <= 0xed && i + 2 < n && (b[i + 1] & 0xc0) == 0x80 && (b[i + 2] & 0xc0) == 0x80) { *wide = 1; return 3; }
    return 0;
}

/* The script of one UTF-16 unit: 0 none, 1 Latin, Greek or Cyrillic, 2 Chinese or kana, 3 Hangul. Hangul is apart from
   Chinese because a negative float's upper half falls in its range and the lower half can be anything. */
static int crash_utf16(uint16_t c) {
    if ((c >= 0x20 && c < 0x7f) || (c >= 0xa1 && c < 0x250) || (c >= 0x370 && c < 0x530)) return 1;
    if ((c >= 0x3041 && c < 0x3100) || (c >= 0x4e00 && c < 0xa000)) return 2;
    return c >= 0xac00 && c < 0xd7a4 ? 3 : 0;
}

/* Marks the bytes of b that read as text, as a name would. Text ends with a zero, and a short run counts only with that zero
   after it: UTF-8 of three letters, eight characters of any kind or two wide ones; UTF-16 of three units of an alphabet or
   two of Chinese or Hangul. A long run counts in any case. Without the zero, the bytes of neighbouring numbers read as short
   words all the time: of random floats between -4000 and 4000 a quarter was masked, and the report is there for numbers. */
static void crash_mem_mask(const uint8_t *b, size_t n, uint8_t *mask) {
    for (size_t i = 0; i < n;) {
        size_t from = i; unsigned chars = 0, letters = 0, wides = 0, len; int letter, wide;
        while (i < n && (len = crash_utf8(b, i, n, &letter, &wide))) { chars++; letters += letter != 0; wides += wide != 0; i += len; }
        int ends = i >= n || !b[i];
        if (chars >= 10 || wides >= 4 || (ends && ((chars >= 3 && letters >= 3) || chars >= 8 || wides >= 2))) memset(mask + from, 1, i - from);
        if (i == from) i++;
    }
    for (size_t i = 0; i + 1 < n;) {
        int script = crash_utf16((uint16_t)(b[i] | b[i + 1] << 8)); size_t from = i;
        if (!script) { i += 2; continue; }
        while (i + 1 < n && crash_utf16((uint16_t)(b[i] | b[i + 1] << 8)) == script) i += 2;
        size_t run = (i - from) / 2;
        int ends = i + 1 >= n || !(b[i] | b[i + 1]);
        if (run >= 6 || (ends && run >= (script == 1 ? 3u : 2u))) memset(mask + from, 1, i - from);
    }
}

/* The memory [at, at + size), less what was shown already; size at most CRASH_MEM_WINDOW. A block on each side is read too,
   so that text cut by the edge is still known as text. */
static void crash_mem_window(uint64_t at, uint64_t size) {
    static uint8_t b[CRASH_MEM_WINDOW + 4 * CRASH_MEM_BLOCK], mask[sizeof b], ok[sizeof b / CRASH_MEM_BLOCK];
    uint64_t from = (at & ~(uint64_t)(CRASH_MEM_BLOCK - 1)) - CRASH_MEM_BLOCK;
    uint64_t to = ((at + size + CRASH_MEM_BLOCK - 1) & ~(uint64_t)(CRASH_MEM_BLOCK - 1)) + CRASH_MEM_BLOCK;
    size_t n = (size_t)(to - from);
    if (n > sizeof b) return;
    memset(mask, 0, sizeof mask);
    for (size_t i = 0; i < n; i += CRASH_MEM_BLOCK)
        if (!(ok[i / CRASH_MEM_BLOCK] = (uint8_t)crash_mem_read(from + i, b + i, CRASH_MEM_BLOCK))) memset(b + i, 0, CRASH_MEM_BLOCK);
    crash_mem_mask(b, n, mask);
    for (size_t i = CRASH_MEM_BLOCK; i < n - CRASH_MEM_BLOCK; i += CRASH_MEM_BLOCK) {
        uint64_t a = from + i; unsigned k = 0;
        while (k < crash_mem.shown && !(a >= crash_mem.from[k] && a < crash_mem.to[k])) k++;
        if (k < crash_mem.shown || crash_mem.left < CRASH_MEM_BLOCK) continue;
        if (crash_mem.shown && crash_mem.to[crash_mem.shown - 1] == a) crash_mem.to[crash_mem.shown - 1] = a + CRASH_MEM_BLOCK;
        else if (crash_mem.shown < sizeof crash_mem.from / sizeof crash_mem.from[0]) {
            crash_mem.from[crash_mem.shown] = a; crash_mem.to[crash_mem.shown++] = a + CRASH_MEM_BLOCK;
        } else return;
        crash_mem.left -= CRASH_MEM_BLOCK;
        if (!ok[i / CRASH_MEM_BLOCK]) { crash_mem_hex(a); crash_mem_text(": not readable\n"); continue; }
        for (size_t line = i; line < i + CRASH_MEM_BLOCK; line += 32) {
            uint64_t w[4]; memcpy(w, b + line, sizeof w);
            if (!(w[0] | w[1] | w[2] | w[3])) continue;
            crash_mem_hex(from + line); crash_mem_text(":");
            for (unsigned j = 0; j < 4; j++) {
                uint64_t masked; memcpy(&masked, mask + line + 8 * j, sizeof masked);
                crash_mem_text(" ");
                /* a pointer whose upper bytes are letters (0x78e8... starts the games' heap: "x") stays a number: five bytes
                   long, what reads as text does not start it, and it does point at data */
                if (masked && !(mask[line + 8 * j] || w[j] >> 40 || w[j] & 3) && crash_mem_is_data(w[j])) masked = 0;
                if (masked) crash_mem_text("text"); else crash_mem_hex(w[j]);
            }
            crash_mem_text("\n");
        }
    }
}

/* Graphics memory at the crash (user 2026-12-18, "只做1"): Tears of the Kingdom's physics read a stale record seven times
   (reports 69, 722, 730, 742, 747, 751, 752: a body index of 0xB0000, 0x90000 or 0x7F7F7F, far past its table), in the
   game's heap, and the report could not tell whether that memory had been a memory pool the GPU writes through, given back
   while the GPU might still use it. A game's graphics layer that keeps its pools (nvn_mtl.m) defines these two; in a program
   without one the weak ones below answer 0 and the section is left out.
   mng_crash_gpu_state: v[0] frame, v[1] the highest fence submitted, v[2] the highest completed.
   mng_crash_pool_at: what [lo, hi) overlaps: 1 a live pool, 2 a pool finalised earlier (the newest such), 0 neither; out
   is the pool's start and end, and for a finalised one the frame and the two fences at its end and how many pools were
   finalised after it (CRASH_POOL_*). Both only read memory (no lock, no allocation); the first call copies the pool table
   with mach_vm_read_overwrite, so a table being changed costs no fault. */
enum { CRASH_POOL_LO, CRASH_POOL_HI, CRASH_POOL_FRAME, CRASH_POOL_FENCE, CRASH_POOL_DONE, CRASH_POOL_AGO, CRASH_POOL_N };
/* The program's own when its graphics layer has them (a strong definition wins at the link); these say there is none */
__attribute__((weak)) int mng_crash_gpu_state(uint64_t v[3]) { (void)v; return 0; }
__attribute__((weak)) int mng_crash_pool_at(uint64_t lo, uint64_t hi, uint64_t out[CRASH_POOL_N]) { (void)lo; (void)hi; (void)out; return 0; }

#define CRASH_GFX_LINES 64u
/* want: 0 any, else only that kind (1 live, 2 finalised) */
static void crash_gfx_one(const char *what, uint64_t lo, uint64_t hi, int want, unsigned *lines) {
    uint64_t p[CRASH_POOL_N];
    int kind = *lines < CRASH_GFX_LINES ? mng_crash_pool_at(lo, hi, p) : 0;
    if (!kind || (want && kind != want)) return;
    ++*lines;
    crash_mem_text(what); crash_mem_text(" "); crash_mem_hex(lo);
    if (hi > lo + 8) { crash_mem_text("-"); crash_mem_hex(hi); }
    crash_mem_text(kind == 1 ? ": in a live memory pool " : ": in a memory pool finalised at frame ");
    if (kind == 2) {
        crash_mem_dec(p[CRASH_POOL_FRAME]); crash_mem_text(" (");
        crash_mem_dec(p[CRASH_POOL_AGO]); crash_mem_text(" pools finalised after it; fences then: submitted ");
        crash_mem_dec(p[CRASH_POOL_FENCE]); crash_mem_text(", completed "); crash_mem_dec(p[CRASH_POOL_DONE]); crash_mem_text(") ");
    }
    crash_mem_hex(p[CRASH_POOL_LO]); crash_mem_text("+"); crash_mem_hex(p[CRASH_POOL_HI] - p[CRASH_POOL_LO]); crash_mem_text("\n");
}

/* After the memory: for the fault address, each register and each range shown above, which memory pool it lies in. */
static void crash_put_graphics_memory(uint64_t fault, const uint64_t *x) {
    uint64_t v[3];
    if (!mng_crash_gpu_state(v)) return;
    crash_mem_text("--- graphics memory ---\nframe "); crash_mem_dec(v[0]);
    crash_mem_text(", fences submitted "); crash_mem_dec(v[1]); crash_mem_text(", completed "); crash_mem_dec(v[2]);
    crash_mem_text("; only what lies in a memory pool, live or finalised, is listed\n");
    unsigned lines = 0;
    static const char *const names[29] = {"x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
        "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28"};
    if (fault >= 0x100000000ull) crash_gfx_one("fault", fault, fault + 8, 0, &lines);
    for (unsigned i = 0; i < 29; i++) if (x[i] >= 0x100000000ull && x[i] < 0x800000000000ull) crash_gfx_one(names[i], x[i], x[i] + 8, 0, &lines);
    /* the memory shown: in a finalised pool first, as the world's 3,200 live pools could fill the lines */
    for (int want = 2; want >= 1; want--)
        for (unsigned k = 0; k < crash_mem.shown; k++) crash_gfx_one("shown", crash_mem.from[k], crash_mem.to[k], want, &lines);
    if (lines >= CRASH_GFX_LINES) crash_mem_text("(the rest is left out)\n");
    crash_mem_text("--- end of graphics memory ---\n");
}

static inline void crash_put_memory(const void *context) {
#if defined(__arm64__)
    if (!context || !crash_writing || __atomic_load_n(&crash_turn, __ATOMIC_ACQUIRE) != crash_me() || crash_memory_put) return;
    crash_memory_put = 1;
    const ucontext_t *u = (const ucontext_t *)context;
    const uint64_t sp = u->uc_mcontext->__ss.__sp, *x = u->uc_mcontext->__ss.__x;
    uint64_t fp = u->uc_mcontext->__ss.__fp;
    crash_mem.shown = crash_mem.n = 0;   /* each thread's report is read by itself */
    crash_mem.left = CRASH_MEM_BUDGET;
    crash_mem_text("--- memory ---\naddress: four words from there; text is masked, a line of zeros is left out\nstack:\n");
    if (crash_mem_is_data(sp)) {   /* this function's own frame, 16 KiB of it at most */
        uint64_t end = fp > sp && fp - sp < 0x4000 ? fp + 16 : sp + (fp > sp && fp - sp < 0x100000 ? 0x4000 : 0x400);
        for (uint64_t a = sp; a < end; a += CRASH_MEM_WINDOW) crash_mem_window(a, end - a < CRASH_MEM_WINDOW ? end - a : CRASH_MEM_WINDOW);
    }
    crash_mem_text("callers' saved registers:\n");
    for (unsigned depth = 0; depth < 12 && fp && !(fp & 15) && crash_mem_is_data(fp); depth++) {
        uint64_t next;
        crash_mem_window(fp - 0x60, 0x80);
        if (!crash_mem_read(fp, &next, sizeof next) || next <= fp) break;
        fp = next;
    }
    crash_mem_text("at the registers:\n");
    for (unsigned i = 0; i < 29; i++) if (crash_mem_is_data(x[i])) crash_mem_window(x[i] - 0x40, 0x180);
    crash_mem_text("at the pointers there:\n");
    for (unsigned i = 0; i < 29; i++) {
        uint64_t w[16], base = x[i] & ~7ull;
        if (!crash_mem_is_data(base) || !crash_mem_read(base, w, sizeof w)) continue;
        for (unsigned j = 0; j < 16; j++) if (crash_mem_is_data(w[j])) crash_mem_window(w[j], 0x80);
    }
    if (crash_mem.left < CRASH_MEM_BLOCK) crash_mem_text("(the rest is left out)\n");
    crash_mem_text("--- end of memory ---\n");
    crash_put_graphics_memory(u->uc_mcontext->__es.__far, x);
    crash_mem_flush();
#else
    (void)context;
#endif
}

/* The process's end: with the log on, what the log got since crash_log_begin (the handler's report, the reason line)
   into the crash file. mng_exit_record calls it after the reason line of an end nobody asked for (a signal handler's
   mng_exit_signal, mng_fail, mng_abort), and every abort_report before it raises SIGABRT again (its call stack, after
   an mng_abort's line). Nothing in ring mode: stderr is the file. Then the threads that crashed meanwhile write theirs. */
static void crash_log_end(void) {
    struct stat st;
    if (crash_file >= 0 && crash_log_read >= 0 && fstat(crash_log_read, &st) == 0 && (uint64_t)st.st_size > crash_log_copied) {
        crash_copy(crash_log_read, crash_log_copied, (uint64_t)st.st_size, crash_file);
        crash_log_copied = (uint64_t)st.st_size;
    }
    crash_pass_turn();
}
#endif
#endif
