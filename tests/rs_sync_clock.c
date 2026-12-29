/* Drive rs_sync one wake at a time without starting a worker or a GPU. */
#include "nvn_encode_fifo.h"
#include <assert.h>
#include <setjmp.h>

enum { RS_BEGIN, RS_END, TL_RS_JOIN, STEP = 5000000 };
static nvn_encode_fifo g_rs_fifo;
static int g_rs_created = 1, g_rs_active;
static uint64_t g_rs_syncs, g_rs_sync_ns, g_rs_sync_max_ns;
static unsigned wakes, reads, advance_until, rescue_at, warned, joins;
static uint64_t duration, warned_op;
static jmp_buf fatal;

static void rs_publish(void) { nvn_encode_fifo_publish(&g_rs_fifo); }
static void wake(void) {
    wakes++;
    assert(wakes < 13000);
    assert(nvn_encode_fifo_peek(&g_rs_fifo));
    if (wakes <= advance_until) nvn_encode_fifo_consume(&g_rs_fifo);
}
#define __builtin_arm_wfe wake

static uint64_t rs_now(void) {
    reads++;
    /* Simulate B finishing after A loaded consumed but before its timeout decision. */
    if (rescue_at && wakes == rescue_at) {
        nvn_encode_fifo_consume(&g_rs_fifo);
        rescue_at = 0;
    }
    return (wakes + 1ull) * STEP;
}
static int totk_tl_on(void) { return 1; }
static void totk_tl(int event, uint64_t dt, uint64_t count) {
    assert(event == TL_RS_JOIN && count == g_rs_syncs);
    joins++;
    duration = dt;
}
#define MLOG(...) do { (void)at; assert(!warned); warned = wakes; warned_op = op; } while (0)
#define MDIE(...) longjmp(fatal, 1)
#include "rs_sync.inc"

static void prepare(unsigned packets, unsigned progress) {
    nvn_encode_fifo_reset(&g_rs_fifo);
    wakes = reads = warned = rescue_at = 0;
    warned_op = UINT64_MAX;
    advance_until = progress;
    g_rs_syncs = g_rs_sync_ns = g_rs_sync_max_ns = joins = 0;
    for (unsigned i = 0; i < packets; i++)
        assert(nvn_encode_fifo_push(&g_rs_fifo, &(nvn_encode_packet){.op = RS_END}));
}

static void stuck(unsigned progress) {
    prepare(progress + 1, progress);
    if (!setjmp(fatal)) {
        rs_sync();
        assert(0 && "stuck consumer returned");
    }
    /* A changed packet starts timing on the first subsequent unchanged wake. */
    unsigned baseline = progress ? progress + 1 : 0;
    assert(warned == baseline + 400);  /* >= 2 s */
    assert(wakes == baseline + 6001);  /* > 30 s */
    assert(reads == 1 + wakes - progress);
    assert(!joins && !g_rs_syncs);
}

int main(void) {
    prepare(0, 0);
    rs_sync();
    assert(!reads && !wakes && !duration && joins == 1 && g_rs_syncs == 1);

    prepare(4096, 4096);
    rs_sync();
    assert(wakes == 4096 && reads == 2 && !warned);
    assert(joins == 1 && duration == 4096ull * STEP && g_rs_syncs == 1);
    assert(g_rs_sync_ns == duration && g_rs_sync_max_ns == duration);
    rs_sync();
    assert(reads == 2 && joins == 2 && !duration && g_rs_syncs == 2);
    assert(g_rs_sync_ns == 4096ull * STEP && g_rs_sync_max_ns == g_rs_sync_ns);

    stuck(0);
    stuck(32);
    /* Progress after sampling consumed at the 2 s check must not warn or spin again. */
    prepare(1, 0);
    rescue_at = 400;
    rs_sync();
    assert(!warned && wakes == 400 && reads == 402);
    assert(joins == 1 && duration == 400ull * STEP);
    /* Partial progress at the 2 s recheck gives the next packet a fresh budget and reports its op. */
    prepare(2, 0);
    g_rs_fifo.packets[0].op = RS_BEGIN;
    rescue_at = 400;
    if (!setjmp(fatal)) {
        rs_sync();
        assert(0 && "second packet never completed");
    }
    assert(warned == 400 + 1 + 400 && warned_op == RS_END && wakes == 400 + 1 + 6001);
    prepare(1, 0);
    rescue_at = 6001;
    rs_sync();
    assert(warned == 400 && wakes == 6001 && reads == 6003);
    assert(joins == 1 && duration == 6001ull * STEP);
    /* Partial progress at the same recheck must give the next packet a fresh budget. */
    prepare(2, 0);
    rescue_at = 6001;
    if (!setjmp(fatal)) {
        rs_sync();
        assert(0 && "second packet never completed");
    }
    assert(warned == 400 && wakes == 6001 + 1 + 6001);
    return 0;
}
