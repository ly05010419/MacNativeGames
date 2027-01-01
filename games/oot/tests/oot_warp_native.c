/* Native test of runtime/oot_warp.h (driven by tests/test_oot_warp.py): the 瞬移 state machine against a fake main, a
   fake GameData manager and a fake event manager. The chains it hands the hook body are run here by the fake routines
   (matched by address), the way the body would make them on the game's stack. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint8_t *base; uint64_t text_end, size; } Module;
#include "../runtime/oot_warp.h"

static uint8_t *mainmem;
static uint8_t mgr[0x1000], evm[0x200];
static int young = 1, refuse, event_frames;
static char reserved_area[80], reserved_spawn[80], current_area[80] = "KokiriForest_Child";
static int vec_writes;
static const char *events[8]; static int nevents;

static void put32(uint8_t *p, uint64_t off, uint32_t v) { memcpy(p + off, &v, 4); }
static void put64(uint8_t *p, uint64_t off, uint64_t v) { memcpy(p + off, &v, 8); }

static void run(oot_guest_call *c) {   /* the hook body: each call, its answer into its record */
    for (; c; c = c->next) {
        uint64_t a = 0;
        if (c->fn == oot_warp_fn[OOT_WARP_GET_BOOL]) { *(uint8_t *)(uintptr_t)c->x1 = (uint8_t)young; a = 1; }
        else if (c->fn == oot_warp_fn[OOT_WARP_GET_TEXT]) {
            const char **out = (const char **)(uintptr_t)c->x1;
            *out = (uint32_t)c->x2 == oot_warp_h_area ? reserved_area : current_area; a = 1;
        } else if (c->fn == oot_warp_fn[OOT_WARP_SET_TEXT]) {
            const char *v = *(const char *const *)(uintptr_t)c->x1;
            snprintf((uint32_t)c->x2 == oot_warp_h_area ? reserved_area : reserved_spawn, 80, "%s", v);
        } else if (c->fn == oot_warp_fn[OOT_WARP_SET_VEC3]) vec_writes++;
        else if (c->fn == oot_warp_fn[OOT_WARP_REQ_INIT]) {
            uint8_t *r = (uint8_t *)(uintptr_t)c->x0; static char name[64];
            put64(r, OOT_WARP_REQ_NAME, (uint64_t)(uintptr_t)name); put32(r, OOT_WARP_REQ_NAME_CAP, sizeof name);
        } else if (c->fn == oot_warp_fn[OOT_WARP_REQ]) {
            uint8_t *r = (uint8_t *)(uintptr_t)c->x1; char *name; memcpy(&name, r + OOT_WARP_REQ_NAME, 8);
            if (!refuse) { events[nevents++] = strdup(name); event_frames = 30; put64(evm, OOT_WARP_PENDING, 1); a = 1; }
        } else if (c->fn == oot_warp_fn[OOT_WARP_REQ_END]) {
            uint64_t vt; memcpy(&vt, (void *)(uintptr_t)c->x0, 8); assert(vt == oot_warp_base + OOT_WARP_MEMBER_VTABLE);
        } else assert(!"unknown routine");
        c->answer = a;
    }
}
/* One game frame: the event runs down; when it ends, the game loads the reserved area (an age change event loads the
   other age's Temple of Time and flips the age) */
static void game_frame(void) {
    if (!event_frames) return;
    if (--event_frames) return;
    put64(evm, OOT_WARP_PENDING, 0);
    const char *last = events[nevents - 1];
    if (!strcmp(last, "Market_Child_Field_ChildToAdult")) { young = 0; snprintf(current_area, 80, "Market_Adult"); }
    else if (!strcmp(last, "Market_Adult_Field_AdultToChild")) { young = 1; snprintf(current_area, 80, "Market_Child"); }
    else if (reserved_area[0]) { snprintf(current_area, 80, "%s", reserved_area); reserved_area[0] = 0; }
}
static int frames(int max) {   /* frame steps until the warp is over; their count */
    for (int i = 1; i <= max; i++) {
        run(oot_warp_frame()); game_frame();
        if ((oot_warp_phase == WS_IDLE || oot_warp_phase == WS_PEEK) && atomic_load(&oot_warp_wanted) < 0) return i;
    }
    return -1;
}
static int spot_in(const char *banc, int adult) {
    for (int a = 0; a < OOT_WARP_AREAS; a++)
        if (!strcmp(oot_warp_areas[a].banc, banc) && oot_warp_areas[a].adult == adult) return oot_warp_areas[a].first;
    return -1;
}

int main(void) {
    const uint64_t size = OOT_WARP_DATA_SLOT + 0x100;
    mainmem = calloc(1, size); assert(mainmem);
    Module m = { mainmem, 0xF00000, size };
    for (unsigned i = 0; i < OOT_WARP_FNS; i++) memcpy(mainmem + OOT_WARP_SITES[i].off, OOT_WARP_SITES[i].words, 16);
    static uint64_t data_holder, event_holder;
    data_holder = (uint64_t)(uintptr_t)mgr; event_holder = (uint64_t)(uintptr_t)evm;
    put64(mainmem, OOT_WARP_DATA_SLOT, (uint64_t)(uintptr_t)&data_holder);
    put64(mainmem, OOT_WARP_EVENT_SLOT, (uint64_t)(uintptr_t)&event_holder);
    put32(mgr, OOT_WARP_TEXT_CAP, 64); put32(mgr, OOT_WARP_VEC_CAP, 64);

    /* a routine that is not the expected one: no warps */
    mainmem[OOT_WARP_SITES[2].off] ^= 1; oot_warp_install(&m); assert(!oot_warp_base && oot_warp_request(0) == -1 && oot_warp_status() == WARP_NO_HOOK);
    mainmem[OOT_WARP_SITES[2].off] ^= 1; oot_warp_install(&m); assert(oot_warp_base == (uintptr_t)mainmem);
    assert(OOT_WARP_AREAS == 51 && OOT_WARP_SPOTS == 214);

    /* young Link to a young spot with a spawn point: one event, the area reserved */
    const int lw = spot_in("LostWood_Child", 0);
    assert(lw >= 0 && oot_warp_request(lw) == 0);
    int n = frames(400);
    assert(n > 0 && oot_warp_status() == WARP_DONE && nevents == 1 && !strcmp(events[0], "DefaultParentEvent"));
    assert(!strcmp(current_area, "LostWood_Child") && !strcmp(reserved_spawn, oot_warp_spots[lw].spawn) && vec_writes == 0);
    printf("young to young: %d frames\n", n);

    /* young Link and an adult spot: refused, no event, no age change (user 2026-12-08: "只保留 瞬移功能") */
    const int ft = spot_in("ForestTemple", 1);
    nevents = 0; assert(oot_warp_request(ft) == 0);
    n = frames(50);
    assert(n > 0 && oot_warp_status() == WARP_OTHER_AGE && young == 1 && nevents == 0 && strcmp(current_area, "ForestTemple"));
    /* with no warp, Link's age is read for the page every half second: adult now, the page sees it */
    young = 0;
    for (int i = 0; i < 2 * OOT_WARP_PEEK_FRAMES + 2; i++) { run(oot_warp_frame()); game_frame(); }
    assert(oot_warp_link_young() == 0);
    assert(oot_warp_request(ft) == 0 && frames(400) > 0 && oot_warp_status() == WARP_DONE && !strcmp(current_area, "ForestTemple") && nevents == 1);
    printf("adult to adult after the age read: done\n");

    /* a spot without a spawn point: arrives by position (the position and the rotation written) */
    int pos = -1; for (int s = 0; s < OOT_WARP_SPOTS && pos < 0; s++) if (!oot_warp_spots[s].spawn[0]) pos = s;
    if (pos >= 0) {
        int a = 0; while (!(pos >= oot_warp_areas[a].first && pos < oot_warp_areas[a].first + oot_warp_areas[a].count)) a++;
        young = !oot_warp_areas[a].adult; vec_writes = 0; nevents = 0;
        assert(oot_warp_request(pos) == 0 && frames(400) > 0 && oot_warp_status() == WARP_DONE && vec_writes == 2 && nevents == 1);
    }

    /* refused at once: said so, nothing reserved */
    refuse = 1; nevents = 0; reserved_area[0] = 0; young = 1;
    assert(oot_warp_request(lw) == 0 && frames(50) > 0 && oot_warp_status() == WARP_REFUSED && !reserved_area[0]);
    refuse = 0;
    /* a scene running: not started */
    put64(evm, OOT_WARP_PENDING, 1); assert(oot_warp_request(lw) == 0 && frames(5) > 0 && oot_warp_status() == WARP_SCENE);
    put64(evm, OOT_WARP_PENDING, 0);
    /* the game itself between two areas (no event, its next area reserved): not started, the game's own area kept */
    snprintf(reserved_area, 80, "KokiriForest_Child"); nevents = 0;
    assert(oot_warp_request(lw) == 0 && frames(5) > 0 && oot_warp_status() == WARP_SCENE && nevents == 0 && !strcmp(reserved_area, "KokiriForest_Child"));
    reserved_area[0] = 0; assert(oot_warp_request(lw) == 0 && frames(400) > 0 && oot_warp_status() == WARP_DONE);
    /* the world goes between the read of the name and its use: the name is not looked at */
    snprintf(reserved_area, 80, "KokiriForest_Child"); assert(oot_warp_request(lw) == 0); run(oot_warp_frame()); assert(oot_warp_phase == WS_AGE);
    oot_warp_text[0] = (const char *)8; data_holder = 0; assert(!oot_warp_frame() && oot_warp_status() == WARP_LOADING);
    data_holder = (uint64_t)(uintptr_t)mgr; reserved_area[0] = 0;
    /* not in the world yet (no GameData manager) */
    data_holder = 0; assert(oot_warp_request(lw) == 0 && frames(5) > 0 && oot_warp_status() == WARP_LOADING);
    /* not in the world: the page's age is unknown again */
    for (int i = 0; i < 2 * OOT_WARP_PEEK_FRAMES + 2; i++) { run(oot_warp_frame()); game_frame(); }
    assert(oot_warp_link_young() == -1);
    puts("pass: warp state machine (same age, other age refused, age read, by position, refused, scene, area change, loading)");
    return 0;
}
