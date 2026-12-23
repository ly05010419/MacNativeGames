/* Odyssey's guest threads on the shared scheduler (shared/runtime/threads.c, with Tears of the Kingdom's asynchronous
   preemption, since a8734d19). The game once stood still at the end of a cutscene (2b74c339): a thread spun in the game's
   own code, with no SVC, on the core a better thread waited for. The scheduler's own core_take, core_put, totk_kick and
   signal handler run here, one case a process:
     spin    such a thread gives its core to the better one
     host    one interrupted in a host function, holding the scheduler's lock, is left alone; back in the game's code it yields
     equal   a waiter of the same priority does not take the core (Horizon's rule; there is no rule against starvation)
     off     TOTK_ASYNC_PREEMPT=0: the spinning thread keeps the core, so "spin" passes because of the preemption alone */
#include "../../runtime/threads.c"
#include <assert.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include <unistd.h>

extern void probe_guest_spin(_Atomic int *done), probe_guest_end(void);
_Noreturn void runtime_fail(const char *s) { fprintf(stderr, "FAIL %s\n", s); exit(2); }
uint64_t runtime_now_ns(void) { mach_timebase_info_data_t t; mach_timebase_info(&t); return (uint64_t)((__uint128_t)mach_absolute_time() * t.numer / t.denom); }
uint64_t runtime_hle_tsd_off;   /* where a thread keeps its host stack: 0 there while it runs a host function */
pthread_key_t runtime_keys[8];  /* [2]: the game's thread-local region */
int runtime_guest_code_pc(uint64_t pc) { return pc >= (uintptr_t)probe_guest_spin && pc < (uintptr_t)probe_guest_end; }
int runtime_module_offset(uint64_t pc, const char **name, uint64_t *off) { (void)pc; (void)name; (void)off; return 0; }
uint64_t dm_nvn_frame_count(void) { return 0; }
void runtime_trace_guest(uint64_t fp, uint64_t lr) { (void)fp; (void)lr; }
void runtime_thread_init(void) {}
void dm_thread_enter(uint64_t entry, uint64_t arg, uint64_t sp, uint64_t *hc) { (void)entry; (void)arg; (void)sp; (void)hc; }
_Noreturn void runtime_thread_leave(const uint64_t *hc, void *arg, void (*fn)(void *)) { (void)hc; fn(arg); abort(); }

static thr_t owner, waiter;
static pthread_key_t host_stack;
static uint16_t region[2][0x110 / 2];
static _Atomic int in_host, leave_host, spinning, done, got_core;
static int host_case;

static void enter(thr_t *t, uint16_t *tlr) {   /* as guest_thread_init and the first SVC do; returns holding G */
    pthread_setspecific(g_keythr, t); pthread_setspecific(runtime_keys[2], tlr); totk_note_self(t);
    pthread_mutex_lock(&G); core_take(t);
}
static void *own_core(void *unused) {
    (void)unused; enter(&owner, region[0]);
    if (host_case) { atomic_store(&in_host, 1); while (!atomic_load(&leave_host)) usleep(100); }   /* a host function that holds G */
    pthread_mutex_unlock(&G);
    pthread_setspecific(host_stack, (void *)1);   /* the game's own code from here on */
    atomic_store(&spinning, 1); probe_guest_spin(&done);
    pthread_setspecific(host_stack, NULL);
    pthread_mutex_lock(&G); core_put(&owner); pthread_mutex_unlock(&G);
    return NULL;
}
static void *wait_core(void *unused) {
    (void)unused; enter(&waiter, region[1]);
    atomic_store(&got_core, 1); atomic_store(&done, 1);
    core_put(&waiter); pthread_mutex_unlock(&G);
    return NULL;
}
static int within(_Atomic int *flag, int ms) { for (int i = 0; i < ms * 10 && !atomic_load(flag); i++) usleep(100); return atomic_load(flag); }

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *what = argv[1]; int off = !strcmp(what, "off"), equal = !strcmp(what, "equal"); host_case = !strcmp(what, "host");
    unsetenv("TOTK_FREE_CORES"); if (off) setenv("TOTK_ASYNC_PREEMPT", "0", 1); else unsetenv("TOTK_ASYNC_PREEMPT");
    pthread_key_t reserved; assert(!pthread_key_create(&reserved, NULL));   /* the loader makes its keys first: none is 0 */
    assert(!pthread_key_create(&g_keythr, NULL) && !pthread_key_create(&host_stack, NULL) && !pthread_key_create(&runtime_keys[2], NULL));
    runtime_hle_tsd_off = (uint64_t)host_stack * 8;
    owner = (thr_t){.handle = 0x1001, .cur_core = -1, .mask = 1, .core = 0, .prio = 44};
    waiter = (thr_t){.handle = 0x1002, .cur_core = -1, .mask = 1, .core = 0, .prio = equal ? 44 : 43};
    pthread_cond_init(&owner.cv, NULL); pthread_cond_init(&waiter.cv, NULL);
    pthread_mutex_lock(&G); (void)totk_ap_on(); pthread_mutex_unlock(&G);   /* the handler is in place before any signal */
    assert(!pthread_create(&owner.pt, NULL, own_core, NULL));
    if (host_case) {
        assert(within(&in_host, 5000));
        __atomic_store_n(&owner.preempt, 1, __ATOMIC_RELEASE);
        assert(!pthread_kill(owner.pt, SIGUSR2));   /* it waits for G for ever if the handler takes it there */
        for (int i = 0; i < 50000 && !__atomic_load_n(&g_ap_refused, __ATOMIC_RELAXED); i++) usleep(100);
        assert(__atomic_load_n(&g_ap_refused, __ATOMIC_RELAXED) == 1 && owner.cur_core == 0);
        atomic_store(&leave_host, 1);
    }
    assert(within(&spinning, 5000));
    uint64_t start = now_ns(); assert(!pthread_create(&waiter.pt, NULL, wait_core, NULL));
    if (off || equal) {
        if (within(&got_core, 200)) { fprintf(stderr, "FAIL %s: the waiter took the core from the spinning thread\n", what); return 1; }
        atomic_store(&done, 1);   /* only its own end gives the core up */
    }
    if (!within(&got_core, 5000)) { fprintf(stderr, "FAIL %s: the spinning thread still holds the core after 5 s\n", what); return 1; }
    assert(!pthread_join(waiter.pt, NULL) && !pthread_join(owner.pt, NULL));
    assert((g_ap_taken == 1) == !(off || equal) && !g_core_owner[0]);
    printf("%s: the core changed hands after %.2f ms, taken %llu times in the handler\n", what, (now_ns() - start) / 1e6, (unsigned long long)g_ap_taken);
    return 0;
}
