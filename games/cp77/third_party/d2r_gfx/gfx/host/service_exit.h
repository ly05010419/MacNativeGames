/* Why a helper process (the shader translator service) stopped answering: its exit code or the signal that ended it.
 *
 * The runtime reads a service's answers from a pipe; end of file there used to stop the game with only the shader's name
 * ("shader service exited while translating <variant>"). Issue #2559 (2026-12-14, Ocarina of Time on an M4 Pro): eight
 * services each stopped at their first request and nothing in the log said why, because the service's pid was not kept.
 *
 * mng_service_track(fd, pid) where a service is started: the read end of its output pipe and its pid.
 * mng_service_why(stream) where that pipe reaches end of file: "exit code N", "killed by signal N (SIGKILL)", "still
 * running N ms after it closed its output", or why it cannot be told. It reaps the process (waitpid), waiting up to
 * MNG_SERVICE_WAIT_MS for it to finish exiting. The text is in a buffer of the calling thread. */
#ifndef MNG_SERVICE_EXIT_H
#define MNG_SERVICE_EXIT_H

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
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
    for (int waited = 0;; waited += 10) {
        pid_t got = waitpid(pid, &status, WNOHANG);
        if (got == pid) break;
        if (got < 0) {
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: waitpid failed: %s", (int)pid, strerror(errno));
            return mng_service_why_;
        }
        if (waited >= MNG_SERVICE_WAIT_MS) {
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d still running %d ms after it closed its output", (int)pid, waited);
            return mng_service_why_;
        }
        struct timespec pause = {0, 10 * 1000 * 1000};
        nanosleep(&pause, NULL);
    }
    if (WIFEXITED(status))
        snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: exit code %d", (int)pid, WEXITSTATUS(status));
    else if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        const char *short_name = sig > 0 && sig < NSIG && sys_signame[sig] ? sys_signame[sig] : NULL;
        if (short_name) {
            char upper[32];
            size_t j = 0;
            for (; short_name[j] && j + 1 < sizeof upper; j++) upper[j] = (char)toupper((unsigned char)short_name[j]);
            upper[j] = 0;
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: killed by signal %d (SIG%s)", (int)pid, sig, upper);
        } else {
            snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: killed by signal %d", (int)pid, sig);
        }
    } else {
        snprintf(mng_service_why_, sizeof mng_service_why_, "pid %d: wait status %#x", (int)pid, status);
    }
    return mng_service_why_;
}

#endif
