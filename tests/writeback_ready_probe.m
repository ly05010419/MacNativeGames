/* The test driver inserts production wb_ready_nolock_on, wb_list_ready and wb_write_list, and wb_stage_stale_locked,
   here (nvn_mtl.m). A ready list (every rendering copied to its stage by a completed submission) is written back
   without the replay section and without the GPU wait; every other list takes the section, as before. A copy, clear or
   storage write after a stage copy makes the stage stale, so that texture is read back again. No Metal or game data
   needed: the replay section, the body and the timeline are stand-ins that record what wb_write_list asked of them. */
#include "nvn_impl.h"
#include "nvn_obj.h"
#include "totk_timeline.h"
#include "nvn_hmap.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef MLOG
#define MLOG(...) ((void)0)

typedef struct { BOTW_WB_ENT_FIELDS } wb_ent;
static uint64_t g_done;
static _Atomic int g_wb_ready_nolock = -1;
static int enters, leaves, bodies, body_ready = -1, steps4, last_blit = -1;

/* weak, as nvn_mtl.m declares them (hle_nvn.c defines them in the game) */
void nvn_replay_enter(void) __attribute__((weak));
void nvn_replay_leave(void) __attribute__((weak));
void nvn_replay_enter(void) { enters++; }
void nvn_replay_leave(void) { leaves++; }
int totk_tl_on(void) { return 1; }
void totk_tl(int kind, uint64_t a, uint64_t b) {
    if (kind == TL_WB_STEP && a == 4) steps4++;
    if (kind == TL_WB_OUT) last_blit = (int)b;
}
static void wb_write_list_body(wb_ent **list, int nl, int force, int ready) {
    (void)list; (void)nl; (void)force;
    assert(ready ? enters == leaves : enters == leaves + 1);   /* a ready list runs outside the section, any other inside */
    bodies++; body_ready = ready;
}

/* PRODUCTION_READY */

static nvn_hmap g_wb = {.klen = 8};
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
static int g_late_cancel_calls;
static uint64_t g_late_cancel_last;
void botw_late_cancel_serial(uint64_t serial) { g_late_cancel_calls++; g_late_cancel_last = serial; }
#endif
/* PRODUCTION_STALE */

static int stage_token;
static void run(wb_ent **list, int nl, int expect_ready) {
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(list, nl, 0);
    assert(bodies == 1 && body_ready == expect_ready);
    assert(enters == (expect_ready ? 0 : 1) && leaves == enters);
    assert(steps4 == (expect_ready ? 1 : 0));
}

int main(void) {
    void *stage = &stage_token;
    g_done = 20;
    wb_ent staged = {.fence=12, .stage=stage, .stage_fence=12}, staged2 = {.fence=15, .stage=stage, .stage_fence=15};
    wb_ent *both[] = {&staged, &staged2};
    run(both, 2, 1);                       /* every rendering in a completed stage: no section */

    wb_ent plain = {.fence=12};            /* too large to stage, or never staged: needs the read-back blit */
    wb_ent *mixed[] = {&staged, &plain};
    run(mixed, 2, 0);

    wb_ent pending = {.fence=21, .stage=stage, .stage_fence=21};   /* its submission has not completed */
    wb_ent *late[] = {&staged, &pending};
    run(late, 2, 0);

    wb_ent stale = {.fence=18, .stage=stage, .stage_fence=12};     /* rendered again after the copy: the stage is old */
    wb_ent *again[] = {&stale};
    run(again, 1, 0);

    setenv("TOTK_WB_READY_NOLOCK", "0", 1);   /* the switch restores the section for every list */
    atomic_store(&g_wb_ready_nolock, -1);
    run(both, 2, 0);
    unsetenv("TOTK_WB_READY_NOLOCK");
    atomic_store(&g_wb_ready_nolock, -1);
    run(both, 2, 1);
    /* Stale stages: a later copy, clear or storage write into a staged texture (gpu_written) */
    wb_ent cur = {.fence=12, .stage=stage, .stage_fence=12};        /* staged by a finished command buffer */
    wb_ent again2 = {.fence=22, .stage=stage, .stage_fence=12};     /* rendered again in the one being encoded */
    wb_ent never = {.fence=12};                                     /* not staged */
    uint64_t k1 = 1, k2 = 2, k3 = 3;
    nvn_hm_put(&g_wb, &k1, &cur); nvn_hm_put(&g_wb, &k2, &again2); nvn_hm_put(&g_wb, &k3, &never);
    wb_stage_stale_locked(1); assert(cur.stage_fence == 0 && !WB_STAGED(&cur));   /* the stage is older than the texture */
    wb_stage_stale_locked(2); assert(again2.stage_fence == 12);                    /* its copy at the end of this command buffer covers the write */
    wb_stage_stale_locked(3); assert(never.stage_fence == 0 && !never.stage);
    wb_stage_stale_locked(4);                                                       /* no record */
    assert(atomic_load(&g_wb_stage_stale) == 1);
    wb_ent *was_ready[] = {&cur};
    run(was_ready, 1, 0);                                                           /* read back, inside the section */
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    /* R1 #3: wb_stage_stale_locked must not early-return when !WB_STAGED(e) if late_fence or late_pending is set:
       it clears late_fence/late_pending/late_inv_ok, increments g_wb_stage_stale, and cancels serial in late queues. */
    wb_ent late_armed_only = {.fence=30, .late_fence=30, .late_pending=30};
    wb_ent late_pend_only = {.fence=31, .late_fence=0, .late_pending=31};
#ifdef GAME_BOTW2
    late_armed_only.late_inv_ok = 1;
    late_pend_only.late_inv_ok = 1;
#endif
    uint64_t k5 = 5, k6 = 6;
    nvn_hm_put(&g_wb, &k5, &late_armed_only); nvn_hm_put(&g_wb, &k6, &late_pend_only);
    uint64_t stale0 = atomic_load(&g_wb_stage_stale);
    g_late_cancel_calls = 0; g_late_cancel_last = 0;
    wb_stage_stale_locked(k5);
    assert(late_armed_only.late_fence == 0 && late_armed_only.late_pending == 0 && !WB_LATE_INV_OK(&late_armed_only));
    assert(g_late_cancel_calls == 1 && g_late_cancel_last == k5 && atomic_load(&g_wb_stage_stale) == stale0 + 1);
    wb_stage_stale_locked(k6);
    assert(late_pend_only.late_fence == 0 && late_pend_only.late_pending == 0 && !WB_LATE_INV_OK(&late_pend_only));
    assert(g_late_cancel_calls == 2 && g_late_cancel_last == k6 && atomic_load(&g_wb_stage_stale) == stale0 + 2);
    wb_ent *was_late_armed[] = {&late_armed_only};
    wb_ent *was_late_pend[] = {&late_pend_only};
    run(was_late_armed, 1, 0);
    run(was_late_pend, 1, 0);
#endif
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
    /* Late-slot targets (ser=11476 512x512 RGBA8): botw_late_note pre-reserves Metal buffer, edge snapshot, and job slot
       so late_pending == fence cannot fail in botw_late_commit and FlushMappedRange (force=0) skips nvn_replay_enter().
       Allocation failure leaves late_pending == 0 (takes replay section). force=1/2 still take the replay section unless
       GAME_BOTW2 learned async-staged (late_inv_ok == 1, force=2 only). */
    wb_ent late_reserved = {.fence=25, .late_pending=25, .late_fence=0};
    wb_ent *late_unarmed[] = {&late_reserved};
    run(late_unarmed, 1, 1);
    assert(last_blit == 0);
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_unarmed, 1, 2);                                               /* force=2 (InvalidateMappedRange) still takes the replay section */
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
    wb_ent late_failed = {.fence=25, .late_pending=0, .late_fence=0};                /* alloc failure in botw_late_note -> synchronous fallback */
    wb_ent *late_fail_list[] = {&late_failed};
    run(late_fail_list, 1, 0);
    assert(last_blit == 1);
    wb_ent late_stale_pend = {.fence=25, .late_pending=20, .late_fence=0};           /* stale late_pending != fence -> synchronous fallback */
    wb_ent *late_sp_list[] = {&late_stale_pend};
    run(late_sp_list, 1, 0);
    assert(last_blit == 1);
    wb_ent late_ok = {.fence=25, .late_pending=25, .late_fence=25};
    wb_ent *late_only[] = {&late_ok};
    run(late_only, 1, 1);
    assert(last_blit == 0);
    wb_ent *late_and_staged[] = {&late_ok, &staged};
    run(late_and_staged, 2, 1);
    assert(last_blit == 0);
    wb_ent late_stale = {.fence=25, .late_fence=20};
    wb_ent *late_bad[] = {&late_stale};
    run(late_bad, 1, 0);
    assert(last_blit == 1);
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_only, 1, 1);                                                 /* force=1 (eager) still takes the replay section */
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_only, 1, 2);                                                 /* force=2 (InvalidateMappedRange) still takes the replay section */
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
#ifdef GAME_BOTW2
    /* GAME_BOTW2 learned recurring small staged target: late_inv_ok == 1 hands off force=2 (InvalidateMappedRange) without
       taking the replay section, while force=1 (eager), stale fences, and mixed non-ready lists still take it. */
    wb_ent late_inv = {.fence=25, .late_pending=25, .late_fence=0, .late_inv_ok=1};
    wb_ent *late_inv_only[] = {&late_inv};
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_inv_only, 1, 2);
    assert(bodies == 1 && body_ready == 1 && enters == 0 && leaves == 0 && steps4 == 1 && last_blit == 0);
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_inv_only, 1, 1);                                             /* force=1 (eager) always waits strictly */
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
    wb_ent *late_inv_and_staged[] = {&late_inv, &staged};
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_inv_and_staged, 2, 2);
    assert(bodies == 1 && body_ready == 1 && enters == 0 && leaves == 0 && last_blit == 0);
    wb_ent *late_inv_and_plain[] = {&late_inv, &plain};
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_inv_and_plain, 2, 2);
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
    wb_ent late_inv_stale = {.fence=25, .late_pending=20, .late_fence=0, .late_inv_ok=1};
    wb_ent *late_inv_stale_l[] = {&late_inv_stale};
    enters = leaves = bodies = steps4 = 0; body_ready = -1; last_blit = -1;
    wb_write_list(late_inv_stale_l, 1, 2);
    assert(bodies == 1 && body_ready == 0 && enters == 1 && leaves == 1 && last_blit == 1);
#endif
#endif
    puts("ready write-back lists skip the replay section; others and the switch keep it; stale stages are read back");
    return 0;
}
