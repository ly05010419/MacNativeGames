// Descriptor-pool side table: the host keeps the whole state of every NVNtexturePool / NVNsamplerPool in its own table and writes NOTHING inside the game's object.
// That is proved by running the real entry points (resolved through nvnDeviceGetProcAddress, as the game does) against an object mapped PROT_NONE: any access kills the child.
// Every case that may fault, and every case that must die(), runs in a CHILD PROCESS: die() aborts, and recovering in-process could leave g_dpool_mu held by the faulting call.
// No handler is installed in the child, so the cause is the signal itself: SIGSEGV / SIGBUS = the object was accessed, SIGABRT = die(), SIGALRM = the 10 s watchdog, which is
// always a failure of the test and never a correct refusal. For build and run see the Makefile beside this file: make -C runtime/gfx/tests GAME=<base title ID> t_dpool
#include "../nvn/hle_nvn.c"
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sched.h>
// What the NVN layer and crash.c need with no host around (t_host_stubs.c covers g_flag, g_t0_ns and dm_guest_as_contains)
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t g_mod[MAX_MOD]; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }

static int g_fail, g_n;
#define EXPECT(name, want, got) do { long long w_ = (long long)(want), g_ = (long long)(got); g_n++;                      \
    printf("%-58s expected %-14lld → got %-14lld %s\n", name, w_, g_, w_ == g_ ? "✓" : "✗"); if (w_ != g_) g_fail++; } while (0)
#define EXPECT_S(name, want, got) do { const char *w_ = (want), *g_ = (got); g_n++;                                      \
    printf("%-58s expected %-14s → got %-14s %s\n", name, w_, g_, !strcmp(w_, g_) ? "✓" : "✗"); if (strcmp(w_, g_)) g_fail++; } while (0)

#define P(name) ((NVNT_##name)proc(#name))
static PFNNVNDEVICEGETPROCADDRESSPROC gpa;
static void *proc(const char *n) { void *p = (void *)gpa(NULL, n); if (!p) { printf("address lookup failed %s\n", n); exit(1); } return p; }
static NVNT_nvnTexturePoolInitialize tp_init; static NVNT_nvnTexturePoolFinalize tp_fin;
static NVNT_nvnTexturePoolGetMemoryPool tp_mp; static NVNT_nvnTexturePoolGetMemoryOffset tp_off; static NVNT_nvnTexturePoolGetSize tp_size;
static NVNT_nvnTexturePoolRegisterTexture tp_reg; static NVNT_nvnTexturePoolRegisterImage tp_reg_img;
static NVNT_nvnSamplerPoolInitialize sp_init; static NVNT_nvnSamplerPoolFinalize sp_fin;
static NVNT_nvnSamplerPoolGetMemoryPool sp_mp; static NVNT_nvnSamplerPoolGetMemoryOffset sp_off; static NVNT_nvnSamplerPoolGetSize sp_size;
static NVNT_nvnSamplerPoolRegisterSampler sp_reg; static NVNT_nvnSamplerPoolRegisterSamplerBuilder sp_reg_b;
// The two binds read the pool's numbering too (cmd_t tex_base / samp_base), so they belong in the inaccessible-object case
static NVNT_nvnCommandBufferInitialize cb_init; static NVNT_nvnCommandBufferAddCommandMemory cb_mem;
static NVNT_nvnCommandBufferBeginRecording cb_begin;
static NVNT_nvnCommandBufferSetTexturePool cb_set_tp; static NVNT_nvnCommandBufferSetSamplerPool cb_set_sp;
static NVNmemoryPool g_mp;   // never dereferenced by the pool entry points: only kept and handed back
static NVNdevice g_dev;      // likewise: CommandBufferInitialize stores the pointer in the host's own cmd_t and never reads it

// ---- the child harness -------------------------------------------------------------------------------------------
enum want { OUT_OK, OUT_FAULT, OUT_DIE };
static const char *want_name(enum want w, const char *diag) {
    return w == OUT_OK ? (diag ? "exit 0+text" : "exit 0") : w == OUT_FAULT ? "SIGSEGV/SIGBUS" : "SIGABRT+text";
}
static const char *sig_name(int s) {
    return s == SIGSEGV ? "SIGSEGV" : s == SIGBUS ? "SIGBUS" : s == SIGABRT ? "SIGABRT" : s == SIGALRM ? "SIGALRM(t/o)" : "other signal";
}
static void *dead_page(void) {   // a page the game's object lives on, made inaccessible
    void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) _exit(70);
    memset(p, 0, 4096);
    if (mprotect(p, 4096, PROT_NONE)) _exit(71);
    return p;
}
static void run(const char *name, enum want w, const char *diag, void (*body)(void)) {
    int fd[2]; if (pipe(fd)) { EXPECT_S(name, want_name(w, diag), "pipe failed"); return; }
    fflush(NULL);
    pid_t p = fork();
    if (p < 0) { close(fd[0]); close(fd[1]); EXPECT_S(name, want_name(w, diag), "fork failed"); return; }
    if (!p) {
        close(fd[0]); dup2(fd[1], 1); dup2(fd[1], 2); close(fd[1]);
        struct rlimit rl = {0, 0}; setrlimit(RLIMIT_CORE, &rl);   // no core file; the signal still kills the child
        alarm(10);                                                // no handler: a hang dies by SIGALRM and is told apart from SIGABRT
        body();
        _exit(0);
    }
    close(fd[1]);
    char buf[8192]; size_t n = 0; ssize_t r;
    while (n + 1 < sizeof buf && (r = read(fd[0], buf + n, sizeof buf - 1 - n)) > 0) n += (size_t)r;
    buf[n] = 0; close(fd[0]);
    int st; if (waitpid(p, &st, 0) != p) { EXPECT_S(name, want_name(w, diag), "waitpid failed"); return; }
    char got[64];
    if (WIFEXITED(st)) {
        if (w == OUT_OK && !WEXITSTATUS(st) && diag) snprintf(got, sizeof got, strstr(buf, diag) ? "exit 0+text" : "exit 0, no text");
        else snprintf(got, sizeof got, "exit %d", WEXITSTATUS(st));
    }
    else if (WIFSIGNALED(st)) {
        int s = WTERMSIG(st);
        if (w == OUT_FAULT && (s == SIGSEGV || s == SIGBUS)) snprintf(got, sizeof got, "SIGSEGV/SIGBUS");
        else if (w == OUT_DIE && s == SIGABRT) snprintf(got, sizeof got, diag && strstr(buf, diag) ? "SIGABRT+text" : "SIGABRT, no text");
        else snprintf(got, sizeof got, "%s", sig_name(s));
    } else snprintf(got, sizeof got, "neither");
    EXPECT_S(name, want_name(w, diag), got);
}

// ---- the bodies that run in a child ------------------------------------------------------------------------------
static void b_prot_none(void) {   // the whole point: valid work on both kinds with the objects inaccessible
    NVNtexturePool *tp = dead_page(); NVNsamplerPool *sp = dead_page();
    if (!tp_init(tp, &g_mp, 4096, 512)) _exit(10);
    if (tp_mp(tp) != &g_mp) _exit(11);
    if (tp_off(tp) != 4096) _exit(12);
    if (tp_size(tp) != 512) _exit(13);
    if (!sp_init(sp, &g_mp, 8192, 256)) _exit(14);
    if (sp_mp(sp) != &g_mp) _exit(15);
    if (sp_off(sp) != 8192) _exit(16);
    if (sp_size(sp) != 256) _exit(17);
    if (nvn_dpool_base(tp, 1) != 0) _exit(18);
    if (nvn_dpool_base(sp, 0) != 0) _exit(19);
    tp_init(tp, &g_mp, 0, 256);                       // re-Initialize that fits the reserve: accepted, same base
    if (tp_size(tp) != 256 || tp_off(tp) != 0) _exit(20);
    if (nvn_dpool_base(tp, 1) != 0) _exit(21);
    tp_fin(tp); sp_fin(sp);                           // this story's contract: the reserve stays and the pool stays answerable
    if (tp_size(tp) != 256 || sp_size(sp) != 256) _exit(22);
    if (nvn_dpool_base(tp, 1) != 0) _exit(23);
    tp_init(tp, &g_mp, 64, 128);                      // re-Initialize after Finalize at the same address: refreshed
    if (tp_size(tp) != 128 || tp_off(tp) != 64) _exit(24);
    // the four register points: all of them turn (pool, ID) into a slot of the host's table, and none may read the object
    static NVNtexture tex; static NVNtextureView view; static NVNsampler samp; static NVNsamplerBuilder sb;
    tp_reg(tp, 0, &tex, &view); tp_reg_img(tp, 1, &tex, NULL);
    sp_reg(sp, 0, &samp); sp_reg_b(sp, 1, &sb);
    // and the two binds, which read the pool's base into the command buffer's own state. The command buffer IS host
    // storage (cmd_t), so that one lives in ordinary memory; its command memory comes from a host segment (pool NULL)
    NVNcommandBuffer cb;
    if (!cb_init(&cb, &g_dev)) _exit(25);
    cb_mem(&cb, NULL, 0, 0); cb_begin(&cb);
    cb_set_tp(&cb, tp); cb_set_sp(&cb, sp);
    if (CB(&cb)->tex_base != 0) _exit(26);
    if (CB(&cb)->samp_base != 0) _exit(27);
    _exit(0);
}
static void b_touch(void) {   // the control: with no pool call at all, the harness must see a deliberate access
    const volatile unsigned char *o = dead_page();
    unsigned char c = *o; (void)c;
    _exit(0);
}
static void b_exhaust(void) {   // one more pool than the table holds: a defined refusal, never shared numbering
    static NVNtexturePool tp[NDPOOL + 1];
    for (int i = 0; i <= NDPOOL; i++) tp_init(&tp[i], &g_mp, 0, 256);
    _exit(0);
}
static void b_size_zero(void) { static NVNtexturePool tp; tp_init(&tp, &g_mp, 0, 0); _exit(0); }
static void b_size_neg(void)  { static NVNtexturePool tp; tp_init(&tp, &g_mp, 0, -1); _exit(0); }
static void b_size_huge(void) { static NVNtexturePool tp; tp_init(&tp, &g_mp, 0, 1 << 28); _exit(0); }
static void b_grow_refused(void) {   // A is not the last entry any more, so growing it would run into B's numbering
    static NVNtexturePool a, b;
    tp_init(&a, &g_mp, 0, 256); tp_init(&b, &g_mp, 0, 256);
    tp_init(&a, &g_mp, 0, 4096);
    _exit(0);
}
static void b_grow_last(void) {   // the last entry may grow: accepted, and the next pool is numbered above the new reserve
    static NVNtexturePool a, b;
    tp_init(&a, &g_mp, 0, 256);
    tp_init(&a, &g_mp, 0, 1024);
    tp_init(&b, &g_mp, 0, 256);
    if (nvn_dpool_base(&a, 1) != 0) _exit(30);
    if (nvn_dpool_base(&b, 1) != 1024) _exit(31);
    _exit(0);
}
static void b_register_after_final(void) {   // the numbering survives Finalize, so the ID still lands right; the ordering bug is reported once
    static NVNtexturePool tp; static NVNtexture t;
    tp_init(&tp, &g_mp, 0, 256);
    tp_fin(&tp);
    tp_reg(&tp, 7, &t, NULL);
    _exit(0);
}
static void b_id_outside(void) {   // an ID above the pool's own size: today base + id lands in the next pool's numbering
    static NVNtexturePool tp; static NVNtexture t;
    tp_init(&tp, &g_mp, 0, 256);
    tp_reg(&tp, 256, &t, NULL);
    _exit(0);
}

// ---- in-process cases: these must pass, so they may not fault -----------------------------------------------------
static NVNtexturePool g_ta, g_tb; static NVNsamplerPool g_sa;
static void *reader(void *a) { for (int i = 0; i < 200000; i++) if (nvn_dpool_base(&g_ta, 1) != 0) *(int *)a = 1; return NULL; }
static void *writer(void *a) { (void)a; for (int i = 0; i < 20000; i++) tp_init(&g_tb, &g_mp, 0, 256); return NULL; }

// Several initializers at once, each taking a reserve of its own, so every one of them publishes a NEW total to Metal.
// This is the case the capacity has to survive: whoever leaves the critical section last may not put the total back to
// the one it computed. A watcher samples the published capacity throughout and fails if it is ever seen to go down.
enum { NPAR = 10 };
static NVNtexturePool g_par[NPAR];
static _Atomic int g_ready, g_go, g_watch_stop, g_cap_back;
static void *par_init(void *a) {
    int k = (int)(intptr_t)a;
    atomic_fetch_add(&g_ready, 1);
    while (!atomic_load(&g_go)) sched_yield();                 // released together, so the critical sections interleave
    tp_init(&g_par[k], &g_mp, 0, 256 * (k + 1));
    return NULL;
}
static void *cap_watch(void *a) {
    (void)a; int seen = mtl_tex_pool_n();
    while (!atomic_load(&g_watch_stop)) { int now = mtl_tex_pool_n(); if (now < seen) atomic_store(&g_cap_back, 1); seen = now; }
    return NULL;
}

// A reader of state that CHANGES while it reads: the writer re-Initializes one pool between two legal states (both fit
// its reserve, so the base stays). A reader must see one of those two, never a mixture of them and never a half-written
// entry -- which is what copying the whole entry out under the lock is for. Reading A's base, which never moves, proves
// nothing about that.
static _Atomic int g_coh_stop, g_coh_bad, g_coh_a, g_coh_b;
static void *coh_writer(void *a) {
    (void)a; for (long i = 0; !atomic_load(&g_coh_stop); i++) tp_init(&g_tb, &g_mp, i & 1 ? 0 : 4096, i & 1 ? 256 : 128);
    return NULL;
}
static void *coh_reader(void *a) {
    (void)a;
    for (long i = 0; i < 3000000; i++) {
        dpool_e e = dpool_get(1, &g_tb);
        int a_ = e.off == 0 && e.n == 256, b_ = e.off == 4096 && e.n == 128;
        if (!a_ && !b_) atomic_store(&g_coh_bad, 1);
        if (e.pool != &g_tb || e.base != 256 || e.reserved != 256 || e.mem != (const pool_t *)&g_mp) atomic_store(&g_coh_bad, 1);
        if (a_) atomic_store(&g_coh_a, 1);
        if (b_) atomic_store(&g_coh_b, 1);
        if (i > 300000 && atomic_load(&g_coh_a) && atomic_load(&g_coh_b)) break;
    }
    return NULL;
}

int main(void) {
    PFNNVNBOOTSTRAPLOADERPROC boot = (PFNNVNBOOTSTRAPLOADERPROC)h_nvnBootstrapLoader;
    gpa = (PFNNVNDEVICEGETPROCADDRESSPROC)boot("nvnDeviceGetProcAddress");
    EXPECT("bootstrap GetProcAddress is non-null", 1, gpa != NULL);
    tp_init = P(nvnTexturePoolInitialize); tp_fin = P(nvnTexturePoolFinalize); tp_reg = P(nvnTexturePoolRegisterTexture);
    tp_mp = P(nvnTexturePoolGetMemoryPool); tp_off = P(nvnTexturePoolGetMemoryOffset); tp_size = P(nvnTexturePoolGetSize);
    tp_reg_img = P(nvnTexturePoolRegisterImage);
    sp_init = P(nvnSamplerPoolInitialize); sp_fin = P(nvnSamplerPoolFinalize);
    sp_mp = P(nvnSamplerPoolGetMemoryPool); sp_off = P(nvnSamplerPoolGetMemoryOffset); sp_size = P(nvnSamplerPoolGetSize);
    sp_reg = P(nvnSamplerPoolRegisterSampler); sp_reg_b = P(nvnSamplerPoolRegisterSamplerBuilder);
    cb_init = P(nvnCommandBufferInitialize); cb_mem = P(nvnCommandBufferAddCommandMemory);
    cb_begin = P(nvnCommandBufferBeginRecording);
    cb_set_tp = P(nvnCommandBufferSetTexturePool); cb_set_sp = P(nvnCommandBufferSetSamplerPool);

    puts("-- the object is the game's: the host may not touch it (child processes) --");
    run("inaccessible object: getters, registers and binds all work", OUT_OK, NULL, b_prot_none);
    run("control: a deliberate access to that object is seen", OUT_FAULT, NULL, b_touch);
    puts("-- refusals must be loud, never silent numbering (child processes) --");
    run("one pool more than the table holds", OUT_DIE, "pools exceed", b_exhaust);
    run("size 0 refused", OUT_DIE, "size", b_size_zero);
    run("negative size refused", OUT_DIE, "size", b_size_neg);
    run("size above the host's ID ceiling refused", OUT_DIE, "size", b_size_huge);
    run("growing a pool that is not the last one refused", OUT_DIE, "grow", b_grow_refused);
    run("growing the last pool accepted, next numbered above it", OUT_OK, NULL, b_grow_last);
    run("an ID outside the pool's own size refused", OUT_DIE, "outside", b_id_outside);
    run("a descriptor registered after Finalize is reported", OUT_OK, "registered after Finalize", b_register_after_final);

    puts("-- the state, read back in this process --");
    EXPECT("texture pool A: Initialize succeeds", 1, tp_init(&g_ta, &g_mp, 512, 256));
    EXPECT("A's memory pool comes back", 1, tp_mp(&g_ta) == &g_mp);
    EXPECT("A's offset comes back", 512, tp_off(&g_ta));
    EXPECT("A's size comes back", 256, tp_size(&g_ta));
    EXPECT("A is numbered from 0", 0, nvn_dpool_base(&g_ta, 1));
    EXPECT("sampler pool: Initialize succeeds", 1, sp_init(&g_sa, &g_mp, 16, 64));
    EXPECT("the sampler pool's size comes back", 64, sp_size(&g_sa));
    EXPECT("samplers are numbered apart from textures", 0, nvn_dpool_base(&g_sa, 0));
    EXPECT("texture pool B: Initialize succeeds", 1, tp_init(&g_tb, &g_mp, 0, 256));
    EXPECT("B is numbered above A's reserve", 256, nvn_dpool_base(&g_tb, 1));
    EXPECT("re-Initialize inside the reserve keeps the base", 0, nvn_dpool_base(&g_ta, 1) | !tp_init(&g_ta, &g_mp, 0, 128));
    EXPECT("and the new size is what comes back", 128, tp_size(&g_ta));
    tp_fin(&g_ta);
    EXPECT("after Finalize the pool still answers", 128, tp_size(&g_ta));
    EXPECT("after Finalize the base is still its own", 0, nvn_dpool_base(&g_ta, 1));

    puts("-- the capacity published to Metal --");
    mtl_set_tex_pool_n(512); mtl_set_tex_pool_n(256);
    EXPECT("a lower capacity published later never takes effect", 512, mtl_tex_pool_n());
    { pthread_t th[NPAR], w; int before = g_tnext;
      pthread_create(&w, NULL, cap_watch, NULL);
      for (int k = 0; k < NPAR; k++) pthread_create(&th[k], NULL, par_init, (void *)(intptr_t)k);
      while (atomic_load(&g_ready) < NPAR) sched_yield();
      atomic_store(&g_go, 1);
      for (int k = 0; k < NPAR; k++) pthread_join(th[k], NULL);
      atomic_store(&g_watch_stop, 1); pthread_join(w, NULL);
      int sum = before; for (int k = 0; k < NPAR; k++) sum += 256 * (k + 1);
      EXPECT("10 initializers at once: each got a reserve of its own", sum, g_tnext);
      EXPECT("the published capacity was never seen to go back", 0, atomic_load(&g_cap_back));
      EXPECT("and it ends at the whole numbering, not at one of them", sum, mtl_tex_pool_n());
      int overlap = 0;
      for (int k = 0; k < NPAR; k++) for (int j = k + 1; j < NPAR; j++) {
          int bk = nvn_dpool_base(&g_par[k], 1), bj = nvn_dpool_base(&g_par[j], 1);
          if (bk < bj ? bk + 256 * (k + 1) > bj : bj + 256 * (j + 1) > bk) overlap = 1; }
      EXPECT("no two of them share any numbering", 0, overlap); }

    puts("-- reading state while it changes --");
    { pthread_t r1, r2, w; int bad = 0;
      pthread_create(&r1, NULL, reader, &bad); pthread_create(&r2, NULL, reader, &bad); pthread_create(&w, NULL, writer, NULL);
      pthread_join(r1, NULL); pthread_join(r2, NULL); pthread_join(w, NULL);
      EXPECT("readers never see a base that was not assigned", 0, bad); }
    { pthread_t w, r1, r2;
      pthread_create(&w, NULL, coh_writer, NULL);
      pthread_create(&r1, NULL, coh_reader, NULL); pthread_create(&r2, NULL, coh_reader, NULL);
      pthread_join(r1, NULL); pthread_join(r2, NULL);
      atomic_store(&g_coh_stop, 1); pthread_join(w, NULL);
      EXPECT("a pool re-Initialized under them: only states it was given", 0, atomic_load(&g_coh_bad));
      EXPECT("and both of those states were actually seen", 1, atomic_load(&g_coh_a) && atomic_load(&g_coh_b)); }

    printf("== %d checks, %d failed ==\n", g_n, g_fail);
    return g_fail != 0;
}
