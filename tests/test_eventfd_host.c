/* The offline host's eventfd (shared/runtime/eventfd_host.h), compiled without a game: the counter, non-blocking reads,
   semaphore reads, poll readiness, waits that release the virtual core, close, and the races between waiters. */
#include "../shared/runtime/eventfd_host.h"
#include <stdio.h>
#include <unistd.h>

static int cases, failures;
static void check(int ok, const char *what) {
    cases++;
    if (!ok) { failures++; fprintf(stderr, "FAIL: %s\n", what); }
}

static _Atomic int aways, backs;
static _Atomic unsigned back_delay_us;   /* widens the window between a wake and the core coming back */
static int away_hook(void) { aways++; return 7; }
static void back_hook(int *away) { if (*away == 7) backs++; if (back_delay_us) usleep(back_delay_us); }

static uint64_t now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

typedef struct { EventfdTable *table; int fd; uint64_t value; unsigned delay_ms; int close_it; } Later;
static void *later(void *arg) {
    Later *l = arg; int error = 0;
    usleep(l->delay_ms * 1000);
    if (l->close_it) eventfd_close(l->table, l->fd);
    else eventfd_write(l->table, l->fd, l->value, &error);
    return NULL;
}
static pthread_t start_later(Later *l) { pthread_t th; pthread_create(&th, NULL, later, l); return th; }

typedef struct { EventfdTable *table; int fd, result, error; uint64_t value; _Atomic int done; } Reader;
static void *reader(void *arg) {
    Reader *r = arg;
    r->result = eventfd_read(r->table, r->fd, &r->value, &r->error);
    r->done = 1;
    return NULL;
}
static pthread_t start_reader(Reader *r) { pthread_t th; pthread_create(&th, NULL, reader, r); return th; }

/* Until the counter is at least want, at most 10 s: a busy Mac (GitHub's, 2026-12-25) did not run a woken thread in the
   100 ms this test gave it. */
static void until(_Atomic int *x, _Atomic int *y, int want) {
    for (uint64_t end = now_ms() + 10000; *x + (y ? *y : 0) < want && now_ms() < end;) usleep(1000);
}

int main(void) {
    static EventfdTable table = EVENTFD_TABLE_INIT(away_hook, back_hook);
    EventfdTable *t = &table;
    int error = 0; uint64_t v = 0;

    /* the porter NRO's wakeup descriptor: EventFd(0, 6) */
    int fd = eventfd_create(t, 0, 6, &error);
    check(fd >= EVENTFD_FIRST, "a descriptor at or above the first one");
    check(eventfd_owns(t, fd), "the table owns it");
    check(eventfd_read(t, fd, &v, &error) == -1 && error == EVENTFD_EAGAIN, "flags 6 make it non-blocking: an empty read fails with EAGAIN (11)");
    check(eventfd_write(t, fd, 1, &error) == 0 && eventfd_write(t, fd, 2, &error) == 0, "writes add to the counter");
    check(eventfd_read(t, fd, &v, &error) == 0 && v == 3, "a read takes the whole counter");
    check(eventfd_read(t, fd, &v, &error) == -1 && error == EVENTFD_EAGAIN, "and leaves it empty");
    check(eventfd_write(t, fd, UINT64_MAX, &error) == -1 && error == EVENTFD_EINVAL, "writing 2^64 - 1 is invalid");

    /* flags */
    int sem = eventfd_create(t, 2, EVENTFD_SEMAPHORE | EVENTFD_NONBLOCK, &error);
    check(sem >= 0 && eventfd_read(t, sem, &v, &error) == 0 && v == 1, "a semaphore read takes one");
    check(eventfd_read(t, sem, &v, &error) == 0 && v == 1, "and one again");
    check(eventfd_read(t, sem, &v, &error) == -1 && error == EVENTFD_EAGAIN, "until it is empty");
    int full = eventfd_create(t, EVENTFD_LIMIT, EVENTFD_NONBLOCK, &error);
    check(full >= 0 && eventfd_write(t, full, 1, &error) == -1 && error == EVENTFD_EAGAIN, "a full non-blocking counter refuses a write with EAGAIN");

    /* poll */
    EventfdPoll set[3] = {{fd, EVENTFD_POLLIN, 0x7f}, {-1, EVENTFD_POLLIN, 0x7f}, {999, EVENTFD_POLLIN, 0}};
    check(eventfd_poll_has(t, set, 2) && !eventfd_poll_has(t, set + 1, 2), "a set has an eventfd only if one of its descriptors is one");
    check(eventfd_poll(t, set, 2, 0, &error) == 0 && set[0].revents == 0 && set[1].revents == 0, "nothing to read: no event, and a negative descriptor is skipped");
    eventfd_write(t, fd, 1, &error);
    check(eventfd_poll(t, set, 2, 0, &error) == 1 && set[0].revents == EVENTFD_POLLIN, "a counter above zero is readable");
    set[0].events = EVENTFD_POLLOUT | EVENTFD_POLLRDNORM;
    check(eventfd_poll(t, set, 2, 0, &error) == 1 && set[0].revents == (EVENTFD_POLLOUT | EVENTFD_POLLRDNORM), "writable below the limit, POLLRDNORM as POLLIN");
    check(eventfd_poll(t, set, 3, 0, &error) == 2 && set[2].revents == EVENTFD_POLLNVAL, "a descriptor that is no eventfd is POLLNVAL");
    eventfd_read(t, fd, &v, &error);

    /* waits */
    set[0].events = EVENTFD_POLLIN;
    uint64_t start = now_ms();
    check(eventfd_poll(t, set, 1, 60, &error) == 0, "a poll with nothing to read times out");
    check(now_ms() - start >= 50, "after its timeout");
    Later wake = {t, fd, 5, 50, 0};
    int away0 = aways, back0 = backs;
    pthread_t th = start_later(&wake);
    check(eventfd_poll(t, set, 1, -1, &error) == 1 && set[0].revents == EVENTFD_POLLIN, "a poll without a timeout returns when another thread writes");
    pthread_join(th, NULL);
    check(aways == away0 + 1 && backs == back0 + 1, "the wait gives the virtual core up and takes it back once");
    check(eventfd_read(t, fd, &v, &error) == 0 && v == 5, "the written value");
    int blocking = eventfd_create(t, 0, 0, &error);
    Later feed = {t, blocking, 9, 30, 0};
    th = start_later(&feed);
    check(eventfd_read(t, blocking, &v, &error) == 0 && v == 9, "a blocking read waits for a write");
    pthread_join(th, NULL);

    /* races: two waiting readers and one write; a descriptor closed and made again under a waiting reader */
    back_delay_us = 20000;
    Reader a = {t, blocking, 0, 0, 0, 0}, b = {t, blocking, 0, 0, 0, 0};
    int waiting = aways;
    pthread_t ta = start_reader(&a), tb = start_reader(&b);
    until(&aways, NULL, waiting + 2);
    usleep(50000);
    eventfd_write(t, blocking, 1, &error);
    until(&a.done, &b.done, 1);
    usleep(100000);   /* a second reader the one write woke would be done by now */
    check(a.done + b.done == 1, "one write wakes exactly one of two waiting readers");
    eventfd_write(t, blocking, 1, &error);
    pthread_join(ta, NULL); pthread_join(tb, NULL);
    check(a.result == 0 && b.result == 0 && a.value == 1 && b.value == 1, "each reader takes the one it was woken for");
    Reader c = {t, blocking, 0, 0, 0, 0};
    waiting = aways;
    pthread_t tc = start_reader(&c);
    until(&aways, NULL, waiting + 1);
    usleep(50000);
    eventfd_close(t, blocking);
    int again = eventfd_create(t, 0, EVENTFD_NONBLOCK, &error);
    eventfd_write(t, again, 4, &error);
    pthread_join(tc, NULL);
    check(again == blocking && c.result == -1 && c.error == EVENTFD_EBADF, "a reader whose descriptor was closed returns EBADF, even when its number is reused");
    check(eventfd_read(t, again, &v, &error) == 0 && v == 4, "and the new descriptor keeps its counter");
    back_delay_us = 0;

    /* close */
    check(eventfd_close(t, fd) == 0 && !eventfd_owns(t, fd), "close frees the descriptor");
    check(eventfd_close(t, fd) == -1, "a second close is not the table's");
    check(eventfd_read(t, fd, &v, &error) == -1 && error == EVENTFD_EBADF, "a read after close fails with EBADF");
    check(eventfd_create(t, 0, 6, &error) == fd, "the lowest free descriptor is used again");
    int opened = 0;
    while (eventfd_create(t, 0, EVENTFD_NONBLOCK, &error) >= 0) opened++;
    check(error == EVENTFD_EMFILE && opened > 0, "a full table fails with EMFILE");

    printf("%d eventfd host cases\n", cases);
    return failures != 0;
}
