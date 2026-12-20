/* Why a helper process (the shader translator service) stopped answering: its exit code or the signal that ended it.
 *
 * The runtime reads a service's answers from a pipe; end of file there used to stop the game with only the shader's name
 * ("shader service exited while translating <variant>"). Issue #2559 (2026-12-14, Ocarina of Time on an M4 Pro): eight
 * services each stopped at their first request and nothing in the log said why, because the service's pid was not kept.
 *
 * mng_service_track(fd, pid) where a service is started: the read end of its output pipe and its pid.
 * mng_service_why(stream) where that pipe reaches end of file: "exit code N", "killed by signal N (SIGKILL)", "still
 * running N ms after it closed its output", or why it cannot be told. It reaps the process (waitpid), waiting up to
 * MNG_SERVICE_WAIT_MS for it to finish exiting. The text is in a buffer of the calling thread.
 *
 * mng_service_spawn(argv, &to, &from, &pid) starts a service: to writes its stdin, from reads its stdout, and it is
 * tracked. 0, or the errno of what failed. Every game starts its translator with it, with an empty signal mask, the
 * default signal dispositions and no other descriptor of the game than stderr:
 *   - mask: a GCD worker blocks SIGCHLD, so a translator started from one never saw its spirv-cross child exit and
 *     waited for ever (2026-10-21);
 *   - dispositions: macOS keeps SA_SIGINFO across exec after clearing the handler, and NativeAOT then calls that null
 *     SIGUSR1 pointer at its first garbage collection: "killed by signal 11 (SIGSEGV)" (dotnet/runtime 132581, PR #2384).
 *     Until 2026-12-17 each copy started it its own way and only five games had this; the
 *     website's reports 487-553 were Pokemon Violet's;
 *   - descriptors: a service that inherits another's pipe ends keeps that one alive after the game exits and hides its
 *     crash from the reader. */
#ifndef MNG_SERVICE_EXIT_H
#define MNG_SERVICE_EXIT_H

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MNG_SERVICE_SLOTS 64
#define MNG_SERVICE_WAIT_MS 2000

typedef struct { int fd; pid_t pid; } mng_service_slot;
static mng_service_slot mng_service_slots_[MNG_SERVICE_SLOTS];
static pthread_mutex_t mng_service_lock_ = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local char mng_service_why_[160];

static inline void mng_service_track(int fd, pid_t pid) {
    pthread_mutex_lock(&mng_service_lock_);
    int free_slot = -1;
    for (int i = 0; i < MNG_SERVICE_SLOTS; i++) {
        if (mng_service_slots_[i].pid > 0 && mng_service_slots_[i].fd == fd) { free_slot = i; break; }   /* a reused descriptor */
        if (free_slot < 0 && mng_service_slots_[i].pid <= 0) free_slot = i;
    }
    if (free_slot >= 0) mng_service_slots_[free_slot] = (mng_service_slot){fd, pid};
    pthread_mutex_unlock(&mng_service_lock_);
}

static inline int mng_service_spawn(const char *const argv[], int *to_service, int *from_service, pid_t *pid_out) {
    extern char **environ;
    int to[2] = {-1, -1}, from[2] = {-1, -1}, e = 0;
    if (pipe(to)) return errno;
    if (pipe(from)) { e = errno; close(to[0]); close(to[1]); return e; }
    posix_spawn_file_actions_t files;
    posix_spawnattr_t how;
    sigset_t none, all;
    sigemptyset(&none); sigfillset(&all);
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, to[0], 0);
    posix_spawn_file_actions_adddup2(&files, from[1], 1);
    posix_spawn_file_actions_adddup2(&files, 2, 2);   /* the same descriptor: only clears close-on-exec */
    posix_spawnattr_init(&how);
    posix_spawnattr_setsigmask(&how, &none);
    posix_spawnattr_setsigdefault(&how, &all);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    e = posix_spawnp(&pid, argv[0], &files, &how, (char *const *)argv, environ);   /* a name without / is looked up in PATH */
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&how);
    close(to[0]); close(from[1]);
    if (e) { close(to[1]); close(from[0]); return e; }
    mng_service_track(from[0], pid);
    *to_service = to[1]; *from_service = from[0]; *pid_out = pid;
    return 0;
}

static inline const char *mng_service_why(FILE *stream) {
    int fd = stream ? fileno(stream) : -1;
    pid_t pid = 0;
    pthread_mutex_lock(&mng_service_lock_);
    for (int i = 0; i < MNG_SERVICE_SLOTS; i++)
        if (mng_service_slots_[i].pid > 0 && mng_service_slots_[i].fd == fd) { pid = mng_service_slots_[i].pid; mng_service_slots_[i].pid = 0; break; }
    pthread_mutex_unlock(&mng_service_lock_);
    if (pid <= 0) {
        snprintf(mng_service_why_, sizeof mng_service_why_, "its process id was not recorded");
        return mng_service_why_;
    }
    int status = 0;
    /* By the clock, not by counting the naps: on a busy Mac a 10 ms nap takes far longer (the CI's machine, 2026-12-15:
       200 of them took over 4 s, so "up to 2 s" was not kept). */
    struct timespec from, now;
    clock_gettime(CLOCK_MONOTONIC, &from);
    for (;;) {
        pid_t got = waitpid(pid, &status, WNOHANG);
        if (got == pid) break;
        if (got < 0) {
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: waitpid: %s (errno %d)", (int)pid, strerror(errno), errno);
            return mng_service_why_;
        }
        clock_gettime(CLOCK_MONOTONIC, &now);
        int waited = (int)((now.tv_sec - from.tv_sec) * 1000 + (now.tv_nsec - from.tv_nsec) / 1000000);
        if (waited >= MNG_SERVICE_WAIT_MS) {
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d still running %d ms after it closed its output", (int)pid, waited);
            return mng_service_why_;
        }
        struct timespec ten_ms = {0, 10 * 1000 * 1000};
        nanosleep(&ten_ms, NULL);
    }
    if (WIFEXITED(status))
        snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: exit code %d", (int)pid, WEXITSTATUS(status));
    else if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        char name[16] = "?";   /* sys_signame is lower case ("kill") */
        if (sig > 0 && sig < NSIG && sys_signame[sig])
            for (size_t i = 0; i + 1 < sizeof name && (name[i] = (char)toupper((unsigned char)sys_signame[sig][i])); i++) name[i + 1] = 0;
        snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: killed by signal %d (SIG%s)%s", (int)pid, sig, name,
                 WCOREDUMP(status) ? ", core dumped" : "");
    }
    else
        snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: wait status 0x%x", (int)pid, status);
    return mng_service_why_;
}

#endif
