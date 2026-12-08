/* Gohma (Inside the Deku Tree's boss): the whole fight held at 60 fps (#2434; user 2026-12-08: "改成 打boss 自动锁帧60吧
   这样最简单", "只是这个boss", "开始 打boss就锁帧 打完 就不锁 这是要求"). This is a workaround, not the root fix: the
   step-dependent condition in her AI is not found yet (issues_lessons.md #2434).

   Data: above about 62 fps she stays on the ceiling or on the wall for good (user's run gohma-2434: a pinned step of 7.5,
   12 and 14.5 ms stuck; 16 and 16.667 ms brought her down). Holding only her climb action at 60 (run gohma-hold60) was
   not enough: the climb ended after 166 updates and she then stayed on the wall in another state, which a 16.667 ms step
   freed at once. NX2navi (Windows) has the same bug open (#304, #311).

   Identity: her AI holds an ExecuteDungeonBossGohmaClimbProc action for as long as she exists. Its factory
   (main+0xfc6e10, the only code that references its vtable main+0x49931a0) stores that vtable into the new 0x28-byte
   object at main+0xfc6e48; its destructor is the shared node destructor main+0xc13cd0 (vtable entry 2; entry 3, the
   deleting one, calls it), entered while the object still holds its own vtable. A veneer at each counts: +1 when one is
   made, -1 when one with that vtable goes (oot_gohma_veneer.h). The pacing asks oot_gohma_hold_fps each frame
   (runtime_cutscene_fps, ns2_codec.c): while the count is above zero, 60. Only when the game would run above 60 (lock
   off or above 60, interpolation off or uncapped); a lock at 60 or below is left alone.
   Mac only (not the iPhone export). OOT_GOHMA_HOLD=0 turns it off (an A/B switch). */
#pragma once
#include "runtime.h"
#include "oot_stub_area.h"
#include "oot_gohma_veneer.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_mfx_mode.h"   /* MFX_OFF, MFX_MAX, mfx_requested */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { OOT_GOHMA_CELL = 3072, OOT_GOHMA_STUB = 0x5000 };   /* data page cell; stub area offset (VR ends below 0x1000, model swap at 0x6000) */
static const uint64_t OOT_GOHMA_VTABLE = 0x49931a0, OOT_GOHMA_MADE_SITE = 0xfc6e48, OOT_GOHMA_GONE_SITE = 0xc13cd0;
/* The factory's last words (adrp/add x8 = the vtable, str x8, [x0], ldp) and the destructor's first four. */
static const uint32_t OOT_GOHMA_MADE_CONTEXT[4] = { 0xb001ce68, 0x91068108, 0xf9000008, 0xa8c17bfd };
static const uint32_t OOT_GOHMA_GONE_CONTEXT[4] = { 0xd503237f, 0xa9be7bfd, 0xf9000bf3, 0x910003fd };
static _Atomic int32_t *oot_gohma_count;

static int oot_gohma_free(const Module *m, uint64_t at, uint64_t n) {
    for (uint64_t k = at; k < at + n; k++) if (m->base[k]) return 0;
    return 1;
}
static void oot_gohma_install(Module *m) {
    const char *e = getenv("OOT_GOHMA_HOLD");
    if (oot_pad_in_text()) return;
    if (e && *e == '0') { fprintf(stderr, "[oot] Gohma: no 60 fps hold (OOT_GOHMA_HOLD=0)\n"); return; }
    const uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, made = oot_pad_begin(m) + OOT_GOHMA_STUB, gone = made + 32;
    uint32_t mv[OOT_GOHMA_MADE_WORDS], gv[OOT_GOHMA_GONE_WORDS], mj, gj;
    if (gone + sizeof gv > oot_pad_end(m) || page + OOT_GOHMA_CELL + 4 > m->size || OOT_GOHMA_MADE_SITE + 8 > m->text_end) {
        fprintf(stderr, "[oot] Gohma: no room for the fight counter; no 60 fps hold\n"); return;
    }
    if (memcmp(m->base + OOT_GOHMA_MADE_SITE - 8, OOT_GOHMA_MADE_CONTEXT, sizeof OOT_GOHMA_MADE_CONTEXT) ||
        memcmp(m->base + OOT_GOHMA_GONE_SITE, OOT_GOHMA_GONE_CONTEXT, sizeof OOT_GOHMA_GONE_CONTEXT)) {
        fprintf(stderr, "[oot] Gohma: main+%#llx / main+%#llx differ from update 131072 (a code mod?); no 60 fps hold\n",
                (unsigned long long)OOT_GOHMA_MADE_SITE, (unsigned long long)OOT_GOHMA_GONE_SITE); return;
    }
    if (!oot_gohma_free(m, made, gone + sizeof gv - made) || !oot_gohma_free(m, page + OOT_GOHMA_CELL, 4)) {
        fprintf(stderr, "[oot] Gohma: stub area or data page cell in use; no 60 fps hold\n"); return;
    }
    const char *err = oot_gohma_made(made, OOT_GOHMA_MADE_SITE, OOT_GOHMA_MADE_CONTEXT[2], page, OOT_GOHMA_CELL, mv, &mj);
    if (!err) err = oot_gohma_gone(gone, OOT_GOHMA_GONE_SITE, OOT_GOHMA_GONE_CONTEXT[0], OOT_GOHMA_VTABLE, page, OOT_GOHMA_CELL, gv, &gj);
    if (err) { fprintf(stderr, "[oot] Gohma: %s; no 60 fps hold\n", err); return; }
    memcpy(m->base + made, mv, sizeof mv);
    memcpy(m->base + gone, gv, sizeof gv);
    memcpy(m->base + OOT_GOHMA_MADE_SITE, &mj, 4);
    memcpy(m->base + OOT_GOHMA_GONE_SITE, &gj, 4);
    oot_gohma_count = (_Atomic int32_t *)(void *)(m->base + page + OOT_GOHMA_CELL);
    fprintf(stderr, "[oot] Gohma: her fight counted (made main+%#llx, gone main+%#llx); held at 60 fps while she is there\n",
            (unsigned long long)OOT_GOHMA_MADE_SITE, (unsigned long long)OOT_GOHMA_GONE_SITE);
}

int nvn_fps_lock(void);
/* The pacing, each frame (game thread): 60 while she exists and the game would otherwise run above 60, else 0. */
int oot_gohma_hold_fps(void) {
    static int was, seen;
    if (!oot_gohma_count) return 0;
    const int n = atomic_load_explicit(oot_gohma_count, memory_order_relaxed);
    const int lock = nvn_fps_lock(), m = mfx_requested();
    const int above60 = (lock == 0 || lock > 60) && (m == MFX_OFF || m == MFX_MAX);
    const int hold = n > 0 && above60;
    if (n != seen) { fprintf(stderr, "[oot] Gohma: %s (her climb actions %d)\n", n > seen ? "she is there" : "she is gone", n); seen = n; }
    if (hold != was) { fprintf(stderr, "[oot] Gohma fight: %s\n", hold ? "held at 60 fps" : "back to the set frame rate"); was = hold; }
    return hold ? 60 : 0;
}
