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
static int g_inv_chk_hit, g_inv_chk_go, g_inv_chk_once;
static void on_inv_before_late_check(void) {
    pthread_mutex_lock(&g_bmu);
    if (!g_inv_chk_once) {
        g_inv_chk_once = 1;
        g_inv_chk_hit = 1;
        pthread_cond_broadcast(&g_bcv);
        while (!g_inv_chk_go) pthread_cond_wait(&g_bcv, &g_bmu);
    }
    pthread_mutex_unlock(&g_bmu);
}
typedef struct {
    tex_t *t;
    id<MTLTexture> tex;
    double green;
    int noted;
    int commit_go;
    int committed;
} f1_sub_arg;
static void *f1_submit_thread(void *arg) {
    f1_sub_arg *a = (f1_sub_arg *)arg;
    nvn_replay_enter();
    mtl_sub_begin(); op_hdr end = {OP_END, 8}; mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *rp = [MTL4RenderPassDescriptor new];
    rp.colorAttachments[0].texture = a->tex; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, a->green, 0, 1);
    rp.renderTargetWidth = rp.renderTargetHeight = a->t->d.width;
    id<MTL4RenderCommandEncoder> en = enc_r_begin(rp); enc_r_end(en);
    wb_note(a->t);
    botw_wb_stage_encode();
    pthread_mutex_lock(&g_bmu);
    a->noted = 1;
    pthread_cond_broadcast(&g_bcv);
    while (!a->commit_go) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    mtl_sub_commit();
    nvn_replay_leave();
    pthread_mutex_lock(&g_bmu);
    a->committed = 1;
    pthread_cond_broadcast(&g_bcv);
    pthread_mutex_unlock(&g_bmu);
    return NULL;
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

    /* (A1) HALF 1 fast-path: FlushMappedRange mid-submission (between wb_note and botw_late_commit) returns
       IMMEDIATELY while submit thread still holds nvn_replay_enter(), with ZERO replay_enter stall, and
       botw_late_commit + late_land still land 100% of pixels cleanly! */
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

    /* Confirm late_pending == fence (pre-reserved) while late_fence is still 0 before botw_late_commit. */
    pthread_mutex_lock(&g_smu);
    wb_ent *e = nvn_hm_get(&g_wb, &mask.serial);
    if (!e || e->late_fence != 0 || e->late_pending != e->fence) MDIE("barrier A1: expected late_pending == fence, late_fence == 0");
    pthread_mutex_unlock(&g_smu);

    /* Start game thread calling FlushMappedRange right now while submit thread holds replay_enter!
       It MUST complete WITHOUT waiting for nvn_replay_leave()! */
    uint64_t freed_a1 = atomic_load(&g_late_freed);
    g_flusher_started = g_flusher_done = 0;
    pthread_t thr;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create A1");
    pthread_join(thr, NULL);
    if (atomic_load(&g_late_freed) != freed_a1 + 1) MDIE("barrier A1: FlushMappedRange did not fast-hand-off late_pending");
    mtl_sub_commit();
    nvn_replay_leave();
    mtl_finish();
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 255) MDIE("barrier A1: fast late_pending handoff lost pixel %zu (%u != 255)", i, lm[i * bpp + 1]);
    }

    /* (A2) Allocation-failure fallback: inject reservation failure in botw_late_note (g_late_test_inject_fail=1).
       e->late_pending stays 0 -> concurrent FlushMappedRange MUST block on nvn_replay_enter() and land 100% synchronously! */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    id<MTL4RenderCommandEncoder> en_a2 = enc_r_begin(rp); enc_r_end(en_a2);
    atomic_store(&g_late_test_inject_fail, 1);
    wb_note(&mask);
    atomic_store(&g_late_test_inject_fail, 0);

    pthread_mutex_lock(&g_smu);
    e = nvn_hm_get(&g_wb, &mask.serial);
    if (!e || e->late_fence != 0 || e->late_pending != 0) MDIE("barrier A2: alloc failure still set late_pending/late_fence");
    pthread_mutex_unlock(&g_smu);

    g_flusher_started = g_flusher_done = 0;
    if (pthread_create(&thr, NULL, flusher_thread, NULL)) MDIE("pthread_create A2");
    pthread_mutex_lock(&g_bmu);
    while (!g_flusher_started) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    for (int w = 0; w < 50; w++) {
        pthread_mutex_lock(&g_smu); int gone = nvn_hm_get(&g_wb, &mask.serial) == NULL; pthread_mutex_unlock(&g_smu);
        if (gone) break;
        usleep(1000);
    }
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_flusher_done) MDIE("barrier A2: FlushMappedRange returned early despite allocation failure!");
    pthread_mutex_unlock(&g_bmu);

    mtl_sub_commit();
    nvn_replay_leave();
    pthread_join(thr, NULL);
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 255) MDIE("barrier A2: alloc failure fallback lost pixel %zu (%u != 255)", i, lm[i * bpp + 1]);
    }

    /* (A3) HALF 1 strict InvalidateMappedRange coherency after Flush fast-drop BEFORE botw_late_commit():
       1. Submit thread holds replay_enter, renders green=177, calls wb_note (in g_late_sub, NOT yet in g_late_fly).
       2. FlushMappedRange fast-drops g_wb immediately (g_wb and g_wb_fly are now BOTH empty!).
       3. Explicit InvalidateMappedRange runs BEFORE mtl_sub_commit(): MUST observe g_late_sub, wait for
          botw_late_commit() -> GPU -> late_land, and see 100% green=177 without mtl_finish()! */
    dm_guest_write_prepare(backing, span); memset(backing, 0, span);
    nvn_replay_enter();
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 177.0 / 255.0, 0, 1);
    id<MTL4RenderCommandEncoder> en_a3 = enc_r_begin(rp); enc_r_end(en_a3);
    wb_note(&mask);
    g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);
    pthread_mutex_lock(&g_smu);
    if (nvn_hm_get(&g_wb, &mask.serial) != NULL || g_wb_fly != NULL) MDIE("barrier A3: g_wb or g_wb_fly not empty after fast flush");
    pthread_mutex_unlock(&g_smu);

    g_inv_started = g_inv_done = 0;
    pthread_t inv_a3;
    if (pthread_create(&inv_a3, NULL, invalidator_thread, NULL)) MDIE("pthread_create A3 inv");
    pthread_mutex_lock(&g_bmu);
    while (!g_inv_started) pthread_cond_wait(&g_bcv, &g_bmu);
    pthread_mutex_unlock(&g_bmu);
    usleep(5000);
    pthread_mutex_lock(&g_bmu);
    if (g_inv_done) MDIE("barrier A3: InvalidateMappedRange returned before g_late_sub committed!");
    pthread_mutex_unlock(&g_bmu);

    mtl_sub_commit();
    nvn_replay_leave();
    pthread_join(inv_a3, NULL);
    for (size_t i = 0; i < (size_t)side * side; i++) {
        if (lm[i * bpp + 1] != 177) MDIE("barrier A3: InvalidateMappedRange missed g_late_sub pixel %zu (%u != 177)", i, lm[i * bpp + 1]);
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

    /* (E) HALF 2: Learned recurring small staged target (128x128 RGBA8, 64 KiB) via InvalidateMappedRange:
       (E1) InvalidateMappedRange returns IMMEDIATELY while submit thread holds nvn_replay_enter() (ZERO replay/GPU stall!),
            and botw_late_commit + late_land land 100% of pixels cleanly!
       (E2) Mid-copy tear-free sync while c->busy == 1: InvalidateMappedRange waits in botw_late_sync_busy until
            late_land finishes writing green=205 over green=88 -> 100% uniform pixels, ZERO tearing! */
    {
        unsigned sside = 128;
        tex_t st = {.serial = 0xffffdd20, .d = {.width = sside, .height = sside, .depth = 1, .levels = 1,
            .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
            .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
        nvn_tex_layout(&st.d, &st.L);
        size_t sspan = (off + st.L.size + pg * 2 - 1) & ~(pg - 1);
        uint8_t *sback = mmap(NULL, sspan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (sback == MAP_FAILED) MDIE("barrier E mmap");
        uint8_t *slm = sback + off;
        pool_t spool = {.magic = MAGIC('P','O','O','L'), .mem = sback, .size = sspan, .flags = 0x24};
        st.mem = slm; st.pool = &spool;
        mtl_pool_add(sback, sspan); nvn_dirty_add_range(sback, sspan);
        MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:sside height:sside mipmapped:NO];
        sd.storageMode = MTLStorageModePrivate; sd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> stex = [g_dev newTextureWithDescriptor:sd];
        if (!stex) MDIE("barrier E texture");
        res_add(stex); serial_put(st.serial, stex);
        const pool_t *saved_pool = g_test_pool;
        g_test_pool = &spool;

        for (int k = 0; k < STAGED_ASYNC_LEARN; k++) botw_staged_async_count(st.serial);
        dm_guest_write_prepare(sback, sspan); memset(sback, 0, sspan);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        MTL4RenderPassDescriptor *srp = [MTL4RenderPassDescriptor new];
        srp.colorAttachments[0].texture = stex; srp.colorAttachments[0].loadAction = MTLLoadActionClear;
        srp.colorAttachments[0].storeAction = MTLStoreActionStore;
        srp.colorAttachments[0].clearColor = MTLClearColorMake(0, 88.0 / 255.0, 0, 1);
        srp.renderTargetWidth = srp.renderTargetHeight = sside;
        id<MTL4RenderCommandEncoder> sen1 = enc_r_begin(srp); enc_r_end(sen1);
        wb_note(&st);
        uint64_t freed_e1 = atomic_load(&g_late_freed);
        g_inv_started = g_inv_done = 0;
        pthread_t inv_e1;
        if (pthread_create(&inv_e1, NULL, invalidator_thread, NULL)) MDIE("pthread_create E1");
        pthread_join(inv_e1, NULL);   /* MUST finish while submit thread STILL holds nvn_replay_enter()! */
        if (atomic_load(&g_late_freed) != freed_e1 + 1) MDIE("barrier E1: InvalidateMappedRange did not async-hand-off");
        mtl_sub_commit();
        nvn_replay_leave();
        mtl_finish();
        for (size_t i = 0; i < (size_t)sside * sside; i++) {
            if (slm[i * bpp + 1] != 88) MDIE("barrier E1 pixel %zu: %u != 88", i, slm[i * bpp + 1]);
        }

        /* E2: Mid-copy tear-free sync on InvalidateMappedRange while c->busy == 1. */
        g_busy_hit = g_busy_go = 0;
        g_late_test_on_busy = on_late_busy;
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        srp.colorAttachments[0].clearColor = MTLClearColorMake(0, 205.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> sen2 = enc_r_begin(srp); enc_r_end(sen2);
        wb_note(&st); mtl_sub_commit();
        nvn_replay_leave();
        pthread_mutex_lock(&g_bmu);
        while (!g_busy_hit) pthread_cond_wait(&g_bcv, &g_bmu);
        pthread_mutex_unlock(&g_bmu);

        g_inv_started = g_inv_done = 0;
        if (pthread_create(&inv_e1, NULL, invalidator_thread, NULL)) MDIE("pthread_create E2");
        pthread_mutex_lock(&g_bmu);
        while (!g_inv_started) pthread_cond_wait(&g_bcv, &g_bmu);
        pthread_mutex_unlock(&g_bmu);
        usleep(5000);
        pthread_mutex_lock(&g_bmu);
        if (g_inv_done) MDIE("barrier E2: InvalidateMappedRange returned while late_land was busy mid-copy!");
        g_busy_go = 1;
        pthread_cond_broadcast(&g_bcv);
        pthread_mutex_unlock(&g_bmu);
        pthread_join(inv_e1, NULL);
        g_late_test_on_busy = NULL;
        for (size_t i = 0; i < (size_t)sside * sside; i++) {
            if (slm[i * bpp + 1] != 205) MDIE("barrier E2 torn pixel %zu: %u != 205", i, slm[i * bpp + 1]);
        }

        /* (F2) R1 #2: Learned allow_inv=1 job in g_late_fly:
           - Completed on GPU (!c->cancel && c->fence <= done) with c->busy == 0 (blocked on g_late_land_mu):
             InvalidateMappedRange MUST wait for late_land to finish landing (zero missed N-1 landing / tearing).
           - In-flight Frame N (c_fut->fence > done, c_fut->busy == 0):
             InvalidateMappedRange MUST NOT call mtl_wait() or block on c_fut (1-frame overlap preserved). */
        dm_guest_write_prepare(sback, sspan); memset(sback, 0, sspan);
        pthread_mutex_lock(&g_late_land_mu);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        srp.colorAttachments[0].clearColor = MTLClearColorMake(0, 123.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> sen_f2 = enc_r_begin(srp); enc_r_end(sen_f2);
        wb_note(&st);
        uint64_t f2_fence = mtl_sub_commit();
        nvn_replay_leave();
        /* Wait for real GPU blit completion via shared event (cannot deadlock on g_late_land_mu). */
        for (int w = 0; w < 5000 && g_ev.signaledValue < f2_fence; w++) usleep(1000);
        if (g_ev.signaledValue < f2_fence) MDIE("barrier F2: GPU did not complete f2_fence");
        /* Ensure c1->fence <= g_done deterministically even if Metal serialized feedback handlers behind g_late_land_mu,
           and simultaneously add an in-flight Frame N allow_inv=1 job with fence == g_done + 100 that never completes! */
        late_job c_fut = {.t = st, .fence = __atomic_load_n(&g_done, __ATOMIC_ACQUIRE) + 100, .allow_inv = 1, .cancel = 0, .busy = 0};
        pthread_mutex_lock(&g_late_mu);
        uint64_t done_now = __atomic_load_n(&g_done, __ATOMIC_ACQUIRE);
        int found_c1 = 0;
        for (int k = 0; k < g_late_nfly; k++) {
            if (g_late_fly[k]->t.serial == st.serial && g_late_fly[k]->fence == f2_fence) {
                g_late_fly[k]->fence = done_now;
                found_c1 = 1;
            }
        }
        if (!found_c1 || g_late_nfly >= LATE_MAX * LATE_SLOTS) MDIE("barrier F2: c1 missing or g_late_fly full");
        g_late_fly[g_late_nfly++] = &c_fut;
        pthread_mutex_unlock(&g_late_mu);
        /* Remove g_wb entry so InvalidateMappedRange exercises the g_late_fly path cleanly (as after async handoff). */
        pthread_mutex_lock(&g_smu);
        wb_ent *f2e = nvn_hm_get(&g_wb, &st.serial);
        if (f2e) { nvn_hm_del(&g_wb, &st.serial); wb_ent_free(f2e); }
        pthread_mutex_unlock(&g_smu);

        g_inv_started = g_inv_done = 0;
        if (pthread_create(&inv_e1, NULL, invalidator_thread, NULL)) MDIE("pthread_create F2");
        pthread_mutex_lock(&g_bmu);
        while (!g_inv_started) pthread_cond_wait(&g_bcv, &g_bmu);
        pthread_mutex_unlock(&g_bmu);
        usleep(5000);
        pthread_mutex_lock(&g_bmu);
        if (g_inv_done) MDIE("barrier F2: InvalidateMappedRange returned before completed (fence<=done) allow_inv job landed!");
        pthread_mutex_unlock(&g_bmu);

        /* Release g_late_land_mu -> c1 lands green=123; invalidator MUST return immediately despite c_fut (fence>done)! */
        pthread_mutex_unlock(&g_late_land_mu);
        pthread_join(inv_e1, NULL);
        pthread_mutex_lock(&g_late_mu);
        for (int k = 0; k < g_late_nfly; k++) {
            if (g_late_fly[k] == &c_fut) { g_late_fly[k] = g_late_fly[--g_late_nfly]; break; }
        }
        pthread_mutex_unlock(&g_late_mu);
        for (size_t i = 0; i < (size_t)sside * sside; i++) {
            if (slm[i * bpp + 1] != 123) MDIE("barrier F2: missed completed allow_inv landing pixel %zu (%u != 123)", i, slm[i * bpp + 1]);
        }

        g_test_pool = saved_pool;
        mtl_finish(); serial_del(st.serial); defer_obj_release(stex);
        nvn_dirty_remove_range(sback); mtl_pool_del(sback); munmap(sback, sspan);
    }

    /* (F1) R1 #1: Atomic g_late_arm_gen + g_late_sub check inside g_late_mu while holding g_smu:
       1. Submit thread renders green=144 into learned mask, calls wb_note (in g_late_sub), pauses before commit.
       2. Flush fast-drops g_wb so BOTH g_wb and g_wb_fly are empty.
       3. Invalidator snapshots arm0, sees empty g_late_fly, acquires g_smu, and pauses BEFORE BOTW_LATE_CHECK_SUB_OR_ARMED.
       4. Main holds g_late_land_mu and releases submit thread to run mtl_sub_commit(): botw_late_commit moves
          g_late_sub -> g_late_fly, bumps g_late_arm_gen, unlocks g_late_mu, and blocks on g_smu (held by invalidator!).
       5. Main releases invalidator: BOTW_LATE_CHECK_SUB_OR_ARMED acquires g_late_mu under g_smu (verifying zero
          deadlock!), sees g_late_arm_gen != arm0, unlocks g_smu (unblocking commit!), and waits in g_late_fly until
          g_late_land_mu is released -> observes 100% green=144 with ZERO missed handoff! */
    {
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        f1_sub_arg fa = {.t = &mask, .tex = rendered, .green = 144.0 / 255.0, .noted = 0, .commit_go = 0, .committed = 0};
        pthread_t sub_f1;
        if (pthread_create(&sub_f1, NULL, f1_submit_thread, &fa)) MDIE("pthread_create F1 sub");
        pthread_mutex_lock(&g_bmu);
        while (!fa.noted) pthread_cond_wait(&g_bcv, &g_bmu);
        pthread_mutex_unlock(&g_bmu);

        /* Fast-drop g_wb via Flush so g_wb and g_wb_fly are empty while job sits in g_late_sub. */
        g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);

        g_inv_started = g_inv_done = g_inv_chk_hit = g_inv_chk_go = g_inv_chk_once = 0;
        g_inv_test_before_late_check = on_inv_before_late_check;
        uint64_t arm_before = atomic_load_explicit(&g_late_arm_gen, memory_order_acquire);
        pthread_t inv_f1;
        if (pthread_create(&inv_f1, NULL, invalidator_thread, NULL)) MDIE("pthread_create F1 inv");
        pthread_mutex_lock(&g_bmu);
        while (!g_inv_chk_hit) pthread_cond_wait(&g_bcv, &g_bmu);
        pthread_mutex_unlock(&g_bmu);

        /* Hold g_late_land_mu and let submit thread commit while invalidator is paused holding g_smu! */
        pthread_mutex_lock(&g_late_land_mu);
        pthread_mutex_lock(&g_bmu);
        fa.commit_go = 1;
        pthread_cond_broadcast(&g_bcv);
        pthread_mutex_unlock(&g_bmu);

        for (int w = 0; w < 5000 && atomic_load_explicit(&g_late_arm_gen, memory_order_acquire) == arm_before; w++) usleep(1000);
        if (atomic_load_explicit(&g_late_arm_gen, memory_order_acquire) == arm_before) MDIE("barrier F1: botw_late_commit did not bump g_late_arm_gen");

        /* Release invalidator: MUST detect g_late_arm_gen != arm0 inside g_late_mu without deadlocking on g_smu! */
        pthread_mutex_lock(&g_bmu);
        g_inv_chk_go = 1;
        pthread_cond_broadcast(&g_bcv);
        pthread_mutex_unlock(&g_bmu);
        pthread_join(sub_f1, NULL);
        usleep(5000);
        pthread_mutex_lock(&g_bmu);
        if (g_inv_done) MDIE("barrier F1: InvalidateMappedRange missed g_late_sub->g_late_fly handoff!");
        pthread_mutex_unlock(&g_bmu);

        pthread_mutex_unlock(&g_late_land_mu);
        pthread_join(inv_f1, NULL);
        g_inv_test_before_late_check = NULL;
        for (size_t i = 0; i < (size_t)side * side; i++) {
            if (lm[i * bpp + 1] != 144) MDIE("barrier F1: missed pixel %zu (%u != 144)", i, lm[i * bpp + 1]);
        }
    }

    /* (F3) R1 #3: wb_stage_stale_locked cancels late job in BOTH g_late_sub and g_late_fly + clears armed state! */
    {
        /* F3a: Cancel in g_late_sub (same submission gpu_written after wb_note). */
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 50.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f3a1 = enc_r_begin(rp); enc_r_end(en_f3a1);
        wb_note(&mask);
        /* Subsequent GPU clear/write into same texture marks stage/late stale via gpu_written(). */
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 210.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f3a2 = enc_r_begin(rp); enc_r_end(en_f3a2);
        gpu_written(mask.serial);
        pthread_mutex_lock(&g_smu);
        wb_ent *e3a = nvn_hm_get(&g_wb, &mask.serial);
        if (!e3a || e3a->late_pending != 0 || e3a->late_fence != 0 || WB_LATE_INV_OK(e3a)) MDIE("barrier F3a: late fields not cleared");
        pthread_mutex_unlock(&g_smu);
        pthread_mutex_lock(&g_late_mu);
        for (int i = 0; i < g_late_nsub; i++) if (g_late_sub[i].t.serial == mask.serial) MDIE("barrier F3a: g_late_sub entry not removed");
        pthread_mutex_unlock(&g_late_mu);
        uint64_t f3a = mtl_sub_commit();
        nvn_replay_leave();
        if (botw_late_was_armed(mask.serial, f3a)) MDIE("barrier F3a: canceled sub entry was armed");
        g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);
        for (size_t i = 0; i < (size_t)side * side; i++) {
            if (lm[i * bpp + 1] != 210) MDIE("barrier F3a: expected fresh 210, got %u at pixel %zu", lm[i * bpp + 1], i);
        }

        /* F3b: Cancel in g_late_fly + clear g_late_armed_ser/fence (next-submission gpu_written after botw_late_commit). */
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        pthread_mutex_lock(&g_late_land_mu);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 60.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f3b1 = enc_r_begin(rp); enc_r_end(en_f3b1);
        wb_note(&mask);
        uint64_t f3b = mtl_sub_commit();
        nvn_replay_leave();
        if (!botw_late_was_armed(mask.serial, f3b)) MDIE("barrier F3b: expected armed before gpu_written");

        /* Next submission writes new color green=230 via GPU clear/copy/storage -> gpu_written()! */
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 230.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f3b2 = enc_r_begin(rp); enc_r_end(en_f3b2);
        gpu_written(mask.serial);
        pthread_mutex_lock(&g_smu);
        wb_ent *e3b = nvn_hm_get(&g_wb, &mask.serial);
        if (!e3b || e3b->late_fence != 0 || e3b->late_pending != 0) MDIE("barrier F3b: late_fence not cleared");
        pthread_mutex_unlock(&g_smu);
        if (botw_late_was_armed(mask.serial, f3b)) MDIE("barrier F3b: g_late_armed_ser/fence not cleared");
        pthread_mutex_lock(&g_late_mu);
        for (int k = 0; k < g_late_nfly; k++) {
            if (g_late_fly[k]->t.serial == mask.serial && !g_late_fly[k]->cancel) MDIE("barrier F3b: g_late_fly entry not canceled");
        }
        pthread_mutex_unlock(&g_late_mu);
        mtl_sub_commit();
        nvn_replay_leave();
        pthread_mutex_unlock(&g_late_land_mu);
        mtl_finish();
        /* Canceled stale green=60 MUST NOT have landed! */
        if (lm[1] != 0) MDIE("barrier F3b: canceled late job still landed (%u != 0)", lm[1]);
        mtl_pool_invalidate(&pool, off + 1, 2);
        for (size_t i = 0; i < (size_t)side * side; i++) {
            if (lm[i * bpp + 1] != 230) MDIE("barrier F3b: expected readback 230, got %u at pixel %zu", lm[i * bpp + 1], i);
        }
    }

    /* (F6) R1 #6: Same-fence re-record allocation failure in botw_late_note purges pre-existing g_late_sub entry,
       and botw_late_commit refuses to publish late_fence on render_id mismatch! */
    {
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        /* Render 1 (green=55) succeeds and reserves g_late_sub. */
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 55.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f6a = enc_r_begin(rp); enc_r_end(en_f6a);
        wb_note(&mask);
        /* Render 2 (same submission, same fence, green=240) fails botw_late_note allocation! */
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 240.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f6b = enc_r_begin(rp); enc_r_end(en_f6b);
        atomic_store(&g_late_test_inject_fail, 1);
        wb_note(&mask);
        atomic_store(&g_late_test_inject_fail, 0);

        pthread_mutex_lock(&g_smu);
        wb_ent *e6 = nvn_hm_get(&g_wb, &mask.serial);
        if (!e6 || e6->late_pending != 0 || e6->late_fence != 0) MDIE("barrier F6: late_pending/late_fence not 0 after same-fence fail");
        pthread_mutex_unlock(&g_smu);
        pthread_mutex_lock(&g_late_mu);
        for (int i = 0; i < g_late_nsub; i++) if (g_late_sub[i].t.serial == mask.serial) MDIE("barrier F6: stale Render 1 remained in g_late_sub!");
        pthread_mutex_unlock(&g_late_mu);

        mtl_sub_commit();
        nvn_replay_leave();
        pthread_mutex_lock(&g_smu);
        e6 = nvn_hm_get(&g_wb, &mask.serial);
        if (!e6 || e6->late_fence != 0) MDIE("barrier F6: botw_late_commit armed stale late_fence");
        pthread_mutex_unlock(&g_smu);

        uint64_t freed_f6 = atomic_load(&g_late_freed);
        g_flush_fn((const NVNmemoryPool *)&pool, (ptrdiff_t)off + 1, 2);
        if (atomic_load(&g_late_freed) != freed_f6) MDIE("barrier F6: Flush handed off failed re-record instead of synchronous fallback");
        for (size_t i = 0; i < (size_t)side * side; i++) {
            if (lm[i * bpp + 1] != 240) MDIE("barrier F6: synchronous fallback missed Render 2 pixel %zu (%u != 240)", i, lm[i * bpp + 1]);
        }

        /* Also verify botw_late_commit's render_id guard directly: if e->render_id advances before commit publishes
           late_fence (same fence, mismatched render_id), e->late_fence MUST stay 0! */
        dm_guest_write_prepare(backing, span); memset(backing, 0, span);
        nvn_replay_enter();
        mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
        rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 180.0 / 255.0, 0, 1);
        id<MTL4RenderCommandEncoder> en_f6c = enc_r_begin(rp); enc_r_end(en_f6c);
        wb_note(&mask);
        pthread_mutex_lock(&g_smu);
        e6 = nvn_hm_get(&g_wb, &mask.serial);
        if (!e6) MDIE("barrier F6c: missing wb_ent");
        e6->render_id++;
        e6->late_pending = 0;
        pthread_mutex_unlock(&g_smu);
        mtl_sub_commit();
        nvn_replay_leave();
        pthread_mutex_lock(&g_smu);
        e6 = nvn_hm_get(&g_wb, &mask.serial);
        if (!e6 || e6->late_fence != 0) MDIE("barrier F6c: botw_late_commit published late_fence despite render_id mismatch!");
        nvn_hm_del(&g_wb, &mask.serial);
        wb_ent_free(e6);
        pthread_mutex_unlock(&g_smu);
        mtl_finish();
    }

    mtl_finish(); serial_del(mask.serial); defer_obj_release(rendered);
    nvn_dirty_remove_range(backing); mtl_pool_del(backing); munmap(backing, span);
    puts("ok: bw2 barrier tests passed");
    return 0;
}
"""

KILLSWITCH_HARNESS = COMMON_PREAMBLE + r"""
/* Tests each kill-switch independently according to argv[1] = "late" | "tiny" | "alias" | "staged_async",
   verifying the targeted switch is OFF while the other features remain ON. */
int main(int argc, char **argv) {
    install_handlers();
    if (argc < 2) MDIE("missing mode");
    int off_late = !strcmp(argv[1], "late");
    int off_tiny = !strcmp(argv[1], "tiny");
    int off_alias = !strcmp(argv[1], "alias");
    int off_staged_async = !strcmp(argv[1], "staged_async");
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

    /* Check staged-async invalidate switch state (TOTK_BOTW_STAGED_ASYNC). */
    tex_t st = {.serial = 0xffffcc03, .d = {.width = 128, .height = 128, .depth = 1, .levels = 1,
        .target = 1, .format = NVN_FORMAT_RGBA8, .flags = 0x40,
        .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&st.d, &st.L);
    st.mem = mem; st.pool = &pool;
    MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:128 height:128 mipmapped:NO];
    sd.storageMode = MTLStorageModePrivate; sd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> stex = [g_dev newTextureWithDescriptor:sd];
    if (!stex) MDIE("killswitch staged texture");
    res_add(stex); serial_put(st.serial, stex);
    for (int k = 0; k < STAGED_ASYNC_LEARN; k++) botw_staged_async_count(st.serial);
    dm_guest_write_prepare(mem, st.L.size); memset(mem, 0, st.L.size);
    mtl_sub_begin(); mtl_exec((const uint8_t *)&end);
    MTL4RenderPassDescriptor *srp = [MTL4RenderPassDescriptor new];
    srp.colorAttachments[0].texture = stex; srp.colorAttachments[0].loadAction = MTLLoadActionClear;
    srp.colorAttachments[0].storeAction = MTLStoreActionStore;
    srp.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
    srp.renderTargetWidth = srp.renderTargetHeight = 128;
    id<MTL4RenderCommandEncoder> sen = enc_r_begin(srp); enc_r_end(sen);
    wb_note(&st);
    pthread_mutex_lock(&g_smu);
    wb_ent *se = nvn_hm_get(&g_wb, &st.serial);
    int inv_ok = se ? WB_LATE_INV_OK(se) : -1;
    pthread_mutex_unlock(&g_smu);
    int expect_inv_async = !off_late && !off_staged_async;
    if (inv_ok != expect_inv_async) MDIE("staged_async mode %s: late_inv_ok=%d != %d", argv[1], inv_ok, expect_inv_async);
    mtl_sub_commit();
    uint64_t sfreed0 = atomic_load(&g_late_freed);
    mtl_pool_invalidate(&pool, 1, 2);
    if (expect_inv_async) {
        if (atomic_load(&g_late_freed) != sfreed0 + 1) MDIE("staged_async mode %s did not hand off invalidate", argv[1]);
        mtl_finish();
    } else {
        if (atomic_load(&g_late_freed) != sfreed0) MDIE("staged_async mode %s unexpectedly handed off invalidate", argv[1]);
    }
    if (mem[1] != 255) MDIE("staged_async mode %s did not land green (%u)", argv[1], mem[1]);
    serial_del(st.serial); defer_obj_release(stex);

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
                ('staged_async', {'TOTK_BOTW_STAGED_ASYNC': '0'}),
            ]
            for mode, extra_env in cases:
                with self.subTest(kill_switch=mode):
                    env = {k: v for k, v in os.environ.items()
                           if k not in ('TOTK_BOTW_LATE_WB', 'TOTK_BOTW_TINY_WB', 'TOTK_BOTW_SAMPLED_COPY', 'TOTK_BOTW_STAGED_ASYNC')}
                    env.update(extra_env)
                    run = subprocess.run([str(prog), mode], env=env, capture_output=True, text=True, timeout=60)
                    if run.returncode == NO_METAL4:
                        self.skipTest('no Metal 4 GPU')
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
                    self.assertIn(f'ok: bw2 kill switch {mode} verified', run.stdout)


if __name__ == '__main__':
    unittest.main()
