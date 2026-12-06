"""Ocarina of Time: asynchronous virtual-core preemption clears ap_sig_ns when handled,
checks pending preemption on SVC exit, and releases the virtual core around alias_map."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
THREADS = ROOT / 'games/oot/runtime/threads.c'
SERVICES = ROOT / 'games/oot/runtime/services.c'

PROBE_C = r'''
#include "threads.c"
#include <assert.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include <unistd.h>

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL %s\n", message); exit(2); }
uint64_t runtime_now_ns(void) {
    mach_timebase_info_data_t t;
    mach_timebase_info(&t);
    return (uint64_t)((__uint128_t)mach_absolute_time() * t.numer / t.denom);
}
uint64_t runtime_hle_tsd_off;   /* 0: handler finds owner outside guest code and refuses */
int runtime_guest_code_pc(uint64_t pc) { (void)pc; return 0; }
pthread_key_t runtime_keys[8];
uint64_t dm_nvn_frame_count(void) { return 0; }
void runtime_trace_guest(uint64_t fp, uint64_t lr) { (void)fp; (void)lr; }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
uint8_t *runtime_module_base(const char *name) { (void)name; return NULL; }
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off) { (void)pc; (void)name; (void)off; return 0; }
void runtime_thread_init(void) {}
void dm_thread_enter(uint64_t entry, uint64_t arg, uint64_t sp, uint64_t *hc) { (void)entry; (void)arg; (void)sp; (void)hc; }
_Noreturn void runtime_thread_leave(const uint64_t *hc, void *arg, void (*fn)(void *)) { (void)hc; fn(arg); abort(); }

static thr_t owner, waiter;
static volatile uintptr_t slot;
static volatile uint16_t tlr[0x110 / 2];
static _Atomic int phase;

static void *owner_main(void *unused) {
    (void)unused;
    pthread_setspecific(g_keythr, &owner);
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIGUSR2);
    pthread_sigmask(SIG_BLOCK, &s, NULL);   /* hold SIGUSR2 pending until phase 2 */
    pthread_mutex_lock(&G); core_take(&owner); pthread_mutex_unlock(&G);
    atomic_store(&phase, 1);
    while (atomic_load(&phase) < 2) usleep(100);
    pthread_sigmask(SIG_UNBLOCK, &s, NULL); /* pending SIGUSR2 runs totk_preempt_signal */
    while (atomic_load(&phase) < 3) usleep(100);
    /* Phase 3: checkpoint with preemption disabled defers via interrupt_flag (+0x102) */
    tlr[0x100 / 2] = 1;
    tlr[0x102 / 2] = 0;
    owner.preempt = 1;
    runtime_core_checkpoint();
    assert(tlr[0x102 / 2] == 1);
    assert(owner.cur_core == 4);
    /* Clear disable_count with no better waiter queued: checkpoint clears preempt and keeps core */
    tlr[0x100 / 2] = 0;
    runtime_core_checkpoint();
    assert(owner.preempt == 0);
    assert(owner.cur_core == 4);
    pthread_mutex_lock(&G); core_put(&owner); pthread_mutex_unlock(&G);
    return NULL;
}

int main(void) {
    unsetenv("TOTK_ASYNC_PREEMPT");
    unsetenv("TOTK_FREE_CORES");
    pthread_key_t reserved;
    assert(!pthread_key_create(&reserved, NULL));
    assert(!pthread_key_create(&g_keythr, NULL));
    owner = (thr_t){.handle = 0x100c, .cur_core = -1, .mask = 1u << 4, .core = 4, .prio = 47, .hle_slot = &slot, .tlr16 = tlr};
    waiter = (thr_t){.handle = 0x104b, .cur_core = -1, .mask = 1u << 4, .core = 4, .prio = 44};
    pthread_cond_init(&owner.cv, NULL);
    pthread_cond_init(&waiter.cv, NULL);
    assert(!pthread_create(&owner.pt, NULL, owner_main, NULL));
    while (atomic_load(&phase) < 1) usleep(100);

    pthread_mutex_lock(&G);
    /* 1. Owner in host function (*slot == 0): marked preempt=1, not signalled */
    slot = 0;
    assert(totk_kick(&waiter) == 1 && owner.preempt == 1);
    assert(g_ap_kicks == 0 && g_ap_skip_host == 1);

    /* 2. Owner in guest code: first kick signals; duplicate while unhandled is suppressed */
    slot = 0x1000;
    assert(totk_kick(&waiter) == 1);
    assert(g_ap_kicks == 1);
    assert(totk_kick(&waiter) == 1);
    assert(g_ap_kicks == 1 && g_ap_skip_recent == 1);

    /* 3. Safety-net timeout if a signal somehow stays unhandled past AP_RESIGNAL_NS */
    __atomic_store_n(&owner.ap_sig_ns, now_ns() - AP_RESIGNAL_NS - 1000000ull, __ATOMIC_RELEASE);
    assert(totk_kick(&waiter) == 1);
    assert(g_ap_kicks == 2);
    pthread_mutex_unlock(&G);

    /* 4. Once totk_preempt_signal runs, ap_sig_ns clears immediately (no 2 ms lockout) */
    atomic_store(&phase, 2);
    for (int i = 0; __atomic_load_n(&owner.ap_sig_ns, __ATOMIC_ACQUIRE) && i < 20000; i++) usleep(100);
    assert(__atomic_load_n(&owner.ap_sig_ns, __ATOMIC_ACQUIRE) == 0);
    assert(__atomic_load_n(&g_ap_refused, __ATOMIC_RELAXED) >= 1);

    pthread_mutex_lock(&G);
    assert(totk_kick(&waiter) == 1);
    assert(g_ap_kicks == 3);   /* sent immediately, well under 2 ms after previous signal */
    pthread_mutex_unlock(&G);

    atomic_store(&phase, 3);
    assert(!pthread_join(owner.pt, NULL));
    printf("ok: kicks=%llu refused=%llu skip_host=%llu skip_pending=%llu\n",
           (unsigned long long)g_ap_kicks,
           (unsigned long long)__atomic_load_n(&g_ap_refused, __ATOMIC_RELAXED),
           (unsigned long long)g_ap_skip_host,
           (unsigned long long)g_ap_skip_recent);
    return 0;
}
'''


class OotPreemptResignalTests(unittest.TestCase):
    def test_ap_sig_ns_clears_on_handler_and_checkpoint_respects_disable(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'probe.c'
            exe = Path(tmp) / 'probe'
            src.write_text(PROBE_C)
            subprocess.run(
                [
                    'xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-Wno-deprecated-declarations', '-DGAME_OOT=1', '-DGAME_NS2=1',
                    f'-I{THREADS.parent}',
                    f'-I{ROOT / "games/oot/third_party/d2r_gfx/gfx/nvn/include"}',
                    str(src), '-o', str(exe),
                ],
                check=True,
            )
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn('kicks=3', out.stdout)

    def test_svc_exit_checkpoint_and_alias_map_core_away(self):
        src = SERVICES.read_text()
        self.assertIn(
            'uint64_t runtime_svc(unsigned num,uint64_t *r,const char *module,uint64_t offset)'
            '{uint64_t v=runtime_svc_inner(num,r,module,offset);runtime_core_checkpoint();return v;}',
            src,
        )
        self.assertNotIn('#ifdef GAME_BOTW\n/* Breath of the Wild', src)
        self.assertIn(
            'case 0x2c:case 0x2d:{uint64_t a=r[0],n=r[1];int away=runtime_core_away();'
            'r[0]=alias_map(num==0x2d,a,n);runtime_core_back(&away);',
            src,
        )


if __name__ == '__main__':
    unittest.main()
