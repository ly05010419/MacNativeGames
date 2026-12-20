/* nn::socket's eventfd on an offline host (offline_host.c): a counter kept in the host, as the console's bsd service keeps
   it. It is no network object, so it works without a network. Tears of the Kingdom NS2's porter NRO aborts when EventFd
   fails: its "poll" event-loop backend probes EventFd(0, 0), and both of its backends need it (NRO 0x264e70, 0x255c70,
   0x258d00).

   What the games pass and read:
   - flags: the porter passes 6 (NRO 0x264cf0) and probes with 0; Pokopia passes 4 and 0 (main 0x1dc285c, 0x1dc2828). The
     SDK puts them into the request unchanged (sdk 0x16fa60); which bit means what on the console is not known (no public
     definition of nn::socket::EventFdFlags was found). Bits 1 and 4 are read as FreeBSD's EFD_SEMAPHORE and EFD_NONBLOCK,
     every other bit is accepted unread: the porter aborts when EventFd fails and the game runs on the console, so the
     service accepts 6. Read so, both descriptors the games drain without looking at the result are non-blocking (the
     porter's made with 6, Pokopia's made with 4, main 0x1dc339c), so a drain never waits.
   - errno: the SDK writes the service's errno into the libc errno unchanged (sdk 0x16fb60, 0x16d344), and the games number
     it as Linux does (offline_host.c, SOCKET_ENETDOWN): EBADF 9, EAGAIN 11, EINVAL 22, EMFILE 24. The porter's read takes
     11 as "nothing to read" and 4 as "interrupted" (NRO 0x264d60).
   - pollfd: { int fd; short events, revents; }; POLLIN 1, POLLOUT 4, POLLNVAL 0x20 and POLLRDNORM 0x40 (Linux and FreeBSD
     agree on them).
   The counter follows eventfd(2), on which Linux and FreeBSD agree: a write adds (2^64 - 1 is EINVAL), a read takes the
   whole counter, or 1 with EFD_SEMAPHORE, and an empty read blocks unless EFD_NONBLOCK (then EAGAIN); the counter holds at
   most 2^64 - 2. Descriptors start at 3, the lowest free first: the porter's close skips descriptor 0 (NRO 0x264e60).

   Each operation decides and acts under the table's lock in one step, so a woken waiter never acts on a state another
   thread has changed since. Before a wait the guest thread gives its virtual core up (away / back: runtime_core_away /
   runtime_core_back), as every long host wait does; it does so with the lock released, and takes the core back after
   releasing the lock again, so the lock is never held while waiting for a core. A waiter whose descriptor is closed returns
   EBADF and never takes a later descriptor's counter (the host's choice: what the console does then is not known). */
#ifndef EVENTFD_HOST_H
#define EVENTFD_HOST_H
#include <pthread.h>
#include <stdint.h>
#include <time.h>

#define EVENTFD_MAX 64
#define EVENTFD_FIRST 3
#define EVENTFD_SEMAPHORE 1u
#define EVENTFD_NONBLOCK 4u
#define EVENTFD_LIMIT 0xfffffffffffffffeull
#define EVENTFD_EBADF 9
#define EVENTFD_EAGAIN 11
#define EVENTFD_EINVAL 22
#define EVENTFD_EMFILE 24
#define EVENTFD_POLLIN 0x1
#define EVENTFD_POLLOUT 0x4
#define EVENTFD_POLLNVAL 0x20
#define EVENTFD_POLLRDNORM 0x40

typedef struct { int32_t fd; int16_t events, revents; } EventfdPoll;   /* the guest's struct pollfd */
_Static_assert(sizeof(EventfdPoll) == 8, "struct pollfd");
typedef struct { uint64_t count; uint32_t flags, generation; uint8_t used; } EventfdSlot;
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;          /* broadcast on every write, read and close */
    int (*away)(void);               /* the virtual core around a wait; NULL: nothing to give up */
    void (*back)(int *away);
    EventfdSlot slot[EVENTFD_MAX];
} EventfdTable;
#define EVENTFD_TABLE_INIT(away, back) {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, (away), (back), {{0}}}

static inline EventfdSlot *eventfd_slot(EventfdTable *t, int fd) {   /* holding t->lock */
    if (fd < EVENTFD_FIRST || fd >= EVENTFD_FIRST + EVENTFD_MAX) return NULL;
    EventfdSlot *s = &t->slot[fd - EVENTFD_FIRST];
    return s->used ? s : NULL;
}

/* step(t, arg) runs holding t->lock: 1 done, -1 failed (its error set), 0 must wait for a change. ms < 0 waits without a
   timeout; ms == 0 never waits. Returns step's last answer: 0 means the time ran out. */
static inline int eventfd_run(EventfdTable *t, int (*step)(EventfdTable *, void *), void *arg, int ms) {
    struct timespec start; clock_gettime(CLOCK_MONOTONIC, &start);
    int away = 0, gave = 0, result;
    pthread_mutex_lock(&t->lock);
    for (;;) {
        result = step(t, arg);
        if (result || !ms) break;
        if (!gave) {                 /* give the core up with the lock released, then look again */
            pthread_mutex_unlock(&t->lock);
            away = t->away ? t->away() : 0; gave = 1;
            pthread_mutex_lock(&t->lock);
            continue;
        }
        if (ms < 0) { pthread_cond_wait(&t->changed, &t->lock); continue; }
        struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t left = (int64_t)ms * 1000000 - ((int64_t)(now.tv_sec - start.tv_sec) * 1000000000 + (now.tv_nsec - start.tv_nsec));
        if (left <= 0) break;
        struct timespec wait = {(time_t)(left / 1000000000), (long)(left % 1000000000)};
        pthread_cond_timedwait_relative_np(&t->changed, &t->lock, &wait);
    }
    pthread_mutex_unlock(&t->lock);
    if (gave && t->back) t->back(&away);
    return result;
}

static inline int eventfd_create(EventfdTable *t, uint64_t initial, uint32_t flags, int *error) {
    pthread_mutex_lock(&t->lock);
    int fd = -1;
    for (int i = 0; i < EVENTFD_MAX && fd < 0; i++) {
        EventfdSlot *s = &t->slot[i];
        if (s->used) continue;
        s->used = 1; s->count = initial; s->flags = flags; s->generation++;
        fd = EVENTFD_FIRST + i;
    }
    pthread_mutex_unlock(&t->lock);
    if (fd < 0) *error = EVENTFD_EMFILE;
    return fd;
}

static inline int eventfd_owns(EventfdTable *t, int fd) {
    pthread_mutex_lock(&t->lock); int owned = eventfd_slot(t, fd) != NULL; pthread_mutex_unlock(&t->lock); return owned;
}

typedef struct { int fd; uint32_t generation; uint64_t value; int error; } EventfdOp;
static inline EventfdSlot *eventfd_same(EventfdTable *t, EventfdOp *op) {   /* holding t->lock: still the descriptor op began on */
    EventfdSlot *s = eventfd_slot(t, op->fd);
    if (s && !op->generation) op->generation = s->generation;
    if (!s || s->generation != op->generation) { op->error = EVENTFD_EBADF; return NULL; }
    return s;
}
static inline int eventfd_take(EventfdTable *t, void *arg) {
    EventfdOp *op = (EventfdOp *)arg; EventfdSlot *s = eventfd_same(t, op);
    if (!s) return -1;
    if (!s->count) { if (s->flags & EVENTFD_NONBLOCK) { op->error = EVENTFD_EAGAIN; return -1; } return 0; }
    op->value = s->flags & EVENTFD_SEMAPHORE ? 1 : s->count;
    s->count -= op->value;
    pthread_cond_broadcast(&t->changed);
    return 1;
}
static inline int eventfd_add(EventfdTable *t, void *arg) {
    EventfdOp *op = (EventfdOp *)arg; EventfdSlot *s = eventfd_same(t, op);
    if (!s) return -1;
    if (op->value > EVENTFD_LIMIT - s->count) { if (s->flags & EVENTFD_NONBLOCK) { op->error = EVENTFD_EAGAIN; return -1; } return 0; }
    s->count += op->value;
    pthread_cond_broadcast(&t->changed);
    return 1;
}

static inline int eventfd_read(EventfdTable *t, int fd, uint64_t *value, int *error) {
    EventfdOp op = {fd, 0, 0, 0};
    if (eventfd_run(t, eventfd_take, &op, -1) < 0) { *error = op.error; return -1; }
    *value = op.value;
    return 0;
}

static inline int eventfd_write(EventfdTable *t, int fd, uint64_t value, int *error) {
    if (value == UINT64_MAX) { *error = EVENTFD_EINVAL; return -1; }
    EventfdOp op = {fd, 0, value, 0};
    if (eventfd_run(t, eventfd_add, &op, -1) < 0) { *error = op.error; return -1; }
    return 0;
}

static inline int eventfd_close(EventfdTable *t, int fd) {
    pthread_mutex_lock(&t->lock);
    EventfdSlot *s = eventfd_slot(t, fd);
    if (s) { s->used = 0; s->count = 0; pthread_cond_broadcast(&t->changed); }
    pthread_mutex_unlock(&t->lock);
    return s ? 0 : -1;
}

/* Does a poll set name an eventfd? A set without one is the network's (offline_host.c fails it with ENETDOWN). */
static inline int eventfd_poll_has(EventfdTable *t, const EventfdPoll *fds, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) if (eventfd_owns(t, fds[i].fd)) return 1;
    return 0;
}

typedef struct { EventfdPoll *fds; uint64_t n; int ready; } EventfdPollSet;
static inline int eventfd_poll_step(EventfdTable *t, void *arg) {   /* holding t->lock: fills every revents */
    EventfdPollSet *p = (EventfdPollSet *)arg; p->ready = 0;
    for (uint64_t i = 0; i < p->n; i++) {
        EventfdPoll *f = &p->fds[i]; f->revents = 0;
        if (f->fd < 0) continue;
        EventfdSlot *s = eventfd_slot(t, f->fd);
        if (!s) f->revents = EVENTFD_POLLNVAL;
        else {
            if (s->count > 0) f->revents |= f->events & (EVENTFD_POLLIN | EVENTFD_POLLRDNORM);
            if (s->count < EVENTFD_LIMIT) f->revents |= f->events & EVENTFD_POLLOUT;
        }
        if (f->revents) p->ready++;
    }
    return p->ready > 0;
}

static inline int eventfd_poll(EventfdTable *t, EventfdPoll *fds, uint64_t n, int ms, int *error) {
    if (n && !fds) { *error = EVENTFD_EINVAL; return -1; }
    EventfdPollSet set = {fds, n, 0};
    eventfd_run(t, eventfd_poll_step, &set, ms);
    return set.ready;
}
#endif
