"""Breath of the Wild NS2 (GAME_BOTW2) 2nd+ manual save thumbnail regression tests.

Verifies on a real Metal 4 GPU (plus ASan+UBSan and TSan stress runs) against the production
GAME_BOTW2 graphics layer (nvn_mtl.m + hle_nvn.c, NVN2 recording copies & g_pin_tab):
1. A finalised 512x288 RGBA8 texture still referenced by a pinned NVN2 recording copy is kept alive by
   botw_dead_keep across nvnTextureFinalize (mtl_tex_release) and dead_put_flush, produces vivid
   (non-black) pixels in a separate CopyTextureToBuffer submission (reproducing the 2nd+ manual save
   caption.jpg path), and is released from g_bdead_kept and g_by_serial when the recording is retired
   and pin sweep invokes mtl_dead_forget -> botw_dead_forget.
2. When a matching texture is re-initialized at the same storage address, botw_tex_follow re-keys the
   pinned recording copy in place via dm_nvn_pin_rekey to the live serial while preserving its swizzle
   selectors, updates g_pin_tab (old serial gone, live serial present), produces vivid pixels across
   render + copy submissions, and cleans up cleanly on pin sweep.
3. Concurrent multi-threaded stress (pinning / finalize / re-init / dm_nvn_pin_has_serial vs
   botw_tex_follow / botw_dead_keep / botw_dead_forget / pin_sweep) passes with zero deadlock, UAF,
   or data race under ASan+UBSan and TSan.
"""
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile
import unittest
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_writeback_pool_end import FRAMEWORKS, GENERATED, MISSING, NO_METAL4, clang, games, metal4_sdk, stand_ins  # noqa: E402

HLE_WRAPPER_C = r"""
#include HLE_NVN_C

void test_hle_pin_sweep(uint64_t advance_submits) {
    pin_sweep(g_submits + advance_submits, 1);
}
void test_hle_tex_init(NVNtexture *t, NVNmemoryPool *p, ptrdiff_t off, int w, int h,
                       NVNformat fmt, int swz_r, int swz_g, int swz_b, int swz_a) {
    NVNtextureBuilder tb;
    memset(&tb, 0, sizeof tb);
    h_nvnTextureBuilderSetDefaults(&tb);
    h_nvnTextureBuilderSetTarget(&tb, NVN_TEXTURE_TARGET_2D);
    h_nvnTextureBuilderSetFormat(&tb, fmt);
    h_nvnTextureBuilderSetSize2D(&tb, w, h);
    h_nvnTextureBuilderSetLevels(&tb, 1);
    h_nvnTextureBuilderSetStorage(&tb, p, off);
    h_nvnTextureBuilderSetSwizzle(&tb, (NVNtextureSwizzle)swz_r, (NVNtextureSwizzle)swz_g,
                                  (NVNtextureSwizzle)swz_b, (NVNtextureSwizzle)swz_a);
    if (!h_nvnTextureInitialize(t, &tb)) die("test_hle_tex_init failed");
}
void test_hle_tex_finalize(NVNtexture *t) { h_nvnTextureFinalize(t); }
NVNcommandHandle test_hle_record_rt_and_t2b(NVNcommandBuffer *cb, void *ctl, size_t ctl_sz,
                                            NVNmemoryPool *cmd_pool, size_t cmd_sz,
                                            const NVNtexture *tex, NVNbufferAddress dst_addr,
                                            int w, int h, const tex_t **pinned_out) {
    /* A save is taken long after the first submission. A copy made before it and never used stays when its control
       memory is added again (made_at == 0, release_bucket_range_locked in hle_nvn.c, PR #2725), so the pin would never go. */
    if (!g_submits) g_submits = 1;
    h_nvnCommandBufferInitialize(cb, NULL);
    h_nvnCommandBufferAddControlMemory(cb, ctl, ctl_sz);
    h_nvnCommandBufferAddCommandMemory(cb, cmd_pool, 0, cmd_sz);
    h_nvnCommandBufferBeginRecording(cb);
    const NVNtexture *colors[1] = {tex};
    h_nvnCommandBufferSetRenderTargets(cb, 1, colors, NULL, NULL, NULL);
    NVNcopyRegion reg = {0, 0, 0, w, h, 1};
    h_nvnCommandBufferCopyTextureToBuffer(cb, tex, NULL, &reg, dst_addr, 0);
    NVNcommandHandle hd = h_nvnCommandBufferEndRecording(cb);
    /* Locate the pinned tex_t pointer embedded in the flattened NVN2 recording copy. */
    const uint8_t *p = (const uint8_t *)(uintptr_t)hd;
    const tex_t *found = NULL;
    for (;;) {
        op_hdr oh; memcpy(&oh, p, sizeof oh);
        if (oh.op == OP_END || oh.size < 8) break;
        if (oh.op == OP_SET_RT) {
            const p_set_rt *r = (const void *)(p + 8);
            found = r->color[0];
        }
        p += oh.size;
    }
    if (!found) die("test_hle_record_rt_and_t2b: pinned tex_t not found in recording");
    *pinned_out = found;
    return hd;
}
void test_hle_retire_recording(NVNcommandBuffer *cb, void *ctl, size_t ctl_sz) {
    h_nvnCommandBufferAddControlMemory(cb, ctl, ctl_sz);
    h_nvnCommandBufferFinalize(cb);
}
const tex_t *test_hle_pin_direct(const NVNtexture *t) { return tex_pin(NULL, t); }
"""

PROBE_M = r"""
#include NVN_MTL_M
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/ucontext.h>

extern void test_hle_pin_sweep(uint64_t advance_submits);
extern void test_hle_tex_init(NVNtexture *t, NVNmemoryPool *p, ptrdiff_t off, int w, int h,
                              NVNformat fmt, int swz_r, int swz_g, int swz_b, int swz_a);
extern void test_hle_tex_finalize(NVNtexture *t);
extern NVNcommandHandle test_hle_record_rt_and_t2b(NVNcommandBuffer *cb, void *ctl, size_t ctl_sz,
                                                   NVNmemoryPool *cmd_pool, size_t cmd_sz,
                                                   const NVNtexture *tex, NVNbufferAddress dst_addr,
                                                   int w, int h, const tex_t **pinned_out);
extern void test_hle_retire_recording(NVNcommandBuffer *cb, void *ctl, size_t ctl_sz);
extern const tex_t *test_hle_pin_direct(const NVNtexture *t);
extern int dm_nvn_pin_has_serial(uint64_t serial);
extern int dm_nvn_pin_rekey(const tex_t *copy, const tex_t *live);
extern int nvn_tex_live_at(const void *mem, tex_t *out);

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
    alarm(120);
    setenv("TOTK_PROBE_GPU", "1", 1); setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1);
    setenv("OOT_QUEUE_ORDER", "0", 1);
}

static int bdead_has(uint64_t serial) {
    pthread_mutex_lock(&g_smu);
    int has = nvn_hm_get(&g_bdead_kept, &serial) != NULL;
    pthread_mutex_unlock(&g_smu);
    return has;
}

static void render_and_copy_two_submits(const tex_t *pinned, uint8_t *dst_buf, int w, int h,
                                        uint8_t r8, uint8_t g8, uint8_t b8, uint8_t a8) {
    /* Submit 1: SetRenderTargets(pinned) + ClearColor(r8,g8,b8,a8) + commit (runs dead_put_flush). */
    mtl_sub_begin();
    p_set_rt rt = {0};
    rt.n = 1; rt.color[0] = pinned;
    p_clear_color cc = {.index = 0, .mask = 0xf, .rgba = {r8 / 255.0f, g8 / 255.0f, b8 / 255.0f, a8 / 255.0f}};
    uint8_t stream1[sizeof(op_hdr) + sizeof(p_set_rt) + sizeof(op_hdr) + sizeof(p_clear_color) + sizeof(op_hdr) + 32];
    size_t off = 0;
    op_hdr h_rt = {OP_SET_RT, (uint32_t)((8 + sizeof(p_set_rt) + 7) & ~7u)};
    memcpy(stream1 + off, &h_rt, 8); memcpy(stream1 + off + 8, &rt, sizeof rt); off += h_rt.size;
    op_hdr h_cc = {OP_CLEAR_COLOR, (uint32_t)((8 + sizeof(p_clear_color) + 7) & ~7u)};
    memcpy(stream1 + off, &h_cc, 8); memcpy(stream1 + off + 8, &cc, sizeof cc); off += h_cc.size;
    op_hdr h_end = {OP_END, 8};
    memcpy(stream1 + off, &h_end, 8);
    mtl_exec(stream1);
    mtl_sub_commit();

    /* Submit 2 (separate submission, as in BotW's 2nd+ save): CopyTextureToBuffer(pinned -> dst_buf). */
    dm_guest_write_prepare(dst_buf, (size_t)w * (size_t)h * 4);
    memset(dst_buf, 0, (size_t)w * (size_t)h * 4);
    mtl_sub_begin();
    p_copy_b2t cp = {0};
    cp.src = (uint64_t)(uintptr_t)dst_buf;
    cp.tex = pinned;
    cp.r = (NVNcopyRegion){0, 0, 0, w, h, 1};
    uint8_t stream2[sizeof(op_hdr) + sizeof(p_copy_b2t) + sizeof(op_hdr) + 16];
    off = 0;
    op_hdr h_cp = {OP_COPY_T2B, (uint32_t)((8 + sizeof(p_copy_b2t) + 7) & ~7u)};
    memcpy(stream2 + off, &h_cp, 8); memcpy(stream2 + off + 8, &cp, sizeof cp); off += h_cp.size;
    memcpy(stream2 + off, &h_end, 8);
    mtl_exec(stream2);
    mtl_sub_commit();
    mtl_finish();
}

typedef struct {
    pool_t *tex_pool;
    uint8_t *tex_mem;
    _Atomic int stop;
    _Atomic uint64_t ops;
} StressCtx;

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int hit, go;
    uint64_t serial;
    int ret;
} DeadKeepRaceCtx;

static DeadKeepRaceCtx g_dkr = {.mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};
static void on_bdead_before_insert(void) {
    pthread_mutex_lock(&g_dkr.mu);
    g_dkr.hit = 1;
    pthread_cond_broadcast(&g_dkr.cv);
    while (!g_dkr.go) pthread_cond_wait(&g_dkr.cv, &g_dkr.mu);
    pthread_mutex_unlock(&g_dkr.mu);
}
static void *dead_keep_race_thread(void *arg) {
    (void)arg;
    g_dkr.ret = botw_dead_keep(g_dkr.serial);
    return NULL;
}

static void *stress_guest_thread(void *arg) {
    StressCtx *ctx = arg;
    NVNtexture t;
    memset(&t, 0, sizeof t);
    while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
        test_hle_tex_init(&t, (NVNmemoryPool *)ctx->tex_pool, 65536, 64, 64, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        uint64_t s = ((const tex_t *)&t)->serial;
        (void)test_hle_pin_direct(&t);
        (void)dm_nvn_pin_has_serial(s);
        test_hle_tex_finalize(&t);
        atomic_fetch_add_explicit(&ctx->ops, 1, memory_order_relaxed);
    }
    return NULL;
}

int main(int argc, char **argv) {
    int stress_only = argc > 1 && !strcmp(argv[1], "stress");
    install_handlers();
    if (![MTLCreateSystemDefaultDevice() supportsFamily:MTLGPUFamilyMetal4]) return 77;
    mtl_init();

    const int W = 512, H = 288;
    const size_t pg = (size_t)getpagesize();
    const size_t tex_span = (2u << 20);
    const size_t dst_span = (((size_t)W * H * 4) + pg - 1) & ~(pg - 1);
    uint8_t *tex_mem = mmap(NULL, tex_span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    uint8_t *dst_mem = mmap(NULL, dst_span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (tex_mem == MAP_FAILED || dst_mem == MAP_FAILED) MDIE("mmap failed");
    pool_t tex_pool = {.magic = MAGIC('P','O','O','L'), .mem = tex_mem, .size = tex_span,
                       .flags = NVN_MEMORY_POOL_FLAGS_CPU_CACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED};
    pool_t dst_pool = {.magic = MAGIC('P','O','O','L'), .mem = dst_mem, .size = dst_span,
                       .flags = NVN_MEMORY_POOL_FLAGS_CPU_CACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED};
    mtl_pool_add(tex_mem, tex_span); nvn_dirty_add_range(tex_mem, tex_span);
    mtl_pool_add(dst_mem, dst_span); nvn_dirty_add_range(dst_mem, dst_span);

    static uint8_t ctl_a[512], ctl_b[512], cmds[8192];
    pool_t cmd_pool = {.mem = cmds, .size = sizeof cmds};

    if (!stress_only) {
        /* ======================================================================
           TEST (a): Finalised texture referenced by a pinned NVN2 recording copy
           stays alive via botw_dead_keep across finalize & dead_put_flush, yields
           vivid 512x288 pixels on 2nd+ save, and is freed when pin sweep calls
           mtl_dead_forget -> botw_dead_forget.
           ====================================================================== */
        NVNtexture t1; memset(&t1, 0, sizeof t1);
        test_hle_tex_init(&t1, (NVNmemoryPool *)&tex_pool, 0, W, H, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s1 = ((const tex_t *)&t1)->serial;
        NVNcommandBuffer cb1; const tex_t *p1 = NULL;
        (void)test_hle_record_rt_and_t2b(&cb1, ctl_a, sizeof ctl_a, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                         &t1, (NVNbufferAddress)(uintptr_t)dst_mem, W, H, &p1);
        if (p1->serial != s1 || !dm_nvn_pin_has_serial(s1)) MDIE("case (a): pin not registered");

        /* 1st save: vivid (220, 160, 60, 255). */
        render_and_copy_two_submits(p1, dst_mem, W, H, 220, 160, 60, 255);
        for (size_t i = 0; i < (size_t)W * H; i++) {
            if (dst_mem[i * 4 + 0] != 220 || dst_mem[i * 4 + 1] != 160 || dst_mem[i * 4 + 2] != 60)
                MDIE("case (a): 1st save pixel %zu wrong (%u,%u,%u)", i, dst_mem[i*4], dst_mem[i*4+1], dst_mem[i*4+2]);
        }

        /* Between 1st and 2nd save: game finalises the caption NVNtexture while recording stays live. */
        test_hle_tex_finalize(&t1);
        if (!serial_is_dead(s1)) MDIE("case (a): s1 not marked dead after finalize");
        if (!dm_nvn_pin_has_serial(s1)) MDIE("case (a): pin lost after finalize");
        if (!bdead_has(s1)) MDIE("case (a): botw_dead_keep did not record s1");
        if (!serial_ptr(s1)) MDIE("case (a): s1 host texture prematurely dropped on finalize");

        /* 2nd save: render new vivid (80, 200, 120, 255) into dead-serial pinned copy, then copy in next submit. */
        render_and_copy_two_submits(p1, dst_mem, W, H, 80, 200, 120, 255);
        if (!serial_ptr(s1)) MDIE("case (a): dead_put_flush dropped s1 while pin was live");
        for (size_t i = 0; i < (size_t)W * H; i++) {
            if (dst_mem[i * 4 + 0] != 80 || dst_mem[i * 4 + 1] != 200 || dst_mem[i * 4 + 2] != 120)
                MDIE("case (a): 2nd save pixel %zu pitch-black or wrong (%u,%u,%u)", i, dst_mem[i*4], dst_mem[i*4+1], dst_mem[i*4+2]);
        }

        /* Retire recording and run pin sweep past 2 windows: botw_dead_forget must drop s1 cleanly. */
        memset(&R, 0, sizeof R);
        test_hle_retire_recording(&cb1, ctl_a, sizeof ctl_a);
        test_hle_pin_sweep(10000); test_hle_pin_sweep(10001); test_hle_pin_sweep(10002);
        if (dm_nvn_pin_has_serial(s1)) MDIE("case (a): s1 pin still present after sweep");
        if (bdead_has(s1)) MDIE("case (a): g_bdead_kept still holds s1 after botw_dead_forget");
        if (serial_ptr(s1) != NULL) MDIE("case (a): g_by_serial still holds s1 after botw_dead_forget");

        /* ======================================================================
           TEST (b): Matching texture re-initialized at the same storage address:
           botw_tex_follow re-keys the pinned recording copy via dm_nvn_pin_rekey
           to the live serial while preserving swizzle selectors.
           ====================================================================== */
        NVNtexture t_old; memset(&t_old, 0, sizeof t_old);
        test_hle_tex_init(&t_old, (NVNmemoryPool *)&tex_pool, 0, W, H, NVN_FORMAT_RGBA8, 4, 3, 2, 1);
        const uint64_t s_old = ((const tex_t *)&t_old)->serial;
        NVNcommandBuffer cb2; const tex_t *p2 = NULL;
        (void)test_hle_record_rt_and_t2b(&cb2, ctl_b, sizeof ctl_b, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                         &t_old, (NVNbufferAddress)(uintptr_t)dst_mem, W, H, &p2);
        if (p2->serial != s_old || !dm_nvn_pin_has_serial(s_old)) MDIE("case (b): old pin not registered");

        /* Finalise old texture and re-initialise a matching texture at the SAME storage address with plain swizzle. */
        test_hle_tex_finalize(&t_old);
        NVNtexture t_new; memset(&t_new, 0, sizeof t_new);
        test_hle_tex_init(&t_new, (NVNmemoryPool *)&tex_pool, 0, W, H, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_new = ((const tex_t *)&t_new)->serial;
        if (s_new == s_old) MDIE("case (b): expected distinct serial");
        tex_t live_check = {0};
        if (!nvn_tex_live_at(tex_mem, &live_check) || live_check.serial != s_new)
            MDIE("case (b): nvn_tex_live_at did not return s_new");

        /* Replay with pinned copy p2: botw_tex_follow must re-key p2 in place to s_new via dm_nvn_pin_rekey,
           AND dm_nvn_pin_rekey must immediately forget s_old via mtl_dead_forget (Fix #1: zero rekey leak)! */
        if (!bdead_has(s_old)) MDIE("case (b): s_old should be in g_bdead_kept before rekey");
        render_and_copy_two_submits(p2, dst_mem, W, H, 190, 90, 210, 255);
        if (p2->serial != s_new) MDIE("case (b): p2 not re-keyed to s_new (%llu != %llu)", (unsigned long long)p2->serial, (unsigned long long)s_new);
        if (p2->d.swizzle_r != 4 || p2->d.swizzle_g != 3 || p2->d.swizzle_b != 2 || p2->d.swizzle_a != 1)
            MDIE("case (b): botw_tex_follow clobbered swizzle selectors (%u%u%u%u)",
                 p2->d.swizzle_r, p2->d.swizzle_g, p2->d.swizzle_b, p2->d.swizzle_a);
        if (dm_nvn_pin_has_serial(s_old)) MDIE("case (b): old serial still in g_pin_tab after rekey");
        if (bdead_has(s_old)) MDIE("case (b): rekey leaked s_old in g_bdead_kept");
        if (serial_ptr(s_old) != NULL) MDIE("case (b): rekey leaked s_old in g_by_serial");
        if (!dm_nvn_pin_has_serial(s_new)) MDIE("case (b): live serial missing from g_pin_tab after rekey");
        for (size_t i = 0; i < (size_t)W * H; i++) {
            if (dst_mem[i * 4 + 0] != 190 || dst_mem[i * 4 + 1] != 90 || dst_mem[i * 4 + 2] != 210)
                MDIE("case (b): rekeyed save pixel %zu wrong (%u,%u,%u)", i, dst_mem[i*4], dst_mem[i*4+1], dst_mem[i*4+2]);
        }

        /* Retire & sweep cleanly. */
        memset(&R, 0, sizeof R);
        test_hle_retire_recording(&cb2, ctl_b, sizeof ctl_b);
        test_hle_tex_finalize(&t_new);
        test_hle_pin_sweep(20000); test_hle_pin_sweep(20001); test_hle_pin_sweep(20002);
        if (dm_nvn_pin_has_serial(s_new)) MDIE("case (b): s_new pin still present after sweep");
        if (bdead_has(s_new)) MDIE("case (b): g_bdead_kept still holds s_new after sweep");

        /* ======================================================================
           TEST (c) [Fix #2]: Multi-pin same-serial protection.
           Two distinct pin_t entries (p_c1 re-keyed to s_shared, p_c2 pinned to
           s_shared) both reference finalised serial s_shared. Sweeping ONLY p_c2
           must NOT release s_shared from g_bdead_kept or g_by_serial while p_c1
           stays live; sweeping p_c1 afterwards must release s_shared cleanly.
           ====================================================================== */
        static uint8_t ctl_c1[512], ctl_c2[512];
        NVNtexture t_pre; memset(&t_pre, 0, sizeof t_pre);
        test_hle_tex_init(&t_pre, (NVNmemoryPool *)&tex_pool, 0, W, H, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_pre = ((const tex_t *)&t_pre)->serial;
        NVNcommandBuffer cb_c1; const tex_t *p_c1 = NULL;
        (void)test_hle_record_rt_and_t2b(&cb_c1, ctl_c1, sizeof ctl_c1, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                         &t_pre, (NVNbufferAddress)(uintptr_t)dst_mem, W, H, &p_c1);
        test_hle_tex_finalize(&t_pre);

        NVNtexture t_sh; memset(&t_sh, 0, sizeof t_sh);
        test_hle_tex_init(&t_sh, (NVNmemoryPool *)&tex_pool, 0, W, H, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_sh = ((const tex_t *)&t_sh)->serial;
        NVNcommandBuffer cb_c2; const tex_t *p_c2 = NULL;
        (void)test_hle_record_rt_and_t2b(&cb_c2, ctl_c2, sizeof ctl_c2, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                         &t_sh, (NVNbufferAddress)(uintptr_t)dst_mem, W, H, &p_c2);
        botw_tex_follow(p_c1);
        if (p_c1 == p_c2 || p_c1->serial != s_sh || p_c2->serial != s_sh)
            MDIE("case (c): expected two distinct pins sharing s_sh");
        if (bdead_has(s_pre)) MDIE("case (c): s_pre leaked in g_bdead_kept after rekey");

        render_and_copy_two_submits(p_c1, dst_mem, W, H, 40, 140, 240, 255);
        test_hle_tex_finalize(&t_sh);
        if (!bdead_has(s_sh) || !serial_ptr(s_sh)) MDIE("case (c): s_sh not kept after finalize");

        /* Retire ONLY cb_c2 (p_c2) while cb_c1 (p_c1) stays live and sweep! */
        memset(&R, 0, sizeof R);
        test_hle_retire_recording(&cb_c2, ctl_c2, sizeof ctl_c2);
        test_hle_pin_sweep(22000); test_hle_pin_sweep(22001); test_hle_pin_sweep(22002);
        if (!dm_nvn_pin_has_serial(s_sh)) MDIE("case (c): s_sh pin lost while p_c1 still live");
        if (!bdead_has(s_sh)) MDIE("case (c): s_sh prematurely removed from g_bdead_kept while p_c1 live");
        if (!serial_ptr(s_sh)) MDIE("case (c): s_sh host texture prematurely freed while p_c1 live");

        /* p_c1 must still render and copy vivid pixels! */
        render_and_copy_two_submits(p_c1, dst_mem, W, H, 55, 165, 225, 255);
        for (size_t i = 0; i < (size_t)W * H; i++) {
            if (dst_mem[i * 4 + 0] != 55 || dst_mem[i * 4 + 1] != 165 || dst_mem[i * 4 + 2] != 225)
                MDIE("case (c): surviving pin pixel %zu wrong (%u,%u,%u)", i, dst_mem[i*4], dst_mem[i*4+1], dst_mem[i*4+2]);
        }

        /* Now retire cb_c1 too and sweep -> s_sh must be freed cleanly. */
        memset(&R, 0, sizeof R);
        test_hle_retire_recording(&cb_c1, ctl_c1, sizeof ctl_c1);
        test_hle_pin_sweep(24000); test_hle_pin_sweep(24001); test_hle_pin_sweep(24002);
        if (dm_nvn_pin_has_serial(s_sh)) MDIE("case (c): s_sh pin still present after both retired");
        if (bdead_has(s_sh)) MDIE("case (c): s_sh still in g_bdead_kept after both retired");
        if (serial_ptr(s_sh) != NULL) MDIE("case (c): s_sh still in g_by_serial after both retired");

        /* ======================================================================
           TEST (e) [Fix #4]: Texture-pool slot g_treg / g_tser / g_treg_refs
           consistency: botw_tex_follow must NOT mutate &g_treg[SLOT].t behind
           tex_by_id_p's back; tex_by_id_p migrates the slot, g_tser, and
           g_treg_refs atomically under g_rmu.
           ====================================================================== */
        enum { SLOT = 42 };
        NVNtexture t_slot; memset(&t_slot, 0, sizeof t_slot);
        test_hle_tex_init(&t_slot, (NVNmemoryPool *)&tex_pool, 0, 64, 64, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_slot = ((const tex_t *)&t_slot)->serial;
        mtl_reg_tex(SLOT, (const tex_t *)&t_slot, NULL);
        test_hle_tex_finalize(&t_slot);
        NVNtexture t_live; memset(&t_live, 0, sizeof t_live);
        test_hle_tex_init(&t_live, (NVNmemoryPool *)&tex_pool, 0, 64, 64, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_live = ((const tex_t *)&t_live)->serial;

        botw_tex_follow(&g_treg[SLOT].t);
        g_dead_by_id = 1; botw_tex_follow(&g_treg[SLOT].t); g_dead_by_id = 0;
        if (g_treg[SLOT].t.serial != s_slot || atomic_load(&g_tser[SLOT]) != s_slot)
            MDIE("case (e): botw_tex_follow mutated pool slot directly (slot=%llu g_tser=%llu want=%llu)",
                 (unsigned long long)g_treg[SLOT].t.serial, (unsigned long long)atomic_load(&g_tser[SLOT]), (unsigned long long)s_slot);

        registry_lock();
        (void)tex_by_id_p(SLOT);
        int old_ref = nvn_hm_get(&g_treg_refs, &s_slot) != NULL;
        int new_ref = nvn_hm_get(&g_treg_refs, &s_live) != NULL;
        uint64_t slot_ser = g_treg[SLOT].t.serial;
        registry_unlock();
        if (slot_ser != s_live || atomic_load(&g_tser[SLOT]) != s_live || old_ref || !new_ref)
            MDIE("case (e): tex_by_id_p migration desync (slot=%llu g_tser=%llu old_ref=%d new_ref=%d)",
                 (unsigned long long)slot_ser, (unsigned long long)atomic_load(&g_tser[SLOT]), old_ref, new_ref);
        mtl_reg_tex(SLOT, NULL, NULL);
        test_hle_tex_finalize(&t_live);
    }

    /* ======================================================================
       TEST (d) [Fix #3]: Deterministic check-then-register race test.
       Pause botw_dead_keep between Step 1 (dm_nvn_pin_has_serial==1) and Step 2
       (g_bdead_kept insert) while main thread retires the last pin and runs
       pin_sweep -> botw_dead_forget. Verify rollback leaves zero orphan!
       ====================================================================== */
    {
        static uint8_t ctl_r[512];
        NVNtexture t_race; memset(&t_race, 0, sizeof t_race);
        test_hle_tex_init(&t_race, (NVNmemoryPool *)&tex_pool, 131072, 64, 64, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
        const uint64_t s_race = ((const tex_t *)&t_race)->serial;
        NVNcommandBuffer cb_r; const tex_t *p_r = NULL;
        (void)test_hle_record_rt_and_t2b(&cb_r, ctl_r, sizeof ctl_r, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                         &t_race, (NVNbufferAddress)(uintptr_t)dst_mem, 64, 64, &p_r);
        g_dkr.hit = 0; g_dkr.go = 0; g_dkr.serial = s_race; g_dkr.ret = -1;
        g_bdead_test_before_insert = on_bdead_before_insert;
        pthread_t rthr;
        if (pthread_create(&rthr, NULL, dead_keep_race_thread, NULL)) MDIE("pthread_create race");
        pthread_mutex_lock(&g_dkr.mu);
        while (!g_dkr.hit) pthread_cond_wait(&g_dkr.cv, &g_dkr.mu);
        pthread_mutex_unlock(&g_dkr.mu);

        /* Retire last pin & run pin_sweep -> botw_dead_forget while Thread A is paused before insert! */
        test_hle_retire_recording(&cb_r, ctl_r, sizeof ctl_r);
        test_hle_pin_sweep(26000); test_hle_pin_sweep(26001); test_hle_pin_sweep(26002);
        if (dm_nvn_pin_has_serial(s_race)) MDIE("case (d): s_race pin not swept during pause");

        pthread_mutex_lock(&g_dkr.mu);
        g_dkr.go = 1;
        pthread_cond_broadcast(&g_dkr.cv);
        pthread_mutex_unlock(&g_dkr.mu);
        pthread_join(rthr, NULL);
        g_bdead_test_before_insert = NULL;

        if (g_dkr.ret != 0) MDIE("case (d): botw_dead_keep returned %d instead of 0 after pin vanished", g_dkr.ret);
        if (bdead_has(s_race)) MDIE("case (d): s_race orphaned in g_bdead_kept after race");
        test_hle_tex_finalize(&t_race);
    }

    /* ======================================================================
       TEST (f): Multi-threaded lock-order & race stress (safe under ASan/UBSan/TSan).
       Keep pinned_s referenced by a live recording cb_s so pin_sweep never frees it
       while the replay loop calls botw_tex_follow / botw_dead_keep / botw_dead_forget.
       ====================================================================== */
    static uint8_t ctl_s[512];
    NVNtexture probe_t; memset(&probe_t, 0, sizeof probe_t);
    test_hle_tex_init(&probe_t, (NVNmemoryPool *)&tex_pool, 65536, 64, 64, NVN_FORMAT_RGBA8, 2, 3, 4, 5);
    NVNcommandBuffer cb_s; const tex_t *pinned_s = NULL;
    (void)test_hle_record_rt_and_t2b(&cb_s, ctl_s, sizeof ctl_s, (NVNmemoryPool *)&cmd_pool, sizeof cmds,
                                     &probe_t, (NVNbufferAddress)(uintptr_t)dst_mem, 64, 64, &pinned_s);
    test_hle_tex_finalize(&probe_t);
    StressCtx sctx = {.tex_pool = &tex_pool, .tex_mem = tex_mem, .stop = 0, .ops = 0};
    pthread_t thr;
    if (pthread_create(&thr, NULL, stress_guest_thread, &sctx)) MDIE("pthread_create stress");
    for (int iter = 0; iter < 400; iter++) {
        botw_tex_follow(pinned_s);
        uint64_t s = pinned_s->serial;
        (void)botw_dead_keep(s);
        botw_dead_forget(&s, 1);
        if ((iter & 63) == 0) test_hle_pin_sweep(30000 + (uint64_t)iter);
    }
    atomic_store_explicit(&sctx.stop, 1, memory_order_release);
    pthread_join(thr, NULL);
    if (atomic_load(&sctx.ops) == 0) MDIE("stress thread made zero iterations");
    test_hle_retire_recording(&cb_s, ctl_s, sizeof ctl_s);
    test_hle_pin_sweep(40000); test_hle_pin_sweep(40001); test_hle_pin_sweep(40002);

    mtl_finish();
    nvn_dirty_remove_range(tex_mem); mtl_pool_del(tex_mem); munmap(tex_mem, tex_span);
    nvn_dirty_remove_range(dst_mem); mtl_pool_del(dst_mem); munmap(dst_mem, dst_span);
    printf("ok: bw2 save thumbnail %s passed (stress ops=%llu)\n",
           stress_only ? "stress" : "full", (unsigned long long)atomic_load(&sctx.ops));
    return 0;
}
"""


def build_bw2_probe(out, extra_flags=()):
    game = next(g for g in games() if g[0] == 'botw ns2')
    _, gfx, base_switches = game
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    for fname, text in GENERATED.items():
        (out / fname).write_text(text)
    switches = [*base_switches, f'-I{out}', '-w', '-O1', *extra_flags]
    probe_m = out / 'bw2_save_probe.m'
    hle_c = out / 'bw2_hle_wrap.c'
    probe_m.write_text(PROBE_M)
    hle_c.write_text(HLE_WRAPPER_C)
    hle_extra = [f'-DHLE_NVN_C="{gfx / "nvn/hle_nvn.c"}"']
    if any('address' in f for f in extra_flags):
        # hle_nvn.c places e_nvn* structs in a custom Mach-O linker section iterated contiguously by nvn_init_slots.
        hle_extra += ['-mllvm', '-asan-globals=0']
    sources = [
        (probe_m, ['-fobjc-arc', f'-DNVN_MTL_M="{gfx / "nvn/nvn_mtl.m"}"']),
        (hle_c, hle_extra),
        (gfx / 'nvn/nvn_dirty.c', []),
        (gfx / 'nvn/nvn_tex.c', []),
        (gfx / 'nvn/nvn_thunks.S', []),
        (gfx / 'tex/nvn_deswizzle.c', []),
        (gfx / 'tex/nvn_fmt_mtl.c', []),
    ]
    objects = []
    for src, per_file in sources:
        obj = out / f'{src.stem}.o'
        res = clang(*switches, *per_file, '-c', src, '-o', obj)
        if res.returncode != 0:
            raise AssertionError(f'compile {src.name} failed:\n{res.stderr[-3000:]}')
        objects.append(obj)
    exe = out / 'bw2_save_probe'
    link = [*extra_flags, *objects, *FRAMEWORKS, '-Wl,-dead_strip', '-o', exe]
    linked = clang(*link)
    if linked.returncode != 0:
        (out / 'stand_ins.s').write_text(stand_ins(set(MISSING.findall(linked.stderr)), objects))
        linked = clang(*link, out / 'stand_ins.s')
        if linked.returncode != 0:
            raise AssertionError(f'link failed:\n{linked.stderr[-3000:]}')
    return exe


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64' and shutil.which('xcrun') and metal4_sdk(),
                     'macOS on Apple silicon with a Metal 4 SDK')
class Botw2SaveThumbnail(unittest.TestCase):
    def test_bw2_dead_keep_and_tex_follow_on_gpu(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_bw2_probe(Path(tmp) / 'default')
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        if run.returncode == NO_METAL4:
            self.skipTest('no Metal 4 GPU')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-3000:])
        self.assertIn('ok: bw2 save thumbnail full passed', run.stdout)

    def test_bw2_dead_keep_and_tex_follow_asan_ubsan(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_bw2_probe(Path(tmp) / 'asan',
                                  extra_flags=('-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                                               '-fno-omit-frame-pointer'))
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        if run.returncode == NO_METAL4:
            self.skipTest('no Metal 4 GPU')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-3000:])
        self.assertIn('ok: bw2 save thumbnail full passed', run.stdout)

    def test_bw2_dead_keep_and_tex_follow_tsan(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_bw2_probe(Path(tmp) / 'tsan', extra_flags=('-fsanitize=thread', '-fno-omit-frame-pointer'))
            run = subprocess.run([str(exe), 'stress'], capture_output=True, text=True, timeout=120)
        if run.returncode == NO_METAL4:
            self.skipTest('no Metal 4 GPU')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-3000:])
        self.assertIn('ok: bw2 save thumbnail stress passed', run.stdout)


if __name__ == '__main__':
    unittest.main()
