// nn::audio::AudioOutBuffer side table. Two claims, and this file is what demonstrates them:
//   1. the host keeps every buffer's description ({ptr, cap, size}) in its OWN table, keyed by the game's pointer, and writes nothing
//      inside the game's AudioOutBuffer. Shown by running the real entry points against an object mapped PROT_NONE: any access kills the child.
//   2. AppendAudioOutBuffer takes a SNAPSHOT of the description. The queued block carries {ptr, size} as they were at the Append, so the
//      device callback (pull, on the real-time thread) consults no table, takes no lock and never reads the game's memory through its object.
//      That is a CHANGE of behaviour and is tested as a contract: a SetAudioOutBufferInfo after an Append no longer alters the queued block.
// Every case that may fault runs in a CHILD PROCESS; no handler is installed, so the cause is the signal itself: SIGSEGV / SIGBUS = the game's
// object was touched, SIGABRT = die(), SIGALRM = the 10 s watchdog, which is always a failure of the test and never a correct refusal.
// The rows that depend on the table's ceiling set DM_AUDIO_BUF_MAX in the child BEFORE the first SetAudioOutBufferInfo, so they must stay
// ahead of any use in the parent: the ceiling is read once per process.
// Build and run: make -C runtime/host/tests GAME=<base title ID> build/t_audio_buf && build/t_audio_buf
//
// The table's allocation is the one thing in hle_audio.c that cannot be reached through its entry points: calloc does not fail on a
// Mac for a 64-slot table, and lowering the ceiling (DM_AUDIO_BUF_MAX=0) exercises the ceiling, NOT the allocator. So the TEST
// redirects the calloc that hle_audio.c compiles against to one that fails on command. The host keeps no injection point of any
// kind -- the seam is three lines in this file, and the two bodies it drives are b_alloc_fail_first and b_alloc_fail_grow.
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
static _Atomic int g_calloc_fail;   // > 0: that many of the next allocations hle_audio.c asks for come back NULL
static void *t_calloc(size_t n, size_t sz) {
    int left = atomic_load(&g_calloc_fail);
    if (left > 0) { atomic_fetch_sub(&g_calloc_fail, 1); return NULL; }
    return calloc(n, sz);
}
#define calloc t_calloc
#include "../hle_audio.c"
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <signal.h>
#include <time.h>
#include <sched.h>

uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }
static struct { const void *k; void *v; } om[8];
void *objmap_get(const void *k) { for (int i = 0; i < 8; i++) if (om[i].k == k) return om[i].v; return NULL; }
void objmap_put(const void *k, void *v) { for (int i = 0; i < 8; i++) if (!om[i].k) { om[i].k = k; om[i].v = v; return; } }
void *objmap_del(const void *k) { for (int i = 0; i < 8; i++) if (om[i].k == k) { om[i].k = 0; return om[i].v; } return NULL; }
void hle_signal_system_event(void *g) { (void)g; }
void hle_bind_system_event(void *g, int autoclear) { (void)g; (void)autoclear; }
module_t *module_of(const void *p) { (void)p; return NULL; }
void dm_host_helper_qos(qos_class_t q) { (void)q; }

static int g_fail, g_n;
#define EXPECT(name, want, got) do { long long w_ = (long long)(want), g_ = (long long)(got); g_n++;                      \
    printf("%-58s expected %-14lld → got %-14lld %s\n", name, w_, g_, w_ == g_ ? "✓" : "✗"); if (w_ != g_) g_fail++; } while (0)
#define EXPECT_S(name, want, got) do { const char *w_ = (want), *g_ = (got); g_n++;                                      \
    printf("%-58s expected %-14s → got %-14s %s\n", name, w_, g_, !strcmp(w_, g_) ? "✓" : "✗"); if (strcmp(w_, g_)) g_fail++; } while (0)

// Under ThreadSanitizer a fault is intercepted and the process aborts instead of dying by the signal, so the two deliberate-access
// controls come back as SIGABRT. The control is kept exact rather than loosened: under TSan it must ALSO have printed its own
// "SEGV" / "BUS" report, which no other abort produces
#if defined(__has_feature)
#  if __has_feature(thread_sanitizer)
#    define DM_TSAN 1
#  endif
#endif
#ifndef DM_TSAN
#  define DM_TSAN 0
#endif

// ---- the child harness -------------------------------------------------------------------------------------------
enum want { OUT_OK, OUT_FAULT };
static const char *want_name(enum want w) { return w == OUT_OK ? "exit 0" : "SIGSEGV/SIGBUS"; }
static const char *sig_name(int s) {
    return s == SIGSEGV ? "SIGSEGV" : s == SIGBUS ? "SIGBUS" : s == SIGABRT ? "SIGABRT" : s == SIGALRM ? "SIGALRM(t/o)" : "other signal";
}
static void *dead_page(void) {   // a page the game's AudioOutBuffer lives on, made inaccessible
    void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) _exit(70);
    memset(p, 0, 4096);
    if (mprotect(p, 4096, PROT_NONE)) _exit(71);
    return p;
}
static void run(const char *name, enum want w, void (*body)(void)) {
    int fd[2]; if (pipe(fd)) { EXPECT_S(name, want_name(w), "pipe failed"); return; }
    fflush(NULL);
    pid_t p = fork();
    if (p < 0) { close(fd[0]); close(fd[1]); EXPECT_S(name, want_name(w), "fork failed"); return; }
    if (!p) {
        close(fd[0]); dup2(fd[1], 1); dup2(fd[1], 2); close(fd[1]);
        struct rlimit rl = {0, 0}; setrlimit(RLIMIT_CORE, &rl);   // no core file; the signal still kills the child
        alarm(10);                                                // no handler: a hang dies by SIGALRM and is told apart
        body();
        _exit(0);
    }
    close(fd[1]);
    char buf[16384]; size_t n = 0; ssize_t r;
    while (n + 1 < sizeof buf && (r = read(fd[0], buf + n, sizeof buf - 1 - n)) > 0) n += (size_t)r;
    buf[n] = 0; close(fd[0]);
    int st; if (waitpid(p, &st, 0) != p) { EXPECT_S(name, want_name(w), "waitpid failed"); return; }
    char got[64];
    if (WIFEXITED(st)) snprintf(got, sizeof got, "exit %d", WEXITSTATUS(st));
    else if (WIFSIGNALED(st)) {
        int s = WTERMSIG(st);
        int tsan_fault = DM_TSAN && s == SIGABRT && (strstr(buf, "SEGV") || strstr(buf, "BUS"));
        if (w == OUT_FAULT && (s == SIGSEGV || s == SIGBUS || tsan_fault)) snprintf(got, sizeof got, "SIGSEGV/SIGBUS");
        else snprintf(got, sizeof got, "%s", sig_name(s));
    } else snprintf(got, sizeof got, "neither");
    EXPECT_S(name, want_name(w), got);
}

// ---- known PCM ---------------------------------------------------------------------------------------------------
enum { BLK = 64 };
static uint8_t g_pcm[4][BLK];
static void fill_pcm(void) { for (int i = 0; i < 4; i++) for (int j = 0; j < BLK; j++) g_pcm[i][j] = (uint8_t)(0x10 * (i + 1) + j); }
static void *open_out(uint32_t *out) {
    uint8_t prm[16]; h_au_InitParam(prm);
    memset(out, 0, 64);
    if (h_au_OpenDef0(out, prm)) _exit(72);
    return out;
}
// pull the next want bytes with the output marked started, in uneven chunks so a block boundary falls inside a chunk
static int drain(aout *a, uint8_t *dst, uint64_t want) {
    uint64_t done = 0;
    while (done < want) { uint64_t n = want - done; if (n > 26) n = 26; pull(a, dst + done, n); done += n; }
    return 0;
}

// ---- the bodies that run in a child ------------------------------------------------------------------------------
static void b_prot_none(void) {   // the whole point: the full life of a buffer with the game's object inaccessible
    uint32_t out[16]; void *g = open_out(out); aout *a = ao(g);
    void *b0 = dead_page(), *b1 = dead_page();
    h_au_SetBuf(b0, g_pcm[0], BLK, BLK);
    h_au_SetBuf(b1, g_pcm[1], BLK, BLK);
    if (h_au_BufPtr(b0) != g_pcm[0]) _exit(10);
    if (h_au_BufSize(b0) != BLK) _exit(11);
    if (h_au_BufPtr(b1) != g_pcm[1]) _exit(12);
    if (h_au_BufSize(b1) != BLK) _exit(13);
    if (!h_au_Append(g, b0)) _exit(14);
    if (!h_au_Append(g, b1)) _exit(15);
    atomic_store(&a->state, STATE_STARTED);
    uint8_t heard[2 * BLK]; drain(a, heard, sizeof heard);
    if (memcmp(heard, g_pcm[0], BLK) || memcmp(heard + BLK, g_pcm[1], BLK)) _exit(16);
    if (h_au_Released(g) != b0) _exit(17);
    if (h_au_Released(g) != b1) _exit(18);
    if (h_au_Released(g)) _exit(19);
    h_au_SetBuf(b0, g_pcm[2], BLK, BLK);          // the same object described again, still never touched
    if (h_au_BufPtr(b0) != g_pcm[2]) _exit(20);
    atomic_store(&a->state, STATE_STOPPED);
    h_au_Close(g);
    _exit(0);
}
static void b_touch(void) {   // control: the page really is inaccessible, so the row above means something
    void *b = dead_page();
    uint8_t c = *(volatile uint8_t *)b; (void)c;
    _exit(0);
}
static void b_old_fields(void) {   // control: the 24 bytes the host used to write and read back are on that inaccessible page
    void *b = dead_page();
    uint64_t sz = *(volatile uint64_t *)((uint8_t *)b + 16); (void)sz;
    _exit(0);
}
static void b_ceiling(void) {   // the table's ceiling: the buffers above it are refused, the ones below keep working
    setenv("DM_AUDIO_BUF_MAX", "8", 1);
    uint32_t out[16]; void *g = open_out(out);
    static uint64_t keys[9][3];
    for (int i = 0; i < 8; i++) h_au_SetBuf((void *)keys[i], g_pcm[0], BLK, BLK);
    h_au_SetBuf((void *)keys[8], g_pcm[1], BLK, BLK);                  // one past the ceiling: nothing is stored
    if (h_au_BufPtr((void *)keys[8])) _exit(30);                       // an unknown buffer answers as an undescribed one did
    if (h_au_BufSize((void *)keys[8])) _exit(31);
    if (h_au_Append(g, (void *)keys[8])) _exit(32);                    // the refusal travels through Append's own channel
    for (int i = 0; i < 8; i++) if (h_au_BufPtr((void *)keys[i]) != g_pcm[0] || h_au_BufSize((void *)keys[i]) != BLK) _exit(33);
    if (!h_au_Append(g, (void *)keys[0])) _exit(34);
    h_au_Close(g);
    _exit(0);
}
static void b_no_room_at_all(void) {   // the table cannot be held at all (the branch an allocation failure takes)
    setenv("DM_AUDIO_BUF_MAX", "0", 1);
    uint32_t out[16]; void *g = open_out(out);
    static uint64_t key[3];
    h_au_SetBuf((void *)key, g_pcm[0], BLK, BLK);
    if (h_au_BufPtr((void *)key)) _exit(40);
    if (h_au_BufSize((void *)key)) _exit(41);
    if (h_au_Append(g, (void *)key)) _exit(42);
    h_au_Close(g);
    _exit(0);
}
// The allocation itself fails: once for the first table, once while the table is being doubled. What has to hold is the same in both
// cases -- the refusal publishes nothing, NOTHING already described is lost, and the next allocation that succeeds puts the table
// back to work. DM_AUDIO_BUF_MAX=0 above does not reach this: it refuses before the allocator is ever asked.
static void b_alloc_fail_first(void) {
    uint32_t out[16]; void *g = open_out(out); aout *a = ao(g);
    static uint64_t keys[2][3];
    atomic_store(&g_calloc_fail, 1);                        // the FIRST table cannot be allocated
    h_au_SetBuf((void *)keys[0], g_pcm[0], BLK, BLK);
    if (atomic_load(&g_calloc_fail)) _exit(50);             // the allocation was really attempted
    if (g_ab_cap || g_ab_n) _exit(51);                      // and nothing at all was published
    if (h_au_BufPtr((void *)keys[0])) _exit(52);
    if (h_au_BufSize((void *)keys[0])) _exit(53);
    if (h_au_Append(g, (void *)keys[0])) _exit(54);
    h_au_SetBuf((void *)keys[0], g_pcm[1], BLK, BLK);       // the next allocation succeeds: the table works from here on
    if (h_au_BufPtr((void *)keys[0]) != g_pcm[1] || h_au_BufSize((void *)keys[0]) != BLK) _exit(55);
    if (!h_au_Append(g, (void *)keys[0])) _exit(56);
    atomic_store(&a->state, STATE_STARTED);
    uint8_t heard[BLK]; drain(a, heard, BLK);
    if (memcmp(heard, g_pcm[1], BLK)) _exit(57);
    atomic_store(&a->state, STATE_STOPPED);
    h_au_Close(g);
    _exit(0);
}
static void b_alloc_fail_grow(void) {
    uint32_t out[16]; void *g = open_out(out); aout *a = ao(g);
    enum { FIRST = 32 };                                    // the table doubles while less than half full, so this many fit in the first one
    _Static_assert(FIRST == ABUF_MIN / 2, "the first table's size moved");
    static uint64_t keys[FIRST + 1][3];
    for (int i = 0; i < FIRST; i++) h_au_SetBuf((void *)keys[i], g_pcm[i & 3], BLK, BLK);
    if (g_ab_n != FIRST || g_ab_cap != ABUF_MIN) _exit(58);
    atomic_store(&g_calloc_fail, 1);                        // the table cannot be DOUBLED
    h_au_SetBuf((void *)keys[FIRST], g_pcm[0], BLK, BLK);
    if (atomic_load(&g_calloc_fail)) _exit(59);
    if (g_ab_n != FIRST || g_ab_cap != ABUF_MIN) _exit(60);  // the table that was already there is still in place, whole
    if (h_au_BufPtr((void *)keys[FIRST]) || h_au_BufSize((void *)keys[FIRST])) _exit(61);
    if (h_au_Append(g, (void *)keys[FIRST])) _exit(62);
    for (int i = 0; i < FIRST; i++)                         // every buffer described before the failure answers as it did
        if (h_au_BufPtr((void *)keys[i]) != g_pcm[i & 3] || h_au_BufSize((void *)keys[i]) != BLK) _exit(63);
    atomic_store(&a->state, STATE_STARTED);                 // and still plays
    for (int i = 0; i < 4; i++) if (!h_au_Append(g, (void *)keys[i])) _exit(64);
    uint8_t heard[4 * BLK]; drain(a, heard, sizeof heard);
    for (int i = 0; i < 4; i++) if (memcmp(heard + i * BLK, g_pcm[i & 3], BLK)) _exit(65);
    for (int i = 0; i < 4; i++) if (h_au_Released(g) != (void *)keys[i]) _exit(66);
    h_au_SetBuf((void *)keys[FIRST], g_pcm[0], BLK, BLK);   // the next doubling succeeds
    if (h_au_BufPtr((void *)keys[FIRST]) != g_pcm[0] || g_ab_cap != 2 * ABUF_MIN) _exit(67);
    if (g_ab_n != FIRST + 1) _exit(68);
    if (!h_au_Append(g, (void *)keys[FIRST])) _exit(69);
    drain(a, heard, BLK);
    if (memcmp(heard, g_pcm[0], BLK)) _exit(73);
    atomic_store(&a->state, STATE_STOPPED);
    h_au_Close(g);
    _exit(0);
}

// ---- SetAudioOutBufferInfo against AppendAudioOutBuffer, on two threads ------------------------------------------
// Two descriptions of very different shape: A is 32 bytes of 0xa1, B is 64 bytes of 0xb2, and each is followed by 0xcc filler. A block the
// callback plays must be one whole description or the other: 0xcc in the stream means a pointer was paired with the other one's size, and a
// run of 0xa1 that is not a multiple of 32 (or of 0xb2 not a multiple of 64) means the size was paired with the other one's pointer.
enum { NKEY = 8, SZA = 32, SZB = 64, FILL = 64, CHUNK = 256 };
static uint8_t g_a[SZA + FILL], g_b[SZB + FILL];
static uint64_t g_keys[NKEY][3];
static _Atomic int g_stop, g_setter_n, g_appended, g_bad, g_saw_a, g_saw_b;
static void *th_setter(void *p) {
    void *g = p;
    for (long i = 0; !atomic_load_explicit(&g_stop, memory_order_relaxed); i++) {
        int k = (int)(i % NKEY);
        if (i & 1) h_au_SetBuf((void *)g_keys[k], g_a, SZA, SZA); else h_au_SetBuf((void *)g_keys[k], g_b, SZB, SZB);
        atomic_fetch_add_explicit(&g_setter_n, 1, memory_order_relaxed);
    }
    (void)g; return NULL;
}
static void *th_appender(void *p) {
    void *g = p; void *freelist[NKEY]; int nfree = NKEY;
    for (int i = 0; i < NKEY; i++) freelist[i] = (void *)g_keys[i];
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        while (!nfree) {
            void *r = h_au_Released(g);
            if (r) { freelist[nfree++] = r; break; }
            if (atomic_load_explicit(&g_stop, memory_order_relaxed)) return NULL;
            sched_yield();
        }
        if (!nfree) break;
        void *k = freelist[--nfree];
        if (h_au_Append(g, k)) atomic_fetch_add_explicit(&g_appended, 1, memory_order_relaxed); else freelist[nfree++] = k;
    }
    return NULL;
}
static void *th_player(void *p) {
    aout *a = p; uint8_t buf[CHUNK];
    uint8_t cur = 0; uint64_t run = 0;
    for (;;) {
        int stop = atomic_load_explicit(&g_stop, memory_order_relaxed);
        pull(a, buf, CHUNK);
        uint64_t n = 0; while (n < CHUNK && buf[n]) n++;         // pull zero-fills the tail when the queue runs dry, and no description is 0
        for (uint64_t i = 0; i < n; i++) {
            uint8_t v = buf[i];
            if (v == 0xcc) { atomic_store(&g_bad, 1); continue; }
            if (v != 0xa1 && v != 0xb2) { atomic_store(&g_bad, 1); continue; }
            if (v == cur) { run++; continue; }
            if (cur == 0xa1) { if (run % SZA) atomic_store(&g_bad, 1); atomic_store(&g_saw_a, 1); }
            else if (cur == 0xb2) { if (run % SZB) atomic_store(&g_bad, 1); atomic_store(&g_saw_b, 1); }
            cur = v; run = 1;
        }
        if (stop && !n) break;
    }
    if (cur == 0xa1) { if (run % SZA) atomic_store(&g_bad, 1); atomic_store(&g_saw_a, 1); }
    else if (cur == 0xb2) { if (run % SZB) atomic_store(&g_bad, 1); atomic_store(&g_saw_b, 1); }
    return NULL;
}

// ---- a null key refused while another thread describes real buffers -----------------------------------------------
// Both answers are already covered above; this exists for the TSan build. The refusal reads the table's own counters and is where
// the ceiling's one-time cache gets filled, and until 2026-11-29 it did both WITHOUT the lock -- ab_set answered a null key before
// taking it. Nothing here can see that by its result: a race is not a wrong answer, it is an unsynchronised access, so what reports
// it is ThreadSanitizer on these two threads (`make tsan`). The doctored copy that still has the old shape reports it.
static _Atomic int g_nstop;
static uint64_t g_nkeys[NKEY][3];
static void *th_null(void *p) {
    (void)p;
    while (!atomic_load_explicit(&g_nstop, memory_order_relaxed)) h_au_SetBuf(NULL, g_a, SZA, SZA);
    return NULL;
}
static void *th_describe(void *p) {
    (void)p;
    for (long i = 0; !atomic_load_explicit(&g_nstop, memory_order_relaxed); i++)
        h_au_SetBuf((void *)g_nkeys[i % NKEY], g_a, SZA, SZA);
    return NULL;
}

int main(void) {
    fill_pcm();
    memset(g_a, 0xa1, SZA); memset(g_a + SZA, 0xcc, FILL);
    memset(g_b, 0xb2, SZB); memset(g_b + SZB, 0xcc, FILL);

    // Every row below forks before the parent has described a single buffer: the ceiling is read once per process, and the
    // allocation rows need the table of a fresh process (the first one of all is what fails in b_alloc_fail_first)
    puts("-- the buffer is the game's: the host may not touch it (child processes) --");
    run("inaccessible buffer: describe, read, play and release", OUT_OK, b_prot_none);
    run("control: a deliberate access to that buffer is seen", OUT_FAULT, b_touch);
    run("control: the 24 bytes the host used to write are dead too", OUT_FAULT, b_old_fields);
    puts("-- the table has a ceiling, and refuses without publishing half an entry --");
    run("one buffer past the ceiling: refused, the rest keep working", OUT_OK, b_ceiling);
    run("no room for the table at all: every buffer refused", OUT_OK, b_no_room_at_all);
    puts("-- the allocation fails, which the ceiling does not reach --");
    run("the first table cannot be allocated: every buffer refused", OUT_OK, b_alloc_fail_first);
    run("doubling it fails: the 32 described keep working, then it grows", OUT_OK, b_alloc_fail_grow);

    puts("-- the snapshot: a queued block keeps the description it was appended with --");
    uint32_t out[16]; void *g = open_out(out); aout *a = ao(g);
    static uint64_t k1[3];
    h_au_SetBuf((void *)k1, g_pcm[0], BLK, BLK);
    EXPECT("the description comes back out of the host's table", 1, h_au_BufPtr((void *)k1) == g_pcm[0] && h_au_BufSize((void *)k1) == BLK);
    EXPECT("appending it is accepted", 1, h_au_Append(g, (void *)k1) != 0);
    h_au_SetBuf((void *)k1, g_pcm[1], BLK, BLK);                       // the game describes the same object again while it is queued
    EXPECT("the table now holds the new description", 1, h_au_BufPtr((void *)k1) == g_pcm[1] && h_au_BufSize((void *)k1) == BLK);
    atomic_store(&a->state, STATE_STARTED);
    uint8_t heard[BLK]; drain(a, heard, BLK);
    EXPECT("the block that plays is the one that was appended", 0, memcmp(heard, g_pcm[0], BLK));
    EXPECT("and it is not the description written after it", 1, memcmp(heard, g_pcm[1], BLK) != 0);
    EXPECT("the buffer comes back as the game's own pointer", 1, h_au_Released(g) == (void *)k1);
    EXPECT("nothing else is waiting to come back", 1, h_au_Released(g) == NULL);
    EXPECT("appending it again is accepted", 1, h_au_Append(g, (void *)k1) != 0);
    drain(a, heard, BLK);
    EXPECT("now the new description is what plays", 0, memcmp(heard, g_pcm[1], BLK));
    EXPECT("the game's object was never written", 0, k1[0] | k1[1] | k1[2]);
    h_au_Released(g);

    puts("-- the same address described again, as a freed and re-allocated buffer --");
    h_au_SetBuf((void *)k1, g_pcm[2], BLK, BLK);
    EXPECT("the refreshed description is what comes back", 1, h_au_BufPtr((void *)k1) == g_pcm[2]);
    EXPECT("and nothing of the previous tenant is inherited", 1, h_au_BufSize((void *)k1) == BLK && h_au_Append(g, (void *)k1) != 0);
    drain(a, heard, BLK);
    EXPECT("the refreshed block is what plays", 0, memcmp(heard, g_pcm[2], BLK));
    h_au_Released(g);
    atomic_store(&a->state, STATE_STOPPED);

    puts("-- a null AudioOutBuffer: refused, and the table is left alone --");
    { unsigned was_n = g_ab_n, was_cap = g_ab_cap;
      h_au_SetBuf(NULL, g_pcm[3], BLK, BLK);                           // void: the refusal cannot travel back from here
      EXPECT("a null buffer's data pointer is NULL", 1, h_au_BufPtr(NULL) == NULL);
      EXPECT("its size is 0", 0, (long long)h_au_BufSize(NULL));
      EXPECT("appending it is refused", 0, h_au_Append(g, NULL) != 0);
      EXPECT("no entry was made for it", 1, g_ab_n == was_n && g_ab_cap == was_cap);
      EXPECT("and the buffers already described still answer", 1, h_au_BufPtr((void *)k1) == g_pcm[2]); }

    puts("-- the queue is full: refused through Append's own answer --");
    { int ok = 0; for (int i = 0; i < QMAX; i++) ok += h_au_Append(g, (void *)k1) != 0;
      EXPECT("the queue takes exactly its own depth", QMAX, ok);
      EXPECT("one more is refused", 0, h_au_Append(g, (void *)k1) != 0); }

    puts("-- Stop and Close with work still pending --");
    atomic_store(&a->state, STATE_STARTED); drain(a, heard, BLK);   // one of the queued blocks plays
    h_au_Stop(g);
    EXPECT("Stop releases nothing: the PCM is still the host's", 1, h_au_Released(g) == (void *)k1);   // the one that finished, no more
    { int extra = 0; while (h_au_Released(g)) extra++;
      EXPECT("and no pending buffer was handed back by Stop", 0, extra); }
    EXPECT("the output is stopped", STATE_STOPPED, h_au_State(g));
    h_au_Close(g);
    EXPECT("Close takes the queue away with the output", 1, objmap_get(out) == NULL);
    { int left = 0; for (int i = 0; i < AOMAX; i++) if (g_aos[i]) left++;
      EXPECT("and leaves no consumer behind", 0, left); }

    puts("-- a null buffer refused while another thread describes real ones --");
    { pthread_t n, d;
      pthread_create(&n, NULL, th_null, NULL); pthread_create(&d, NULL, th_describe, NULL);
      uint64_t t0 = now_ns(); while (now_ns() - t0 < 300000000ull) usleep(5000);
      atomic_store(&g_nstop, 1); pthread_join(n, NULL); pthread_join(d, NULL);
      int bad = 0, dirty = 0;
      for (int i = 0; i < NKEY; i++) {
          if (h_au_BufPtr((void *)g_nkeys[i]) != g_a || h_au_BufSize((void *)g_nkeys[i]) != SZA) bad++;
          dirty |= g_nkeys[i][0] || g_nkeys[i][1] || g_nkeys[i][2];
      }
      EXPECT("the buffers described alongside the refusals are intact", 0, bad);
      EXPECT("and none of those game objects was written", 0, dirty); }

    puts("-- SetAudioOutBufferInfo against Append, on two threads --");
    { uint32_t out2[16]; void *g2 = open_out(out2); aout *a2 = ao(g2);
      for (int i = 0; i < NKEY; i++) h_au_SetBuf((void *)g_keys[i], g_a, SZA, SZA);
      atomic_store(&a2->state, STATE_STARTED);
      pthread_t s, p, c;
      pthread_create(&s, NULL, th_setter, g2); pthread_create(&p, NULL, th_appender, g2); pthread_create(&c, NULL, th_player, a2);
      uint64_t t0 = now_ns(); while (now_ns() - t0 < 1500000000ull) usleep(10000);
      atomic_store(&g_stop, 1);
      pthread_join(s, NULL); pthread_join(p, NULL); pthread_join(c, NULL);
      EXPECT("both descriptions were appended while being rewritten", 1, atomic_load(&g_saw_a) && atomic_load(&g_saw_b));
      EXPECT("every block played was one whole description", 0, atomic_load(&g_bad));
      printf("   (%d descriptions written, %d blocks appended in 1.5 s)\n", atomic_load(&g_setter_n), atomic_load(&g_appended));
      int dirty = 0; for (int i = 0; i < NKEY; i++) dirty |= g_keys[i][0] || g_keys[i][1] || g_keys[i][2];
      EXPECT("none of the eight game objects was written", 0, dirty);
      atomic_store(&a2->state, STATE_STOPPED); h_au_Close(g2); }

    printf("\n%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
