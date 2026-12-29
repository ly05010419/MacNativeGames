"""Breath of the Wild NS2 (GAME_BOTW2) write-back late-slots, tiny coalescing, render-alias, barrier, and kill-switch tests.

Verifies on a real Metal 4 GPU that:
1. GAME_BOTW2 runs the full BotW write-back GPU probe (512x512 RGBA8 nvnfmt=0x25 late-slot commit with edge-page
   neighbour preservation, 1x1/tiny coalescing, cross-frame two-color Flush vs Invalidate, interleaved Frame F / F+1
   render-alias safety, full-cover & partial-range GPU copy superseding, tiny-render zero-overwrite cancellation).
2. Deterministic barrier test pausing between wb_note and botw_late_commit with injected allocation failure proves
   a concurrent FlushMappedRange never loses the writeback (falls back cleanly to synchronous readback).
3. Deterministic concurrent mid-copy barrier test pausing late_land while c->busy == 1 proves FlushMappedRange waits
   for active copy completion via botw_late_sync_busy and reads a uniform whole-frame image (zero torn pixels).
4. Each kill switch (TOTK_BOTW_LATE_WB=0, TOTK_BOTW_TINY_WB=0, TOTK_BOTW_SAMPLED_COPY=0) tested INDIVIDUALLY in its
   own process disables only that feature while leaving the other two active.
"""
from pathlib import Path
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_writeback_pool_end import NO_METAL4, build, build_and_run, games, metal4_sdk  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

COMMON_PREAMBLE = r"""
#include NVN_MTL_M
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/ucontext.h>

static void (*g_prepare)(void *, size_t);
static int (*g_fault)(void *, int, void *);
void dm_guest_write_prep_register(void (*fn)(void *, size_t)) { g_prepare = fn; }
void dm_guest_write_prepare(void *at, size_t n) { if (g_prepare) g_prepare(at, n); }
void dm_fault_hook_register(int (*fn)(void *, int, void *)) { g_fault = fn; }
__thread sigjmp_buf *runtime_fault_guard;
static void stopped(int sig, siginfo_t *info, void *context) {
    if (sig == SIGSEGV || sig == SIGBUS) {
        if (g_fault && g_fault(info->si_addr, (((ucontext_t *)context)->uc_mcontext->__es.__esr & 0x40) != 0, context)) return;
        if (runtime_fault_guard) { sigjmp_buf *guard = runtime_fault_guard; runtime_fault_guard = NULL; siglongjmp(*guard, 1); }
    }
    signal(sig, SIG_DFL); raise(sig);
}
static void install_handlers(void) {
    struct sigaction action = {.sa_sigaction = stopped, .sa_flags = SA_SIGINFO};
    sigaction(SIGSEGV, &action, NULL); sigaction(SIGBUS, &action, NULL);
    alarm(60);
    setenv("TOTK_PROBE_GPU", "1", 1); setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1);
}
"""

BARRIER_HARNESS = COMMON_PREAMBLE + r"""
/* Deterministic barrier tests:
   (A) Pause between wb_note and botw_late_commit while injecting allocation failure (g_late_test_inject_fail=1):
       game thread calls FlushMappedRange mid-window, blocks on nvn_replay_enter (because late_fence is still 0),
       then botw_late_commit fails allocation and releases replay_enter -> FlushMappedRange falls back synchronously
       and lands 100% of pixels with ZERO loss!
   (B) Pause late_land while c->busy==1 during Frame 2 (green=192) over Frame 1 (green=64):
       game thread calls FlushMappedRange, enters botw_late_sync_busy, waits until late_land finishes, and observes
       100% uniform green=192 with ZERO torn pixels! */
static pthread_mutex_t g_rep_mu = PTHREAD_MUTEX_INITIALIZER;
void nvn_replay_enter(void) { pthread_mutex_lock(&g_rep_mu); }
void nvn_replay_leave(void) { pthread_mutex_unlock(&g_rep_mu); }

static pthread_mutex_t g_bmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_bcv = PTHREAD_COND_INITIALIZER;
static int g_flusher_started, g_flusher_done;
static const pool_t *g_test_pool;
static size_t g_test_off;
static void (*g_flush_fn)(const NVNmemoryPool *, ptrdiff_t, size_t);

static void *flusher_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_bmu);
    g_flusher_started = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    g_flush_fn((const NVNmemoryPool *)g_test_pool, (ptrdiff_t)g_test_off + 1, 2);
    pthread_mutex_lock(&g_bmu);
    g_flusher_done = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    return NULL;
}

static int g_busy_hit, g_busy_go;
static void on_late_busy(void) {
    pthread_mutex_lock(&g_bmu);
    g_busy_hit = 1;
    pthread_cond_broadcast(&g_bcv);
    while (!g_busy_go) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
}

static int g_fly_hit, g_fly_go;
static void on_wb_fly_before_write(void) {
    pthread_mutex_lock(&g_bmu);
    g_fly_hit = 1;
    pthread_cond_broadcast(&g_bcv);
    while (!g_fly_go) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
}

static int g_inv_started, g_inv_done;
static int g_inv_pause_hit, g_inv_pause_go, g_inv_pause_once;
static void on_inv_after_late_wait(void) {
    pthread_mutex_lock(&g_bmu);
    if (!g_inv_pause_once) {
        g_inv_pause_once = 1;
        g_inv_pause_hit = 1;
        pthread_cond_broadcast(&g_bcv);
        while (!g_inv_pause_go) pthread_cond_wait(&g_bcv, &g_bmu);
    }
    pthread_mutex_unlock(&g_bmu);
}
static void *invalidator_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_bmu);
    g_inv_started = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    mtl_pool_invalidate(g_test_pool, g_test_off + 1, 2);
    pthread_mutex_lock(&g_bmu);
    g_inv_done = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    return NULL;
}

int main(void) {
    install_handlers();
    if (![MTLCreateSystemDefaultDevice() supportsFamily:MTLGPUFamilyMetal4]) return 77;
    mtl_init();
    extern void *nvn_slot_fn(const char *name);
    g_flush_fn = nvn_slot_fn("nvnMemoryPoolFlushMappedRange");

    unsigned side = 512, bpp = 4;
    tex_t mask = {.serial = 0xffffdd01, .d = {.width = side, .height = side, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
        .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&mask.d, &mask.L);
    size_t pg = (size_t)getpagesize(), off = 4096;
    size_t span = (off + mask.L.size + pg * 2 - 1) & ~(pg - 1);
    uint8_t *backing = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (backing == MAP_FAILED) MDIE("barrier mmap");
    uint8_t *lm = backing + off;
    pool_t pool = {.magic = MAGIC('P','O','O','L'), .mem = backing, .size = span, .flags = 0x24};
    mask.mem = lm; mask.pool = &pool;
    g_test_pool = &pool; g_test_off = off;
    mtl_pool_add(backing, span); nvn_dirty_add_range(backing, span);

    MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:side height:side mipmapped:NO];
    md.storageMode = MTLStorageModePrivate; md.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> rendered = [g_dev newTextureWithDescriptor:md];
    if (!rendered) MDIE("barrier texture");
    res_add(rendered); serial_put(mask.serial, rendered);

    for (int k = 0; k < LATE_LEARN; k++) late_count(mask.serial);
    if (late_ring(mask.serial) < 0) MDIE("barrier: mask not learned");

    /* (A) Pause between wb_note and botw_late_commit with injected allocation failure. */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
    rp.renderTargetWidth = rp.renderTargetHeight = side;
    id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
    wb_note(&mask);

    /* Confirm late_fence is STILL 0 while late_pending == fence (not prematurely armed). */
    pthread_mutex_lock(&g_smu);
    wb_ent *e = nvn_hm_get(&g_wb, &mask.serial);
    if (!e || e->late_fence != 0 || e->late_pending != e->fence) MDIE("barrier A: premature late_fence arm before commit");
    pthread_mutex_unlock(&g_smu);

    /* Start game thread calling FlushMappedRange right now while submit thread holds replay_enter! */
    g_flusher_started = g_flusher_done = 0;
    pthread_t thr;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create A");
    pthread_mutex_lock(&g_bmu);
    while (!g_flusher_started) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    /* Give flusher time to pop g_wb and hit nvn_replay_enter() — it MUST NOT finish early! */
    for (int w = 0; w < 50; w++) {
        pthread_mutex_lock(&g_smu); int gone = nvn_hm_get(&g_wb, &mask.serial) == NULL; pthread_mutex_unlock(&g_smu);
        if (gone) break;
        usleep(1000);
    }
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_flusher_done) MDIE("barrier A: FlushMappedRange returned before botw_late_commit ran!");
    pthread_mutex_unlock(&g_bmu);

    /* Inject allocation failure in botw_late_commit, commit, and release replay_enter! */
    atomic_store(&g_late_test_inject_fail, 1);
    mtl_sub_commit();
    atomic_store(&g_late_test_inject_fail, 0);
    nvn_replay_leave();
    pthread_join(thr, NULL);
    /* Verify synchronous fallback landed EVERY SINGLE PIXEL! */
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 255) MDIE("barrier A: alloc failure lost pixel %zu (%u != 255)", i, lm[i * bpp + 1]);
    }

    /* (B) Concurrent mid-copy barrier: Frame 1 = green 64, Frame 2 = green 192 paused while c->busy == 1. */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 64.0 / 255.0, 0, 1);
    id<MTL4RenderCommandEncoder> en1 = enc_r_begin(rp); enc_r_end(en1);
    wb_note(&mask); mtl_sub_commit();
    nvn_replay_leave();
    g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);
    mtl_finish();
    for (size_t i = 0; i < (size_t)side * side; i++) if (lm[i * bpp + 1] != 64) MDIE("barrier B: Frame 1 pixel %zu != 64", i);

    g_busy_hit = g_busy_go = 0;
    g_late_test_on_busy = on_late_busy;
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 192.0 / 255.0, 0, 1);
    id<MTL4RenderCommandEncoder> en2 = enc_r_begin(rp); enc_r_end(en2);
    wb_note(&mask); mtl_sub_commit();
    nvn_replay_leave();

    /* Wait until Metal completion thread enters late_land with c->busy == 1. */
    pthread_mutex_lock(&g_bmu);
    while (!g_busy_hit) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);

    /* Launch FlushMappedRange while c->busy == 1: it MUST wait in botw_late_sync_busy until copy completes! */
    g_flusher_started = g_flusher_done = 0;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create B");
    pthread_mutex_lock(&g_bmu);
    while (!g_flusher_started) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_flusher_done) MDIE("barrier B: FlushMappedRange returned while late_land was busy mid-copy!");
    g_busy_go = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    pthread_join(thr, NULL);
    g_late_test_on_busy = NULL;
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 192) MDIE("barrier B: torn read after FlushMappedRange at pixel %zu (%u != 192)", i, lm[i * bpp + 1]);
    }

    /* (C1) Unlinked in-flight writeback record (g_wb_fly) observed by production mtl_sub_copy:
       FlushMappedRange unlinks non-learned target from g_wb and pauses before writing; submit thread runs
       production mtl_sub_copy writing 0x77 over the first half; FlushMappedRange resumes and MUST preserve 0x77
       while landing green=255 in the uncovered second half! */
    tex_t unlearned = mask; unlearned.serial = 0xffffdd09;
    serial_put(unlearned.serial, rendered);
    size_t half = unlearned.L.size / 2;
    size_t src_span = (half + pg - 1) & ~(pg - 1);
    uint8_t *copy_src = mmap(NULL, src_span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (copy_src == MAP_FAILED) MDIE("barrier C1 mmap");
    mtl_pool_add(copy_src, src_span); nvn_dirty_add_range(copy_src, src_span);
    dm_guest_write_prepare(copy_src, src_span); memset(copy_src, 0x77, half);
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);

    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
    id<MTL4RenderCommandEncoder> en_c1 = enc_r_begin(rp); enc_r_end(en_c1);
    wb_note(&unlearned); mtl_sub_commit();
    nvn_replay_leave();
    mtl_finish();

    g_fly_hit = g_fly_go = 0;
    g_wb_fly_test_before_write = on_wb_fly_before_write;
    g_flusher_started = g_flusher_done = 0;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create C1");
    pthread_mutex_lock(&g_bmu);
    while (!g_fly_hit) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);

    /* Confirm unlearned is ALREADY unlinked from g_wb while paused in g_wb_fly! */
    pthread_mutex_lock(&g_smu);
    if (nvn_hm_get(&g_wb, &unlearned.serial) != NULL) MDIE("barrier C1: entry still in g_wb");
    pthread_mutex_unlock(&g_smu);

    /* Submit thread runs production mtl_sub_copy over the first half while entry is unlinked in g_wb_fly! */
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    mtl_sub_copy((uint64_t)(uintptr_t)copy_src, (uint64_t)(uintptr_t)lm, half);
    mtl_sub_commit();
    nvn_replay_leave();
    mtl_finish();

    pthread_mutex_lock(&g_bmu);
    g_fly_go = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    pthread_join(thr, NULL);
    g_wb_fly_test_before_write = NULL;

    for (size_t i = 0; i < half; i++) {
        if (lm[i] != 0x77) MDIE("barrier C1: unlinked Flush overwrote mtl_sub_copy byte %zu (%u != 0x77)", i, lm[i]);
    }
    for (size_t i = half / bpp; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 255) MDIE("barrier C1: unlinked Flush dropped uncovered pixel %zu (%u != 255)", i, lm[i * bpp + 1]);
    }

    /* (C2) Concurrent InvalidateMappedRange waits on g_wb_fly_cv while FlushMappedRange holds unlinked entry! */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 200.0 / 255.0, 0, 1);
    id<MTL4RenderCommandEncoder> en_c2 = enc_r_begin(rp); enc_r_end(en_c2);
    wb_note(&unlearned); mtl_sub_commit();
    nvn_replay_leave();
    mtl_finish();

    g_fly_hit = g_fly_go = 0;
    g_wb_fly_test_before_write = on_wb_fly_before_write;
    g_flusher_started = g_flusher_done = 0;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create C2 flush");
    pthread_mutex_lock(&g_bmu);
    while (!g_fly_hit) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);

    g_inv_started = g_inv_done = 0;
    pthread_t inv_thr;
    if (pthread_create(&inv_thr, NULL, invalidator_thread, NULL)) MDIE("pthread_create C2 inv");
    pthread_mutex_lock(&g_bmu);
    while (!g_inv_started) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_inv_done) MDIE("barrier C2: InvalidateMappedRange returned before unlinked Flush finished!");
    g_fly_go = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    pthread_join(inv_thr, NULL);
    pthread_join(thr, NULL);
    g_wb_fly_test_before_write = NULL;
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 200) MDIE("barrier C2: InvalidateMappedRange observed incomplete pixel %zu (%u != 200)", i, lm[i * bpp + 1]);
    }
    serial_del(unlearned.serial);
    nvn_dirty_remove_range(copy_src); mtl_pool_del(copy_src); munmap(copy_src, src_span);

    /* (D) 3-thread InvalidateMappedRange + Submit arm + Flush handoff barrier (g_late_arm_gen):
       1. Submit renders green=222 into learned mask and calls wb_note (BEFORE mtl_sub_commit -> g_late_fly empty).
       2. Invalidate snapshots arm0, sees empty g_late_fly, and pauses BEFORE acquiring g_smu.
       3. Submit calls mtl_sub_commit (arms late job + bumps g_late_arm_gen) and Flush runs to completion
          (unlinking g_wb and clearing g_wb_fly -> BOTH g_wb and g_wb_fly are now empty!).
       4. Invalidate resumes: g_late_arm_gen != arm0 forces retry of botw_late_wait_range -> awaits GPU + late_land
          and observes 100% uniform green=222 pixels without mtl_finish()! */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 222.0 / 255.0, 0, 1);
    id<MTL4RenderCommandEncoder> en_d = enc_r_begin(rp); enc_r_end(en_d);
    wb_note(&mask);

    g_inv_started = g_inv_done = g_inv_pause_hit = g_inv_pause_go = g_inv_pause_once = 0;
    g_inv_test_after_late_wait = on_inv_after_late_wait;
    if (pthread_create(&inv_thr, NULL, invalidator_thread, NULL)) MDIE("pthread_create D inv");
    pthread_mutex_lock(&g_bmu);
    while (!g_inv_pause_hit) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);

    /* Hold g_late_land_mu across commit + Flush + Invalidate resume so c stays in g_late_fly with c->busy == 0:
       Flush does not block in botw_late_sync_busy and empties g_wb & g_wb_fly, while late_land cannot finish until
       we verify Invalidate actually retried botw_late_wait_range via g_late_arm_gen != arm0! */
    pthread_mutex_lock(&g_late_land_mu);
    mtl_sub_commit();
    nvn_replay_leave();

    /* Flush hands off and removes fly so BOTH g_wb AND g_wb_fly are empty before Invalidate resumes! */
    uint64_t freed_d0 = atomic_load(&g_late_freed);
    g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);
    if (atomic_load(&g_late_freed) != freed_d0 + 1) MDIE("barrier D: Flush did not hand off learned mask");
    pthread_mutex_lock(&g_smu);
    if (nvn_hm_get(&g_wb, &mask.serial) != NULL || g_wb_fly != NULL) MDIE("barrier D: g_wb or g_wb_fly not empty");
    pthread_mutex_unlock(&g_smu);

    /* Resume Invalidate while c is still pending in g_late_fly: MUST see g_late_arm_gen != arm0 and wait! */
    pthread_mutex_lock(&g_bmu);
    g_inv_pause_go = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_inv_done) MDIE("barrier D: Invalidate returned early despite g_late_arm_gen bump!");
    pthread_mutex_unlock(&g_bmu);

    /* Release g_late_land_mu -> late_land writes green=222 and wakes Invalidate on g_late_cv! */
    pthread_mutex_unlock(&g_late_land_mu);
    pthread_join(inv_thr, NULL);
    g_inv_test_after_late_wait = NULL;
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 222) MDIE("barrier D: 3-thread Invalidate missed late job at pixel %zu (%u != 222)", i, lm[i * bpp + 1]);
    }

    mtl_finish(); serial_del(mask.serial); defer_obj_release(rendered);
    nvn_dirty_remove_range(backing); mtl_pool_del(backing); munmap(backing, span);
    puts("ok: bw2 barrier tests passed");
    return 0;
}
"""

KILLSWITCH_HARNESS = COMMON_PREAMBLE + r"""
/* Tests each kill-switch independently according to argv[1] = "late" | "tiny" | "alias",
   verifying the targeted switch is OFF while the other two features remain ON. */
int main(int argc, char **argv) {
    install_handlers();
    if (argc < 2) MDIE("missing mode");
    int off_late = !strcmp(argv[1], "late");
    int off_tiny = !strcmp(argv[1], "tiny");
    int off_alias = !strcmp(argv[1], "alias");
    if (![MTLCreateSystemDefaultDevice() supportsFamily:MTLGPUFamilyMetal4]) return 77;
    mtl_init();

    extern void *nvn_slot_fn(const char *name);
    void (*flush)(const NVNmemoryPool *, ptrdiff_t, size_t) = nvn_slot_fn("nvnMemoryPoolFlushMappedRange");
    tex_t mask = {.serial = 0xffffcc01, .d = {.width = 512, .height = 512, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
        .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&mask.d, &mask.L);
    size_t pg = (size_t)getpagesize();
    size_t span = (mask.L.size + pg * 2 - 1) & ~(pg - 1);
    uint8_t *mem = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) MDIE("killswitch mmap");
    pool_t pool = {.magic = MAGIC('P','O','O','L'), .mem = mem, .size = span, .flags = 0x24};
    mask.mem = mem; mask.pool = &pool;
    mtl_pool_add(mem, span); nvn_dirty_add_range(mem, span);
    MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:512 height:512 mipmapped:NO];
    md.storageMode = MTLStorageModePrivate; md.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> rendered = [g_dev newTextureWithDescriptor:md];
    if (!rendered) MDIE("killswitch mask texture");
    res_add(rendered); serial_put(mask.serial, rendered);

    for (int k = 0; k < LATE_LEARN; k++) late_count(mask.serial);
    if (late_ring(mask.serial) < 0) MDIE("killswitch: mask slot not created");
    dm_guest_write_prepare(mem, span); memset(mem, 0, span);
    mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = rendered; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(.25, 1, .75, 1);
    rp.renderTargetWidth = rp.renderTargetHeight = 512;
    id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
    wb_note(&mask);

    /* Check sampled-copy / render-alias switch state. */
    tex_t sampled = mask; sampled.serial = mask.serial + 1;
    void *al = botw_render_alias(&sampled, (__bridge const void *)rendered);
    if (off_alias && al != NULL) MDIE("TOTK_BOTW_SAMPLED_COPY=0 still aliased");
    if (!off_alias && al != (__bridge void *)rendered) MDIE("render-alias unexpectedly off in mode %s", argv[1]);

    mtl_sub_commit();
    /* Check late-slot switch state after commit armed late_fence. */
    pthread_mutex_lock(&g_smu);
    wb_ent *e = nvn_hm_get(&g_wb, &mask.serial);
    uint64_t lf = e ? e->late_fence : 99;
    pthread_mutex_unlock(&g_smu);
    if (off_late && lf != 0) MDIE("TOTK_BOTW_LATE_WB=0 still armed late_fence=%llu", (unsigned long long)lf);
    if (!off_late && lf == 0) MDIE("late-wb unexpectedly unarmed in mode %s", argv[1]);

    uint64_t freed0 = atomic_load(&g_late_freed);
    flush((const NVNmemoryPool *)&pool, 1, 2);
    if (off_late) {
        if (atomic_load(&g_late_freed) != freed0) MDIE("TOTK_BOTW_LATE_WB=0 still used late filter");
        if (mem[1] != 255) MDIE("TOTK_BOTW_LATE_WB=0 synchronous fallback did not land green (%u)", mem[1]);
    } else {
        if (atomic_load(&g_late_freed) != freed0 + 1) MDIE("late filter did not hand off in mode %s", argv[1]);
        mtl_finish();
        if (mem[1] != 255) MDIE("late landing did not write green in mode %s (%u)", argv[1], mem[1]);
    }

    /* Check tiny writeback switch state. */
    tex_t tiny = {.serial = 0xffffcc02, .d = {.width = 1, .height = 1, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA32F, .flags = 0x40,
        .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&tiny.d, &tiny.L);
    tiny.mem = mem; tiny.pool = &pool;
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:1 height:1 mipmapped:NO];
    td.storageMode = MTLStorageModePrivate; td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> ttex = [g_dev newTextureWithDescriptor:td];
    if (!ttex) MDIE("killswitch tiny texture");
    res_add(ttex);
    dm_guest_write_prepare(mem, pg); memset(mem, 0, pg);
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *trp = [MTL4RenderPassDescriptor new];
    trp.colorAttachments[0].texture = ttex; trp.colorAttachments[0].loadAction = MTLLoadActionClear;
    trp.colorAttachments[0].storeAction = MTLStoreActionStore;
    trp.colorAttachments[0].clearColor = MTLClearColorMake(.25, .5, .75, 1);
    trp.renderTargetWidth = trp.renderTargetHeight = 1;
    id<MTL4RenderCommandEncoder> ten = enc_r_begin(trp); enc_r_end(ten);
    botw_tiny_note(&tiny, (__bridge const void *)ttex);
    mtl_sub_commit(); mtl_finish();
    const float want[4] = {.25f, .5f, .75f, 1.0f};
    for (int c = 0; c < 4; c++) {
        float expv = off_tiny ? 0.0f : want[c];
        if (((float *)mem)[c] != expv) MDIE("tiny mode %s channel %d: %g != %g", argv[1], c, ((float *)mem)[c], expv);
    }

    res_remove(ttex); serial_del(mask.serial); defer_obj_release(rendered); mtl_finish();
    nvn_dirty_remove_range(mem); mtl_pool_del(mem); munmap(mem, span);
    printf("ok: bw2 kill switch %s verified\n", argv[1]);
    return 0;
}
"""


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64' and shutil.which('xcrun') and metal4_sdk(),
                     'macOS on Apple silicon with a Metal 4 SDK')
class Botw2Writeback(unittest.TestCase):
    def _bw2_game(self):
        for game in games():
            if game[0] == 'botw ns2':
                return game
        self.fail('botw ns2 game config not found in test_writeback_pool_end.games()')

    def test_bw2_gpu_writeback_probe(self):
        game = self._bw2_game()
        with tempfile.TemporaryDirectory() as out:
            code, output = build_and_run(game, out, on_the_gpu=True)
        if code == NO_METAL4:
            self.skipTest('no Metal 4 GPU')
        self.assertEqual(code, 0, output[-3000:])
        self.assertIn("\nthe renderer's own probe\n", f'\n{output}')
        self.assertRegex(output, r'(?m)^ok: \d{6,} checks$')

    def test_bw2_barriers_alloc_fail_and_concurrent_busy(self):
        game = self._bw2_game()
        with tempfile.TemporaryDirectory() as out:
            harness = Path(out) / 'bw2_barrier_probe.m'
            harness.write_text(BARRIER_HARNESS)
            code, prog = build(game, out, main=harness, on_the_gpu=True)
            self.assertEqual(code, 0, str(prog)[-3000:])
            run = subprocess.run([str(prog)], capture_output=True, text=True, timeout=60)
        if run.returncode == NO_METAL4:
            self.skipTest('no Metal 4 GPU')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
        self.assertIn('ok: bw2 barrier tests passed', run.stdout)

    def test_bw2_individual_kill_switches(self):
        game = self._bw2_game()
        with tempfile.TemporaryDirectory() as out:
            harness = Path(out) / 'bw2_killswitch_probe.m'
            harness.write_text(KILLSWITCH_HARNESS)
            code, prog = build(game, out, main=harness, on_the_gpu=True)
            self.assertEqual(code, 0, str(prog)[-3000:])
            cases = [
                ('late', {'TOTK_BOTW_LATE_WB': '0'}),
                ('tiny', {'TOTK_BOTW_TINY_WB': '0'}),
                ('alias', {'TOTK_BOTW_SAMPLED_COPY': '0'}),
            ]
            for mode, extra_env in cases:
                with self.subTest(kill_switch=mode):
                    env = {k: v for k, v in os.environ.items()
                           if k not in ('TOTK_BOTW_LATE_WB', 'TOTK_BOTW_TINY_WB', 'TOTK_BOTW_SAMPLED_COPY')}
                    env.update(extra_env)
                    run = subprocess.run([str(prog), mode], env=env, capture_output=True, text=True, timeout=60)
                    if run.returncode == NO_METAL4:
                        self.skipTest('no Metal 4 GPU')
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
                    self.assertIn(f'ok: bw2 kill switch {mode} verified', run.stdout)


if __name__ == '__main__':
    unittest.main()
