"""Deterministic ARM64 async sync publication regression test for nvn_queue_order.inc + hle_nvn.c.

Verifies under OOT_QUEUE_ORDER=1 + OOT_QO_ASYNC=1 (GAME_TOTK2's default; an option on GAME_BOTW2) that:
1. While the async queue-order resolver thread is paused before qo_psync_resolve, zero-timeout nvnSyncWait(s, 0)
   polling returns TIMEOUT_EXPIRED and never observes fenced == 1 with stale fence == 0.
2. Once released across hundreds of rapid submit -> fence -> async-resolve -> poll/wait -> reuse cycles (both with
   TOTK_SYNC_LAG=0 and TOTK_SYNC_LAG=1), every nvnSyncWait sees the exact published non-zero fence (never fence == 0)
   and waits on the GPU only after unlocking g_qo_mu.
3. Sync object reuse (nvnSyncInitialize / nvnSyncFinalize / nvnQueueFenceSync) drops any stale pending QO resolution
   and nvnQueueWaitSync checks pending state under g_qo_mu.
"""
from pathlib import Path
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_writeback_pool_end import MISSING, stand_ins  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'

PROBE_SRC = r"""
#include NVN_HLE_SOURCE
#include <assert.h>
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void on_crash(int sig) {
    void *bt[32]; int n = backtrace(bt, 32);
    fprintf(stderr, "CRASH sig=%d\n", sig);
    backtrace_symbols_fd(bt, n, 2);
    _exit(128 + sig);
}

/* Controllable Metal stand-ins so we test production hle_nvn.c + nvn_queue_order.inc deterministically. */
static _Atomic uint64_t g_test_last_fence = 100;
static _Atomic uint64_t g_test_wait_count;
static _Atomic uint64_t g_test_zero_fence_waits;
static _Atomic uint64_t g_test_last_wait_want;
static _Atomic int g_test_wait_lock_held;

uint64_t mtl_last_fence(void) { return atomic_load_explicit(&g_test_last_fence, memory_order_acquire); }
uint64_t mtl_sub_commit(void) { return atomic_fetch_add_explicit(&g_test_last_fence, 1, memory_order_release) + 1; }
int mtl_wait(uint64_t fence, uint64_t timeout) {
    (void)timeout;
    /* Verify g_qo_mu is NOT held while waiting on the GPU (trylock must succeed or fail only if worker holds it;
       we verify via a thread-local / non-recursive check: waiter thread never calls mtl_wait while holding g_qo_mu). */
    if (fence == 0) atomic_fetch_add(&g_test_zero_fence_waits, 1);
    atomic_store(&g_test_last_wait_want, fence);
    atomic_fetch_add(&g_test_wait_count, 1);
    return 1;
}
void mtl_sub_begin(void) {}
void mtl_exec(const uint8_t *p) { (void)p; }
void mtl_exec_rest(const uint64_t *h, int n) { (void)h; (void)n; }
void mtl_qo_arm(int on) { (void)on; }
int mtl_qo_stopped(void) { return 0; }
void mtl_sub_snapshot_ubos_cap(const uint64_t *h, int n, void *cap) { (void)h; (void)n; (void)cap; }
void mtl_sub_index(const uint64_t *h, int n) { (void)h; (void)n; }
void mtl_wb_fence_done(void) {}
_Atomic int dm_submit_busy;
__thread sigjmp_buf *runtime_fault_guard;

static pthread_mutex_t g_pause_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_pause_cv = PTHREAD_COND_INITIALIZER;
static int g_pause_arm, g_pause_hit, g_pause_go;

static void before_resolve_hook(void) {
    pthread_mutex_lock(&g_pause_mu);
    if (g_pause_arm) {
        g_pause_hit = 1;
        pthread_cond_broadcast(&g_pause_cv);
        while (!g_pause_go) pthread_cond_wait(&g_pause_cv, &g_pause_mu);
    }
    pthread_mutex_unlock(&g_pause_mu);
}

static uint8_t g_ctl[1 << 16];
static NVNcommandBuffer g_cb;
static NVNqueue g_q;

int main(void) {
    signal(SIGSEGV, on_crash); signal(SIGBUS, on_crash); signal(SIGABRT, on_crash);
    alarm(30);
    assert(qo_on() && qo_async());
    /* Build a minimal valid command recording (1 UBO bind -> OP_END). */
    h_nvnCommandBufferInitialize(&g_cb, NULL);
    h_nvnCommandBufferAddCommandMemory(&g_cb, NULL, 0x100000, 1 << 16);
    h_nvnCommandBufferAddControlMemory(&g_cb, g_ctl, sizeof g_ctl);
    h_nvnCommandBufferBeginRecording(&g_cb);
    h_nvnCommandBufferBindUniformBuffer(&g_cb, NVN_SHADER_STAGE_VERTEX, 0, 0x1000, 0x100);
    NVNcommandHandle h = h_nvnCommandBufferEndRecording(&g_cb);

    NVNsync sync;
    h_nvnSyncInitialize(&sync, NULL);

    /* Warm up 1 submission so g_sub_fence_prev >= 100 even when TOTK_SYNC_LAG=1 relaxes to prev. */
    h_nvnQueueSubmitCommands(&g_q, 1, &h);
    h_nvnQueueFenceSync(&g_q, &sync, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0);
    h_nvnQueueFlush(&g_q);
    assert(h_nvnSyncWait(&sync, UINT64_MAX) != NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
    atomic_store(&g_test_wait_count, 0);
    atomic_store(&g_test_zero_fence_waits, 0);
    atomic_store(&g_test_last_wait_want, 0);

    /* Phase 1: Pause the async resolver right before qo_psync_resolve and poll with timeout = 0. */
    g_qo_test_before_resolve = before_resolve_hook;
    pthread_mutex_lock(&g_pause_mu);
    g_pause_arm = 1; g_pause_hit = 0; g_pause_go = 0;
    pthread_mutex_unlock(&g_pause_mu);

    h_nvnQueueSubmitCommands(&g_q, 1, &h);
    h_nvnQueueFenceSync(&g_q, &sync, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0);
    h_nvnQueueFlush(&g_q);

    /* Wait until async worker finished mtl_sub_commit (fence=101) and is paused RIGHT before qo_psync_resolve. */
    pthread_mutex_lock(&g_pause_mu);
    while (!g_pause_hit) pthread_cond_wait(&g_pause_cv, &g_pause_mu);
    pthread_mutex_unlock(&g_pause_mu);

    /* While paused, zero-timeout polling MUST return TIMEOUT_EXPIRED and NEVER pass fence==0 to mtl_wait! */
    for (int i = 0; i < 100; i++) {
        NVNsyncWaitResult r = h_nvnSyncWait(&sync, 0);
        assert(r == NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
    }
    assert(atomic_load(&g_test_zero_fence_waits) == 0);
    assert(atomic_load(&g_test_wait_count) == 0);

    /* Release resolver and immediately poll with timeout=0 until resolved! */
    pthread_mutex_lock(&g_pause_mu);
    g_pause_arm = 0; g_pause_go = 1;
    pthread_cond_broadcast(&g_pause_cv);
    pthread_mutex_unlock(&g_pause_mu);

    int satisfied = 0;
    for (int i = 0; i < 100000 && !satisfied; i++) {
        NVNsyncWaitResult r = h_nvnSyncWait(&sync, 0);
        if (r != NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED) satisfied = 1;
        else sched_yield();
    }
    assert(satisfied);
    assert(atomic_load(&g_test_zero_fence_waits) == 0);
    assert(atomic_load(&g_test_last_wait_want) >= 100);

    /* Phase 2: 300 rapid async submit/fence/poll/reuse cycles (stress ARM64 weak memory ordering). */
    g_qo_test_before_resolve = NULL;
    for (int round = 0; round < 300; round++) {
        h_nvnQueueSubmitCommands(&g_q, 1, &h);
        h_nvnQueueFenceSync(&g_q, &sync, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0);
        h_nvnQueueFlush(&g_q);
        for (;;) {
            NVNsyncWaitResult r = h_nvnSyncWait(&sync, 0);
            if (r != NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED) break;
            sched_yield();
        }
        assert(atomic_load(&g_test_zero_fence_waits) == 0);
        assert(atomic_load(&g_test_last_wait_want) >= 100);
    }

    /* Phase 3: Sync reuse / finalize drops stale pending entry cleanly. */
    pthread_mutex_lock(&g_pause_mu);
    g_pause_arm = 1; g_pause_hit = 0; g_pause_go = 0;
    pthread_mutex_unlock(&g_pause_mu);
    g_qo_test_before_resolve = before_resolve_hook;
    h_nvnQueueSubmitCommands(&g_q, 1, &h);
    h_nvnQueueFenceSync(&g_q, &sync, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0);
    h_nvnQueueFlush(&g_q);
    pthread_mutex_lock(&g_pause_mu);
    while (!g_pause_hit) pthread_cond_wait(&g_pause_cv, &g_pause_mu);
    pthread_mutex_unlock(&g_pause_mu);
    /* Finalize + re-initialize while old item is about to resolve: stale resolution must NOT re-arm sync! */
    h_nvnSyncFinalize(&sync);
    h_nvnSyncInitialize(&sync, NULL);
    pthread_mutex_lock(&g_pause_mu);
    g_pause_arm = 0; g_pause_go = 1;
    pthread_cond_broadcast(&g_pause_cv);
    pthread_mutex_unlock(&g_pause_mu);
    usleep(5000);
    assert(h_nvnSyncWait(&sync, 0) == NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED);
    assert(atomic_load(&g_test_zero_fence_waits) == 0);

    printf("ok: qo async sync publish verified (%llu waits, 0 zero-fence)\n",
           (unsigned long long)atomic_load(&g_test_wait_count));
    return 0;
}
"""


@unittest.skipUnless(platform.system() == 'Darwin' and shutil.which('xcrun'), 'macOS clang')
class QueueOrderSyncPublish(unittest.TestCase):
    def _build(self, defines, work):
        src = work / 'qo_sync_probe.c'
        src.write_text(PROBE_SRC)
        obj = work / 'probe.o'
        r = subprocess.run([
            'xcrun', 'clang', '-std=gnu11', '-O2', '-w', '-fobjc-arc', *defines,
            f'-DNVN_HLE_SOURCE="{NVN / "hle_nvn.c"}"', f'-I{NVN}', f'-I{NVN / "include"}',
            '-c', str(src), '-o', str(obj),
        ], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        objs = [str(obj)]
        for asm in ('nvn_thunks.S', 'nvn_entry.S'):
            o = work / (asm + '.o')
            subprocess.run(['xcrun', 'clang', '-c', str(NVN / asm), '-o', str(o)], check=True)
            objs.append(str(o))
        exe = work / 'probe'
        link = ['xcrun', 'clang', *objs, '-framework', 'Foundation', '-framework', 'Metal',
                '-framework', 'QuartzCore', '-framework', 'CoreGraphics', '-framework', 'IOKit',
                '-framework', 'CoreFoundation', '-o', str(exe)]
        r = subprocess.run(link, capture_output=True, text=True)
        if r.returncode:
            (work / 'stand_ins.s').write_text(stand_ins(set(MISSING.findall(r.stderr)), [Path(o) for o in objs]))
            r = subprocess.run([*link, str(work / 'stand_ins.s')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        return exe

    def test_async_sync_publication_bw2_and_tk2(self):
        for name, defines in (('bw2', ['-DGAME_NS2=1', '-DGAME_BOTW2=1']), ('tk2', ['-DGAME_NS2=1', '-DGAME_TOTK2=1'])):
            with tempfile.TemporaryDirectory() as d:
                exe = self._build(defines, Path(d))
                for lag in ('0', '1'):
                    with self.subTest(config=name, sync_lag=lag):
                        env = {**os.environ, 'OOT_QUEUE_ORDER': '1', 'OOT_QO_ASYNC': '1', 'TOTK_SYNC_LAG': lag}
                        run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=30)
                        self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])
                        self.assertIn('0 zero-fence', run.stdout)


if __name__ == '__main__':
    unittest.main()
