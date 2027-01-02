"""scripts/live_layouts.py: the list that changes the UI layouts in the running game (runtime/layouts_live.h); and that a build
and an express update put the 16:10 layouts into the app."""
import shutil, struct, subprocess, sys, tempfile, unittest
from pathlib import Path
from unittest import mock
ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'games/totk/scripts'), str(ROOT)]
_BUILD_IMPORT_ERROR = None
try:
    import build_app, live_layouts as live, update_runtime
except ImportError as error:
    _BUILD_IMPORT_ERROR = str(error)
    build_app = live = update_runtime = None

LAYOUTS_LIVE_PROBE = r'''
#include <TargetConditionals.h>
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/thread_act.h>

static pthread_mutex_t memory_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_region;
static size_t g_region_len;
static uint8_t *g_extra_region;
static size_t g_extra_len;

static double scan_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static int scan_read(uint64_t at, void *to, uint64_t len) {
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), at, len, (mach_vm_address_t)(uintptr_t)to, &got) == KERN_SUCCESS && got == len;
}
static _Atomic int g_scan_ranges_calls = 0;
static void scan_ranges(void (*each)(uint64_t start, uint64_t end)) {
    atomic_fetch_add(&g_scan_ranges_calls, 1);
    if (g_region && g_region_len) each((uintptr_t)g_region, (uintptr_t)g_region + g_region_len);
    if (g_extra_region && g_extra_len) each((uintptr_t)g_extra_region, (uintptr_t)g_extra_region + g_extra_len);
}

#ifdef PROBE_SEALED_FREEZE_GATE
/* Linked with the real shared/runtime/threads.c. */
#include <mach/mach_time.h>

extern uint32_t svc_thread_main_init(void);
extern int svc_thread(int num, uint64_t *regs);

_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL %s\n", message); _exit(2); }
uint64_t runtime_now_ns(void) {
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    return (uint64_t)((__uint128_t)mach_absolute_time() * tb.numer / tb.denom);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }
void runtime_thread_init(void) {}
uint64_t runtime_hle_tsd_off;
int runtime_guest_code_pc(uint64_t pc) { (void)pc; return 0; }
pthread_key_t runtime_keys[8];
_Noreturn void runtime_thread_leave(const uint64_t *host_context, void *arg, void (*fn)(void *)) {
    (void)host_context;
    fn(arg);
    _exit(3);
}

static _Atomic uint64_t g_guest1_ticks = 0;
static _Atomic int g_guest1_stop = 0;
static _Atomic uint64_t g_guest2_ticks = 0;
static _Atomic int g_guest2_stop = 0;
static _Atomic int g_guest_entered[8];

void dm_thread_enter(uint64_t entry, uint64_t arg, uint64_t sp, uint64_t *host_context) {
    (void)arg; (void)sp; (void)host_context;
    if (entry == 1) {
        while (!atomic_load(&g_guest1_stop)) {
            atomic_fetch_add(&g_guest1_ticks, 1);
            usleep(1000);
        }
    } else if (entry == 2) {
        while (!atomic_load(&g_guest2_stop)) {
            atomic_fetch_add(&g_guest2_ticks, 1);
            usleep(1000);
        }
    } else if (entry < 8) {
        atomic_store(&g_guest_entered[entry], 1);
    }
    uint64_t r[32] = {0};
    svc_thread(0x0A, r);
    _exit(4);
}

static uint32_t create_guest_thread(uint64_t entry) {
    uint64_t r[32] = {0};
    r[1] = entry;
    r[2] = 0;
    r[3] = 0x100000ULL;
    r[4] = 44;
    r[5] = (uint64_t)(int64_t)-1;
    assert(svc_thread(0x08, r) == 1 && r[0] == 0);
    return (uint32_t)r[1];
}
static void start_guest_thread(uint32_t handle) {
    uint64_t r[32] = {0};
    r[0] = handle;
    assert(svc_thread(0x09, r) == 1 && r[0] == 0);
}
#else
static _Atomic int g_paused = 0;
static int g_pause_calls = 0;
static int g_resume_calls = 0;
static int g_pause_should_fail = 0;
static void (*g_on_pause)(void) = NULL;
static int g_write_calls = 0;
static int g_fail_write_at1 = 0;
static int g_fail_write_at2 = 0;
static kern_return_t probe_mach_vm_write(vm_map_t task, mach_vm_address_t address, vm_offset_t data, mach_msg_type_number_t count) {
    int n = ++g_write_calls;
    if ((g_fail_write_at1 && n == g_fail_write_at1) || (g_fail_write_at2 && n == g_fail_write_at2))
        return KERN_PROTECTION_FAILURE;
    return mach_vm_write(task, address, data, count);
}
#define mach_vm_write probe_mach_vm_write
#endif

#ifndef GAME_TOTK2
#define TOTK_GAME_V143 1
#endif
#include "layouts_live.h"
#ifndef PROBE_SEALED_FREEZE_GATE
#undef mach_vm_write
#endif

#ifndef PROBE_SEALED_FREEZE_GATE
int runtime_guest_freeze_begin(unsigned *ports, int max) {
    (void)ports; (void)max;
    g_pause_calls++;
    if (g_pause_should_fail) return -1;
    if (g_on_pause) g_on_pause();
    atomic_store(&g_paused, 1);
    return 0;
}
void runtime_guest_freeze_end(const unsigned *ports, int nports) {
    (void)ports; assert(nports == 0);
    g_resume_calls++;
    atomic_store(&g_paused, 0);
}
#endif

/* Synthetic memory layout in g_region (4 x 16 KiB pages):
   Page 0 (+0x0000): unpacked archive (64-byte header + 2 patched words at +0x40 and +0x44)
   Page 1 (+0x4000): live RootPane + child panes (AppMap_00: RootPane, N_Cut_00, N_Cut_01)
   Page 2 (+0x8000): secondary RootPane (used for unmapped-page TOCTOU test)
*/
enum {
    OFF_ARCHIVE = 0x0000,
    OFF_WORD0   = 0x0040,
    OFF_WORD1   = 0x0044,
    OFF_ROOT1   = 0x4100,
    OFF_CHILD0  = 0x4300,
    OFF_CHILD1  = 0x4500,
    OFF_ROOT2   = 0x8100,
    OFF_R2_C0   = 0x8300,
    OFF_R2_C1   = 0x8500,
};

static void write_u64(uint8_t *base, size_t off, uint64_t v) { memcpy(base + off, &v, 8); }
static void write_f32(uint8_t *base, size_t off, float v) { memcpy(base + off, &v, 4); }
static float read_f32(const uint8_t *base, size_t off) { float v; memcpy(&v, base + off, 4); return v; }

static void init_pane(uint8_t *base, size_t off, uint64_t parent, const char *name, float y, float sy, float h, uint8_t flags) {
    memset(base + off, 0, 0xd0);
    uint64_t self = (uintptr_t)(base + off);
    write_u64(base, off + 0x00, 0x100000000ULL);   /* non-null vtable */
    write_u64(base, off + 0x08, self + 0x08);      /* link */
    write_u64(base, off + 0x18, parent);
    write_u64(base, off + 0x20, self + 0x20);      /* empty children list */
    write_f32(base, off + 0x34, y);
    write_f32(base, off + 0x4c, sy);
    write_f32(base, off + 0x54, h);
    base[off + 0x58] = flags;
    strncpy((char *)(base + off + 0xb0), name, 24);
}
static void link_children(uint8_t *base, size_t parent_off, size_t c0_off, size_t c1_off) {
    uint64_t p_head = (uintptr_t)(base + parent_off + 0x20);
    uint64_t c0_link = (uintptr_t)(base + c0_off + 0x08);
    uint64_t c1_link = (uintptr_t)(base + c1_off + 0x08);
    write_u64(base, parent_off + 0x20, c0_link);
    write_u64(base, c0_off + 0x08, c1_link);
    write_u64(base, c1_off + 0x08, p_head);
}

static uint8_t g_head[64];
static const uint8_t g_w0_own[4] = {0x11, 0x22, 0x33, 0x44};
static const uint8_t g_w0_tall[4] = {0xaa, 0xbb, 0xcc, 0xdd};
static const uint8_t g_w1_own[4] = {0x00, 0x00, 0x80, 0x3f};
static const uint8_t g_w1_tall[4] = {0x66, 0x66, 0x66, 0x3f};

static void reset_guest(int include_root2) {
    assert(mprotect(g_region, g_region_len, PROT_READ | PROT_WRITE) == 0);
    memset(g_region, 0, g_region_len);
    memcpy(g_region + OFF_ARCHIVE, g_head, 64);
    memcpy(g_region + OFF_WORD0, g_w0_own, 4);
    memcpy(g_region + OFF_WORD1, g_w1_own, 4);

    init_pane(g_region, OFF_ROOT1, 0, "RootPane", 0.0f, 1.0f, 1080.0f, 0x01);
    init_pane(g_region, OFF_CHILD0, (uintptr_t)(g_region + OFF_ROOT1), "N_Cut_00", -360.0f, 1.0f, 60.0f, 0x02);
    init_pane(g_region, OFF_CHILD1, (uintptr_t)(g_region + OFF_ROOT1), "N_Cut_01", 10.0f, 1.0f, 60.0f, 0x04);
    link_children(g_region, OFF_ROOT1, OFF_CHILD0, OFF_CHILD1);

    if (include_root2) {
        init_pane(g_region, OFF_ROOT2, 0, "RootPane", 0.0f, 1.0f, 1080.0f, 0x01);
        init_pane(g_region, OFF_R2_C0, (uintptr_t)(g_region + OFF_ROOT2), "N_Cut_00", -360.0f, 1.0f, 60.0f, 0x02);
        init_pane(g_region, OFF_R2_C1, (uintptr_t)(g_region + OFF_ROOT2), "N_Cut_01", 10.0f, 1.0f, 60.0f, 0x04);
        link_children(g_region, OFF_ROOT2, OFF_R2_C0, OFF_R2_C1);
    }

    pthread_mutex_lock(&ll_lock);
    ll_shape = 16.0 / 9.0;
    pthread_mutex_unlock(&ll_lock);
}

static void write_tsv(const char *path) {
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    fputs("S\t", f);
    for (int i = 0; i < 64; i++) fprintf(f, "%02x", g_head[i]);
    fputc('\n', f);
    fprintf(f, "A\t%u\t11223344\taabbccdd\n", OFF_WORD0);
    fprintf(f, "A\t%u\t0000803f\t6666663f\n", OFF_WORD1);
    fprintf(f, "L\tAppMap_00\t0\t0.9\tN_Cut_00\tN_Cut_01\n");
    fprintf(f, "E\tAppMap_00\tN_Cut_00\tY\t-360\t-420\n");
    fprintf(f, "E\tAppMap_00\tN_Cut_01\ty\t10\t25\n");
    fclose(f);
}

static void assert_still_own(void) {
    assert(memcmp(g_region + OFF_WORD0, g_w0_own, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_own, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 1.0f) < 1e-5f);
    assert(g_region[OFF_ROOT1 + 0x58] == 0x01);
    assert(fabsf(read_f32(g_region, OFF_CHILD0 + 0x34) - (-360.0f)) < 1e-4f);
    assert(g_region[OFF_CHILD0 + 0x58] == 0x02);
    assert(fabsf(read_f32(g_region, OFF_CHILD1 + 0x34) - 10.0f) < 1e-4f);
    assert(g_region[OFF_CHILD1 + 0x58] == 0x04);
}
#ifndef PROBE_SEALED_FREEZE_GATE
static void on_pause_verify_zero_writes(void) { assert_still_own(); }
static void on_pause_corrupt_header(void) { assert_still_own(); g_region[OFF_ARCHIVE + 7] ^= 0xff; }
static void on_pause_corrupt_word1(void) { assert_still_own(); g_region[OFF_WORD1] ^= 0xff; }
static void on_pause_nan_pane(void) { assert_still_own(); write_f32(g_region, OFF_CHILD1 + 0x34, NAN); }
static void on_pause_unmap_root2(void) {
    assert_still_own();
    assert(mprotect(g_region + 0x8000, 0x4000, PROT_NONE) == 0);
}
#endif

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *tsv = argv[1];
    for (int i = 0; i < 64; i++) g_head[i] = (uint8_t)(0x40 + i);
    g_head[0] = 'S'; g_head[1] = 'A'; g_head[2] = 'R'; g_head[3] = 'C';
    write_tsv(tsv);

    g_region_len = 0x10000;
    g_region = mmap(NULL, g_region_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(g_region != MAP_FAILED);

#ifdef PROBE_SEALED_FREEZE_GATE
    /* Real shared/runtime/threads.c freeze gate. */
    (void)svc_thread_main_init();

    /* 1. Active guest thread running while runtime_layouts_live switches 16:9 -> 16:10 -> 16:9. */
    uint32_t h1 = create_guest_thread(1);
    start_guest_thread(h1);
    for (int i = 0; i < 500 && atomic_load(&g_guest1_ticks) == 0; i++) usleep(1000);
    assert(atomic_load(&g_guest1_ticks) > 0);

    reset_guest(0);
    assert_still_own();
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 1);
    assert(fabs(runtime_layout_aspect() - UI_LAYOUT_TALL) < 1e-6);
    assert(memcmp(g_region + OFF_WORD0, g_w0_tall, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_tall, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 0.9f) < 1e-5f);
    assert(g_region[OFF_ROOT1 + 0x58] == 0x11);
    assert(runtime_layouts_live(16.0 / 9.0, tsv) == 1);
    assert(memcmp(g_region + OFF_WORD0, g_w0_own, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_own, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 1.0f) < 1e-5f);
    assert(fabsf(read_f32(g_region, OFF_CHILD0 + 0x34) - (-360.0f)) < 1e-4f);
    assert(fabsf(read_f32(g_region, OFF_CHILD1 + 0x34) - 10.0f) < 1e-4f);
    assert((g_region[OFF_ROOT1 + 0x58] & 0x10) != 0);

    /* 2. Newly created & started guest threads MUST NOT enter guest code while frozen. */
    uint32_t h_precreated = create_guest_thread(4);
    usleep(5000);   /* let precreated thread reach thread_main waiting on t->cv */

    unsigned ports[64];
    int nf = runtime_guest_freeze_begin(ports, 64);
    assert(nf >= 1);
    uint64_t frozen_ticks = atomic_load(&g_guest1_ticks);

    /* Create+start a brand-new thread AND start the pre-created thread while frozen. */
    uint32_t h_new = create_guest_thread(3);
    start_guest_thread(h_new);
    start_guest_thread(h_precreated);
    usleep(30000);

    /* Neither newly started thread may have entered guest code, and active thread 1 must remain suspended. */
    assert(atomic_load(&g_guest_entered[3]) == 0);
    assert(atomic_load(&g_guest_entered[4]) == 0);
    assert(atomic_load(&g_guest1_ticks) == frozen_ticks);

    runtime_guest_freeze_end(ports, nf);

    /* After freeze_end, both newly started threads must proceed immediately and thread 1 must resume. */
    for (int i = 0; i < 500 && (!atomic_load(&g_guest_entered[3]) || !atomic_load(&g_guest_entered[4]) ||
                                atomic_load(&g_guest1_ticks) == frozen_ticks); i++) usleep(1000);
    assert(atomic_load(&g_guest_entered[3]) == 1);
    assert(atomic_load(&g_guest_entered[4]) == 1);
    assert(atomic_load(&g_guest1_ticks) > frozen_ticks);

    /* 3. Capacity overflow rollback: with 2 active guest threads, max=1 fails cleanly and unblocks start. */
    uint32_t h2 = create_guest_thread(2);
    start_guest_thread(h2);
    for (int i = 0; i < 500 && atomic_load(&g_guest2_ticks) == 0; i++) usleep(1000);
    assert(atomic_load(&g_guest2_ticks) > 0);

    unsigned one_port[1];
    assert(runtime_guest_freeze_begin(one_port, 1) == -1);
    /* Verify both active threads keep running after rollback, then release core 2 for thread 5. */
    uint64_t t1_rb = atomic_load(&g_guest1_ticks), t2_rb = atomic_load(&g_guest2_ticks);
    for (int i = 0; i < 500 && (atomic_load(&g_guest1_ticks) == t1_rb || atomic_load(&g_guest2_ticks) == t2_rb); i++) usleep(1000);
    assert(atomic_load(&g_guest1_ticks) > t1_rb && atomic_load(&g_guest2_ticks) > t2_rb);
    atomic_store(&g_guest2_stop, 1);

    uint32_t h_after = create_guest_thread(5);
    start_guest_thread(h_after);
    for (int i = 0; i < 500 && !atomic_load(&g_guest_entered[5]); i++) usleep(1000);
    assert(atomic_load(&g_guest_entered[5]) == 1);

    atomic_store(&g_guest1_stop, 1);
    usleep(10000);
    puts("sealed freeze gate ok");
#else
    /* 1. Happy path: heavy scan runs before pause (zero writes before pause), commit inside pause, resume on exit. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 0; g_on_pause = on_pause_verify_zero_writes;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 1);
    assert(g_pause_calls == 1 && g_resume_calls == 1 && atomic_load(&g_paused) == 0);
    assert(fabs(runtime_layout_aspect() - UI_LAYOUT_TALL) < 1e-6);
    assert(memcmp(g_region + OFF_WORD0, g_w0_tall, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_tall, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 0.9f) < 1e-5f);
    assert(g_region[OFF_ROOT1 + 0x58] == 0x11);
    assert(fabsf(read_f32(g_region, OFF_CHILD0 + 0x34) - (-420.0f)) < 1e-4f);
    assert(g_region[OFF_CHILD0 + 0x58] == 0x12);
    assert(fabsf(read_f32(g_region, OFF_CHILD1 + 0x34) - 25.0f) < 1e-4f);
    assert(g_region[OFF_CHILD1 + 0x58] == 0x14);
    /* Roundtrip back to 16:9. */
    g_on_pause = NULL;
    assert(runtime_layouts_live(16.0 / 9.0, tsv) == 1);
    assert(g_pause_calls == 2 && g_resume_calls == 2 && atomic_load(&g_paused) == 0);
    assert(memcmp(g_region + OFF_WORD0, g_w0_own, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_own, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 1.0f) < 1e-5f);
    assert(fabsf(read_f32(g_region, OFF_CHILD0 + 0x34) - (-360.0f)) < 1e-4f);
    assert(fabsf(read_f32(g_region, OFF_CHILD1 + 0x34) - 10.0f) < 1e-4f);

    /* 2. Freeze failure -> clean abort with zero writes. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 1; g_on_pause = NULL;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 0 && atomic_load(&g_paused) == 0);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert_still_own();

    /* 3. TOCTOU: archive header mutated between scan and pause -> zero writes, clean resume. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 0; g_on_pause = on_pause_corrupt_header;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 1 && atomic_load(&g_paused) == 0);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert_still_own();

    /* 4. TOCTOU: archive word mutated between scan and pause -> zero writes to any other word or pane. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 0; g_on_pause = on_pause_corrupt_word1;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 1 && atomic_load(&g_paused) == 0);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert(memcmp(g_region + OFF_WORD0, g_w0_own, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 1.0f) < 1e-5f);
    assert(g_region[OFF_ROOT1 + 0x58] == 0x01);

    /* 5. TOCTOU: pane float becomes NaN before commit -> zero writes to archive or any pane. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 0; g_on_pause = on_pause_nan_pane;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 1 && atomic_load(&g_paused) == 0);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert(memcmp(g_region + OFF_WORD0, g_w0_own, 4) == 0);
    assert(memcmp(g_region + OFF_WORD1, g_w1_own, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 1.0f) < 1e-5f);
    assert(g_region[OFF_ROOT1 + 0x58] == 0x01);
    assert(fabsf(read_f32(g_region, OFF_CHILD0 + 0x34) - (-360.0f)) < 1e-4f);
    assert(g_region[OFF_CHILD0 + 0x58] == 0x02);

    /* 6. TOCTOU: secondary RootPane page unmapped before pause -> no crash, live root still committed cleanly. */
    reset_guest(1);
    g_pause_calls = g_resume_calls = 0; g_pause_should_fail = 0; g_on_pause = on_pause_unmap_root2;
    atomic_store(&g_paused, 0);
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 1);
    assert(g_pause_calls == 1 && g_resume_calls == 1 && atomic_load(&g_paused) == 0);
    assert(memcmp(g_region + OFF_WORD0, g_w0_tall, 4) == 0);
    assert(fabsf(read_f32(g_region, OFF_ROOT1 + 0x4c) - 0.9f) < 1e-5f);
    assert(mprotect(g_region + 0x8000, 0x4000, PROT_READ | PROT_WRITE) == 0);
    /* Return back to 16:9 before subsequent tests. */
    g_on_pause = NULL;
    assert(runtime_layouts_live(16.0 / 9.0, tsv) == 1);

    /* 7. RootPane scan overflow (> LL_ROOTS matches) -> abort in Phase 1 before pausing, zero writes. */
    reset_guest(0);
    g_extra_len = 0x10000;
    g_extra_region = mmap(NULL, g_extra_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(g_extra_region != MAP_FAILED);
    memset(g_extra_region, 0, g_extra_len);
    for (int i = 0; i < LL_ROOTS + 2; i++) memcpy(g_extra_region + (size_t)i * 16, "RootPane", 9);
    g_pause_calls = g_resume_calls = g_write_calls = 0; g_pause_should_fail = 0; g_on_pause = NULL;
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 0 && g_resume_calls == 0 && g_write_calls == 0);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert_still_own();
    munmap(g_extra_region, g_extra_len); g_extra_region = NULL; g_extra_len = 0;

    /* 8. Partial pane write failure (flags write fails after field write) with successful rollback -> restored & not poisoned. */
    reset_guest(0);
    g_pause_calls = g_resume_calls = g_write_calls = 0; g_fail_write_at1 = 4; g_fail_write_at2 = 0;
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 1);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    assert_still_own();
    g_fail_write_at1 = 0; g_write_calls = 0;
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 1);
    assert(fabs(runtime_layout_aspect() - UI_LAYOUT_TALL) < 1e-6);
    assert(runtime_layouts_live(16.0 / 9.0, tsv) == 1);

    /* 9. Partial write failure + rollback failure -> permanently disables live switching (no double-scaling on retry). */
    reset_guest(0);
    g_pause_calls = g_resume_calls = g_write_calls = 0; g_fail_write_at1 = 4; g_fail_write_at2 = 5;
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(g_pause_calls == 1 && g_resume_calls == 1);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 1e-6);
    /* Retry after poisoned: must fail immediately with zero pauses and zero writes. */
    g_pause_calls = g_resume_calls = g_write_calls = 0; g_fail_write_at1 = g_fail_write_at2 = 0;
    assert(runtime_layouts_live(UI_LAYOUT_TALL, tsv) == 0);
    assert(runtime_layouts_live(16.0 / 9.0, tsv) == 0);
    assert(g_pause_calls == 0 && g_resume_calls == 0 && g_write_calls == 0);

    puts("layouts live safe-point ok");
#endif
    munmap(g_region, g_region_len);
    return 0;
}
'''

SETTINGS_LAYOUTS_PROBE = r'''
#import <Foundation/Foundation.h>
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define TOTK_GAME_DIR "v143"

static int settingsWindowRes = 0;
static _Atomic uint64_t presentedFrames = 1;
static float g_wanted_ratio = 16.0f / 9.0f;
static double g_active_aspect = 16.0 / 9.0;
static pthread_mutex_t g_mock_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_call_count = 0;
static double g_calls[16];
static int g_next_result[16];
static int g_block_on_call = -1;
static dispatch_semaphore_t g_entered;
static dispatch_semaphore_t g_release;
static dispatch_semaphore_t g_settled;
static _Atomic int g_footer_notes = 0;

static float runtime_aspect_ratio(void) { return g_wanted_ratio; }
static NSString *settings_text(const char *zh, const char *en) { (void)zh; return [NSString stringWithUTF8String:en]; }
static void settings_footer_note(NSString *text, BOOL bad) {
    (void)text; (void)bad;
    atomic_fetch_add(&g_footer_notes, 1);
}

#include "settings_layouts.h"

double runtime_layout_aspect(void) {
    pthread_mutex_lock(&g_mock_lock);
    double a = g_active_aspect;
    pthread_mutex_unlock(&g_mock_lock);
    return a;
}

int runtime_layouts_live(double shape, const char *path) {
    (void)path;
    pthread_mutex_lock(&g_mock_lock);
    int idx = g_call_count++;
    if (idx < 16) g_calls[idx] = shape;
    int block = (idx == g_block_on_call);
    int res = idx < 16 ? g_next_result[idx] : 1;
    pthread_mutex_unlock(&g_mock_lock);

    if (block) {
        dispatch_semaphore_signal(g_entered);
        dispatch_semaphore_wait(g_release, DISPATCH_TIME_FOREVER);
    }

    pthread_mutex_lock(&g_mock_lock);
    if (res) g_active_aspect = shape;
    pthread_mutex_unlock(&g_mock_lock);
    dispatch_semaphore_signal(g_settled);
    return res;
}

static void wait_idle(void) {
    for (int i = 0; i < 500; i++) {
        pthread_mutex_lock(&layouts_state.lock);
        int active = layouts_state.active;
        pthread_mutex_unlock(&layouts_state.lock);
        if (!active) return;
        usleep(1000);
    }
    assert(!"worker did not settle");
}

static void drain_main_queue(void) {
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
}

static void reset_calls(void) {
    pthread_mutex_lock(&g_mock_lock);
    g_call_count = 0;
    for (int i = 0; i < 16; i++) { g_calls[i] = 0; g_next_result[i] = 1; }
    g_block_on_call = -1;
    pthread_mutex_unlock(&g_mock_lock);
    atomic_store(&g_footer_notes, 0);
}

int main(void) {
    g_entered = dispatch_semaphore_create(0);
    g_release = dispatch_semaphore_create(0);
    g_settled = dispatch_semaphore_create(0);

    /* 1. Rapid toggle-back: 16:9 -> 16:10 -> 16:9 while pass 1 (16:10) is still running.
          Old code hit early-return against stale active 16:9 and dropped the second request. */
    reset_calls();
    g_active_aspect = 16.0 / 9.0;
    g_block_on_call = 0;
    g_wanted_ratio = 1.6f;
    layouts_follow();
    dispatch_semaphore_wait(g_entered, DISPATCH_TIME_FOREVER);
    /* Active layout is STILL 16:9 while pass 1 runs; toggle back to 16:9 now. */
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 0.01);
    g_wanted_ratio = 16.0f / 9.0f;
    layouts_follow();
    dispatch_semaphore_signal(g_release);
    wait_idle();
    drain_main_queue();
    assert(g_call_count == 2);
    assert(fabs(g_calls[0] - UI_LAYOUT_TALL) < 0.01);
    assert(fabs(g_calls[1] - 16.0 / 9.0) < 0.01);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 0.01);
    assert(atomic_load(&g_footer_notes) == 0);

    /* 2. Rapid triple toggle: 16:9 -> 16:10 -> 16:9 -> 16:10 while pass 1 (16:10) is running.
          Worker converges in 1 pass without redundant work. */
    reset_calls();
    g_active_aspect = 16.0 / 9.0;
    g_block_on_call = 0;
    g_wanted_ratio = 1.6f;
    layouts_follow();
    dispatch_semaphore_wait(g_entered, DISPATCH_TIME_FOREVER);
    g_wanted_ratio = 16.0f / 9.0f;
    layouts_follow();
    g_wanted_ratio = 1.6f;
    layouts_follow();
    dispatch_semaphore_signal(g_release);
    wait_idle();
    drain_main_queue();
    assert(g_call_count == 1);
    assert(fabs(g_calls[0] - UI_LAYOUT_TALL) < 0.01);
    assert(fabs(runtime_layout_aspect() - UI_LAYOUT_TALL) < 0.01);
    assert(atomic_load(&g_footer_notes) == 0);

    /* 3. Superseded failure: pass 1 (16:10, notify=1) fails while toggle-back (16:9) is queued.
          Must NOT show a stale restart warning, and must converge to 16:9. */
    reset_calls();
    g_active_aspect = 16.0 / 9.0;
    g_block_on_call = 0;
    g_next_result[0] = 0;
    g_next_result[1] = 1;
    g_wanted_ratio = 1.6f;
    layouts_follow();
    dispatch_semaphore_wait(g_entered, DISPATCH_TIME_FOREVER);
    g_wanted_ratio = 16.0f / 9.0f;
    layouts_follow();
    dispatch_semaphore_signal(g_release);
    wait_idle();
    drain_main_queue();
    assert(g_call_count == 2);
    assert(fabs(runtime_layout_aspect() - 16.0 / 9.0) < 0.01);
    assert(atomic_load(&g_footer_notes) == 0);

    /* 4. Latest explicit request fails -> restart footer note shown once; auto failure -> no note. */
    reset_calls();
    g_active_aspect = 16.0 / 9.0;
    g_next_result[0] = 0;
    g_wanted_ratio = 1.6f;
    layouts_follow();
    wait_idle();
    drain_main_queue();
    assert(g_call_count == 1);
    assert(atomic_load(&g_footer_notes) == 1);

    reset_calls();
    g_active_aspect = 16.0 / 9.0;
    g_next_result[0] = 0;
    g_wanted_ratio = 1.6f;
    layouts_follow_auto();
    wait_idle();
    drain_main_queue();
    assert(g_call_count == 1);
    assert(atomic_load(&g_footer_notes) == 0);

    /* 5. Explicit TOTK_ROMFS_PATCHES / TOTK_LAYOUT_ASPECT overrides disable live layouts unless TOTK_LAYOUT_AUTO=1. */
    unsetenv("TOTK_LAYOUT_AUTO"); unsetenv("TOTK_ROMFS_PATCHES"); unsetenv("TOTK_LAYOUT_ASPECT");
    assert(layouts_available() == YES);
    setenv("TOTK_ROMFS_PATCHES", "0", 1);
    assert(layouts_available() == NO);
    setenv("TOTK_LAYOUT_AUTO", "0", 1);
    assert(layouts_available() == NO);
    setenv("TOTK_LAYOUT_AUTO", "1", 1);
    assert(layouts_available() == YES);
    setenv("TOTK_LAYOUT_ASPECT", "1.6", 1);
    assert(layouts_available() == YES);
    unsetenv("TOTK_LAYOUT_AUTO");
    assert(layouts_available() == NO);
    unsetenv("TOTK_ROMFS_PATCHES");
    assert(layouts_available() == NO);
    unsetenv("TOTK_LAYOUT_ASPECT");
    assert(layouts_available() == YES);

    puts("settings layouts coalescing ok");
    return 0;
}
'''


def bflyt(panes):
    """[(depth, name, y, scale y, height)] as a BFLYT with the fields live_layouts.py reads."""
    body, count, depth = b'', 0, 0
    def section(magic, data=b''):
        nonlocal body, count
        body += magic + struct.pack('<I', 8 + len(data)) + data; count += 1
    for d, name, y, sy, h in panes:
        while depth < d: section(b'pas1'); depth += 1
        while depth > d: section(b'pae1'); depth -= 1
        data = bytearray(0x54 - 8 + 8); data[4:4 + len(name)] = name.encode()
        for field, value in (('y', y), ('sy', sy), ('h', h)): struct.pack_into('<f', data, live.tall.FIELD[field] - 8, value)
        section(b'pan1', bytes(data))
    while depth: section(b'pae1'); depth -= 1
    head = bytearray(0x14); head[0:4] = b'FLYT'; struct.pack_into('<H', head, 6, 0x14); struct.pack_into('<H', head, 0x10, count)
    return bytes(head) + body


@unittest.skipIf(_BUILD_IMPORT_ERROR is not None, f'needs the build\'s Python: {_BUILD_IMPORT_ERROR}')
class LiveLayouts(unittest.TestCase):
    def test_lines(self):
        def archive(k, corner):
            files = {'AppMap_00': [(0, 'RootPane', 0, k, 1080)] + [(1, f'N_Cut_0{i}', 0, 1, 60) for i in range(4)],
                     'PaBar_00': [(0, 'RootPane', 0, 1, 40), (1, 'N_Pattern_00', corner, 1, 40), (1, 'N_Other_00', 0, 1, 40)]}
            data, members = b'SARC' + bytes(60), {}
            for name, panes in files.items():
                blob = bflyt(panes); members[f'blyt/{name}.bflyt'] = (len(data), len(data) + len(blob)); data += blob
            return data, members
        (own, members), (new, _) = archive(1, 0), archive(0.9, 60)
        with mock.patch.object(live.m, 'sarc_members', lambda blarc: members), mock.patch.object(live.tall, 'LIST_EXTENSION', []), \
             mock.patch.object(live.tall, 'edits', lambda k: [('PaBar_00', 'N_Pattern_00', 'y', 0.0, 60.0)]):
            rows = [line.split('\t') for line in live.lines(own, new, 0.9)]
        self.assertEqual(rows[0], ['S', own[:64].hex()])
        words = {int(r[1]): (r[2], r[3]) for r in rows if r[0] == 'A'}
        self.assertEqual(len(words), 2)
        patched = bytearray(own)
        for at, (old, to) in words.items(): self.assertEqual(patched[at:at + 4].hex(), old); patched[at:at + 4] = bytes.fromhex(to)
        self.assertEqual(bytes(patched), new, 'the words make one archive from the other')
        screens = [r for r in rows if r[0] == 'L']
        self.assertEqual([r[1] for r in screens], ['AppMap_00'], 'a part is no screen')
        self.assertAlmostEqual(float(screens[0][3]), 0.9, 6)
        edits = [r for r in rows if r[0] == 'E']
        self.assertEqual(edits[0], ['E', '*', 'N_Pattern_00', 'y', '0.0', '60.0', 'N_Pattern_00', 'N_Other_00'])
        self.assertEqual([(r[2], r[3], float(r[4]), float(r[5])) for r in edits[1:]], [(f'N_Cut_0{i}', 'Y', -360.0, -420.0) for i in range(4)])

    def test_other_archive_paths_filters_by_platform(self):
        files = {
            'UI/LayoutArchive/Boot.Product.140.Nin_NX_NVN.blarc.zs': {},
            'UI/LayoutArchive/Boot.Product.140.Nin_Ounce_NVN2.blarc.zs': {},
            'UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc.zs': {},
            'UI/LayoutArchive/Common.Product.140.Nin_Ounce_NVN2.blarc.zs': {},
            'UI/LayoutArchive/Title.Product.140.Nin_NX_NVN.blarc.zs': {},
            'UI/LayoutArchive/Title.Product.140.Nin_Ounce_NVN2.blarc.zs': {},
        }
        self.assertEqual(live.other_archive_paths(files, 'v143'), [
            'UI/LayoutArchive/Boot.Product.140.Nin_NX_NVN.blarc.zs',
            'UI/LayoutArchive/Title.Product.140.Nin_NX_NVN.blarc.zs',
        ])
        self.assertEqual(live.other_archive_paths(files, 'tk2'), [
            'UI/LayoutArchive/Boot.Product.140.Nin_Ounce_NVN2.blarc.zs',
            'UI/LayoutArchive/Title.Product.140.Nin_Ounce_NVN2.blarc.zs',
        ])


class InTheApp(unittest.TestCase):
    @unittest.skipIf(_BUILD_IMPORT_ERROR is not None, f'needs the build\'s Python: {_BUILD_IMPORT_ERROR}')
    def test_an_update_makes_the_layouts_an_app_lacks(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(update_runtime, 'run') as run, \
             mock.patch.object(update_runtime, 'say'), mock.patch.object(update_runtime, 'check_work_romfs') as check, \
             mock.patch.object(update_runtime.build_app, 'adopt_game_data') as adopt:
            tree, res = Path(tmp) / 'tree', Path(tmp) / 'res'
            made = update_runtime.prepare_tall_layouts(tree, tree, res, 'v143', tree, {}, 'an app')
            self.assertEqual(made, tree / 'extracted/v143/romfs-patches-16x10')
            self.assertEqual([c.args[0][1] for c in run.call_args_list],
                             ['scripts/make_romfs_patches.py', 'scripts/make_romfs_patches.py', 'scripts/live_layouts.py'])
            self.assertEqual(adopt.call_args.args[1], 'an app', 'a work folder without the RomFS takes the app\'s')
            run.reset_mock()
            check.side_effect = update_runtime.BuildError('another RomFS')
            self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, 'v143', tree, {}, 'an app'), 'the app stays as it is')
            check.side_effect = None
            for version in ('v121', 'bw2'):
                self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, version, tree, {}, 'an app'), f'{version} has no 16:10 layouts')
            for version in ('v143', 'tk2'):
                run.reset_mock()
                adopt.reset_mock()
                made = update_runtime.prepare_tall_layouts(tree, tree, res, version, tree, {}, 'an app')
                self.assertEqual(made, tree / f'extracted/{version}/romfs-patches-16x10')
                self.assertEqual([c.args[0][1] for c in run.call_args_list],
                                 ['scripts/make_romfs_patches.py', 'scripts/make_romfs_patches.py', 'scripts/live_layouts.py'])
                self.assertTrue(all(c.args[0][-2:] == ['--version', version] for c in run.call_args_list))
                if version == 'v143':
                    adopt.assert_called_once()
                else:
                    adopt.assert_not_called()
                run.reset_mock()
                folder = res / f'extracted/{version}/romfs-patches-16x10'; folder.mkdir(parents=True, exist_ok=True); (folder / 'live.tsv').write_text('')
                self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, version, tree, {}, 'an app'), 'the app has them')
                run.assert_not_called()

    @unittest.skipIf(_BUILD_IMPORT_ERROR is not None, f'needs the build\'s Python: {_BUILD_IMPORT_ERROR}')
    def test_build_app_includes_tk2_tall_layouts(self):
        self.assertEqual(build_app.TALL_LAYOUT_VERSIONS, ('v143', 'tk2'))
        source = (ROOT / 'build_app.py').read_text()
        self.assertIn('if v in TALL_LAYOUT_VERSIONS and not device_app:', source)
        self.assertIn('for i, (script, arguments) in enumerate(tall_layout_steps(tree, v)):', source)

    def test_game_totk2_guards_enabled(self):
        self.assertIn('#if (defined(TOTK_GAME_V143) || defined(GAME_TOTK2)) && !TARGET_OS_IPHONE',
                      (ROOT / 'games/totk/runtime/layouts_live.h').read_text())
        self.assertIn('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)',
                      (ROOT / 'games/totk/app/launcher.m').read_text())
        self.assertIn('if (ui_layout_auto_active(getenv("TOTK_LAYOUT_AUTO")))',
                      (ROOT / 'games/totk/app/launcher.m').read_text())
        self.assertIn('#if (defined(TOTK_GAME_V143) || defined(GAME_TOTK2)) && TARGET_OS_OSX',
                      (ROOT / 'games/totk/runtime/settings_game.h').read_text())
        self.assertIn('#if (defined(TOTK_GAME_V143) || defined(GAME_TOTK2)) && TARGET_OS_OSX',
                      (ROOT / 'games/totk/runtime/frontend.m').read_text())
        self.assertIn('#if (!defined(GAME_BOTW) && !defined(GAME_NS2) && !defined(GAME_OOT)) || defined(GAME_TOTK2)',
                      (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text())

    @unittest.skipIf(_BUILD_IMPORT_ERROR is not None, f'needs the build\'s Python: {_BUILD_IMPORT_ERROR}')
    def test_the_runtime_reads_the_folder_the_build_makes(self):
        header = (ROOT / 'games/totk/runtime/ui_layouts.h').read_text()
        self.assertIn(f'#define UI_LAYOUT_TALL_FOLDER "{build_app.TALL_LAYOUTS}"', header)

    def test_auto_aspect_and_fullscreen_follow_live_layouts(self):
        """Auto aspect ratio (PR #2696) and full screen (native or around the notch) trigger live 16:10 layout updates."""
        settings = (ROOT / 'games/totk/runtime/settings_game.h').read_text()
        front = (ROOT / 'games/totk/runtime/frontend.m').read_text()
        layouts = (ROOT / 'games/totk/runtime/settings_layouts.h').read_text()
        auto_pick = settings[settings.index('if(v==SETTINGS_ASPECT_AUTO)'):settings.index('if(v==SETTINGS_ASPECT_AUTO)') + 260]
        self.assertIn('layouts_follow();', auto_pick)
        restore = settings[settings.index('if(settingsPendingAuto'):settings.index('if(settingsPendingAuto') + 260]
        self.assertIn('layouts_follow_auto();', restore)
        for marker in ('static void boot_overlay_hide(void){', 'static void front_sync_drawable(void){',
                       'static void panel_changed(void){', '-(void)windowDidEnterFullScreen:',
                       '-(void)windowDidExitFullScreen:'):
            idx = front.index(marker)
            self.assertIn('layouts_follow_auto();', front[idx:idx + 800], marker)
        self.assertIn('atomic_load(&presentedFrames)', layouts)
        self.assertIn('__attribute__((weak_import))', layouts)


@unittest.skipUnless(sys.platform == 'darwin', 'Mach/GCD runtime tests require macOS')
class LiveLayoutsSafetyAndCoalescing(unittest.TestCase):
    def test_safe_point_reverify_and_toctou_abort(self):
        compiler = shutil.which('clang') or shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        runtime_dir = ROOT / 'games/totk/runtime'
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'probe.c'
            tsv = Path(tmp) / 'live.tsv'
            exe = Path(tmp) / 'probe'
            src.write_text(LAYOUTS_LIVE_PROBE)
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-I', str(runtime_dir), str(src), '-o', str(exe)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe), str(tsv)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('layouts live safe-point ok', run.stdout)

            exe_tk2 = Path(tmp) / 'probe_tk2'
            build_tk2 = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                 '-I', str(runtime_dir), str(src), '-o', str(exe_tk2)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(build_tk2.returncode, 0, build_tk2.stdout + build_tk2.stderr)
            run_tk2 = subprocess.run([str(exe_tk2), str(tsv)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run_tk2.returncode, 0, run_tk2.stdout + run_tk2.stderr)
            self.assertIn('layouts live safe-point ok', run_tk2.stdout)

            exe_freeze = Path(tmp) / 'probe_freeze'
            gfx_inc = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'
            build_freeze = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-DPROBE_SEALED_FREEZE_GATE=1',
                 '-I', str(runtime_dir), '-I', str(gfx_inc), str(src), str(runtime_dir / 'threads.c'),
                 '-o', str(exe_freeze)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(build_freeze.returncode, 0, build_freeze.stdout + build_freeze.stderr)
            run_freeze = subprocess.run([str(exe_freeze), str(tsv)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run_freeze.returncode, 0, run_freeze.stdout + run_freeze.stderr)
            self.assertIn('sealed freeze gate ok', run_freeze.stdout)

    def test_rapid_aspect_toggle_coalescing(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        runtime_dir = ROOT / 'games/totk/runtime'
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / 'extracted/v143/romfs-patches-16x10/manifest.tsv'
            manifest.parent.mkdir(parents=True)
            manifest.write_text('')
            src = Path(tmp) / 'settings_probe.m'
            exe = Path(tmp) / 'settings_probe'
            src.write_text(SETTINGS_LAYOUTS_PROBE)
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                 '-I', str(runtime_dir), str(src), '-framework', 'Foundation', '-o', str(exe)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], cwd=tmp, capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('settings layouts coalescing ok', run.stdout)


if __name__ == '__main__': unittest.main()
