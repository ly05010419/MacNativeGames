/* 瞬移 without a code mod (Ocarina of Time on the Mac, user 2026-12-08: "能放在设置里面吗 我不想用 原来的 ui", then "做吧 功能
   一样就行 不一定要用模组"): the settings panel's 瞬移 page picks one of 214 spots (oot_warp_places.h) and this header warps
   Link there the way the game's own warps go, as the community mod Fast Travel does it (v1.4.0, afiaka87/oots2-release,
   MIT; its src/program/warp.cpp and game.hpp read 2026-12-08, the addresses below are theirs, each checked here):
     a warp   fill the reserved next-area slots of GameData (Sequence_ReservedNextBanc, ..StartPosName, or ..Position and
              ..CancelSleepRot for a spot without a named spawn point) and request the one-node event DefaultParentEvent
              (wait 30 frames); when an event ends, the game's sequence loads the reserved area
     an age   a spot in the other age's world: first Link's own Temple of Time (Market_Child / Market_Adult, spawn point
              LightPrelude), then the game's own age change there (Market_Child_Field_ChildToAdult / ..AdultToChild),
              then the spot
   The game's routines are called on its own thread from the frame step hook of 模型选择 (oot_model_swap.h: the body
   makes oot_guest_call chains on the game's stack, one chain a frame), so each warp is a few frames of states:
   age read -> request made -> name filled and requested -> cleaned up and the area reserved -> the event starts -> it
   ends -> the area settles (no event, the reserved area empty again, 60 frames; 600 when the current area's name is
   another). One difference from the mod: the automatic saves are not held during an age change (the mod hooks the
   save request for that).
   Mac only, on the model swap's hooks (OOT_MODEL_SWAP=0 leaves both out). */
#pragma once
#include "oot_vr_hooks.h"
#include "oot_warp_places.h"
#include "oot_warp_status.h"   /* what the page says (oot_warp_status) */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* The game's routines and data (Fast Travel's game.hpp), each routine with its first four words */
typedef struct { uint64_t off; uint32_t words[4]; const char *what; } OotWarpSite;
static const OotWarpSite OOT_WARP_SITES[] = {
    { 0x20FD90, {0x34000362, 0xD503237F, 0xD100C3FF, 0xA9017BFD}, "GameData Bool read (manager, bool *, hash)" },
    { 0xCB0EA0, {0x34000862, 0xD503237F, 0xD100C3FF, 0xA9017BFD}, "GameData String64 read (manager, const char **, hash)" },
    { 0xD24E50, {0xD503237F, 0xD10103FF, 0xA9017BFD, 0xA90257F6}, "GameData String64 write (manager, const char *const *, hash)" },
    { 0xE856D0, {0x34000742, 0xD503237F, 0xD10103FF, 0xA9027BFD}, "GameData Vec3 write (manager, const float *, hash)" },
    { 0xD79F10, {0xD503237F, 0xA9BD7BFD, 0xF9000BF5, 0xA9024FF4}, "event request set-up (request)" },
    { 0xD7A820, {0xB940B808, 0x37580808, 0xD503237F, 0xD10103FF}, "event request (event manager, request)" },
    { 0x20B6F0, {0xD503237F, 0xA9BC7BFD, 0xF9000BF7, 0xA90257F6}, "event request member clean-up (member)" },
};
enum { OOT_WARP_GET_BOOL, OOT_WARP_GET_TEXT, OOT_WARP_SET_TEXT, OOT_WARP_SET_VEC3, OOT_WARP_REQ_INIT, OOT_WARP_REQ, OOT_WARP_REQ_END, OOT_WARP_FNS };
enum {
    OOT_WARP_DATA_SLOT = 0x4C7E180, OOT_WARP_EVENT_SLOT = 0x4C7E090,   /* two loads give the GameData / event manager */
    OOT_WARP_MEMBER_VTABLE = 0x4974B20,                               /* stored before each member clean-up */
    OOT_WARP_REQ_SIZE = 0x1B20, OOT_WARP_REQ_NAME = 0x1A90, OOT_WARP_REQ_NAME_CAP = 0x1A98,
    OOT_WARP_PENDING = 0x68, OOT_WARP_FLAGS = 0xB8,                   /* event manager: an event under way; 0x800 refuses */
    OOT_WARP_TEXT_CAP = 1584, OOT_WARP_TEXT_COUNT = 1600, OOT_WARP_VEC_CAP = 1008, OOT_WARP_VEC_COUNT = 1024,
    OOT_WARP_START_FRAMES = 900, OOT_WARP_RETRY_FRAMES = 600, OOT_WARP_SETTLE = 60, OOT_WARP_SETTLE_OTHER = 600,
    OOT_WARP_ARRIVE_MAX = 18000,
};
static const uint64_t OOT_WARP_MEMBERS[2] = {0x1968, 0x1950};

/* murmur3 (32 bit, seed 0), the hash of GameData names */
static uint32_t oot_warp_hash(const char *s) {
    const uint32_t c1 = 0xCC9E2D51u, c2 = 0x1B873593u; const size_t n = strlen(s); uint32_t h = 0; size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t k = (uint8_t)s[i] | (uint8_t)s[i + 1] << 8 | (uint8_t)s[i + 2] << 16 | (uint32_t)(uint8_t)s[i + 3] << 24;
        k *= c1; k = k << 15 | k >> 17; k *= c2; h ^= k; h = h << 13 | h >> 19; h = h * 5 + 0xE6546B64u;
    }
    uint32_t k = 0;
    switch (n & 3) { case 3: k ^= (uint32_t)(uint8_t)s[i + 2] << 16; /* fall through */
                     case 2: k ^= (uint32_t)(uint8_t)s[i + 1] << 8;  /* fall through */
                     case 1: k ^= (uint8_t)s[i]; k *= c1; k = k << 15 | k >> 17; k *= c2; h ^= k; }
    h ^= (uint32_t)n; h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return h;
}

typedef enum { WS_IDLE, WS_AGE, WS_INIT, WS_REQUEST, WS_CLEAN, WS_WAIT_START, WS_WAIT_END, WS_ARRIVE, WS_CHECK_AGE } OotWarpPhase;
typedef struct {
    int age_change;            /* the game's age change event, else a warp */
    const char *area, *spawn;  /* the area it loads; the spawn point, "" to arrive at pos */
    const float *pos;
    const char *event, *label;
    int young;                 /* age change: Link's age afterwards */
    int status;                /* what the page says while it runs */
} OotWarpStep;

static uintptr_t oot_warp_base;          /* main, once the routines are checked; 0: no warps */
static uint64_t oot_warp_fn[OOT_WARP_FNS];
static uint32_t oot_warp_h_area, oot_warp_h_spawn, oot_warp_h_pos, oot_warp_h_rot, oot_warp_h_young, oot_warp_h_current;
static _Atomic int oot_warp_wanted = -1;          /* the page's spot, -1 none (the UI thread writes, the frame step takes) */
static _Atomic int oot_warp_state = WARP_NONE;    /* what the page shows */
static _Atomic int oot_warp_last_young = -1;      /* Link's age as last read (1 young, 0 adult, -1 not known) */
static _Alignas(16) uint8_t oot_warp_req[OOT_WARP_REQ_SIZE];
static OotWarpStep oot_warp_steps[3];
static int oot_warp_count, oot_warp_cur, oot_warp_frames, oot_warp_updates, oot_warp_settled, oot_warp_number, oot_warp_spot;
static int oot_warp_tries;   /* a later step the game is not ready for yet: asked again, OOT_WARP_RETRY_FRAMES times at most */
static OotWarpPhase oot_warp_phase = WS_IDLE;
static oot_guest_call oot_warp_call[6];
static uint8_t oot_warp_bool;
static const char *oot_warp_text[2];
static const char *oot_warp_value[2];      /* the String64 writes take a pointer to the text */
static const float oot_warp_no_rot[3] = {0, 0, 0};

static uint64_t oot_warp_instance(uint64_t slot) {
    uint64_t holder; memcpy(&holder, (const void *)(oot_warp_base + slot), 8);
    if (!holder) return 0;
    uint64_t v; memcpy(&v, (const void *)holder, 8); return v;
}
static uint64_t oot_warp_u64(uint64_t p, uint64_t off) { uint64_t v; memcpy(&v, (const void *)(p + off), 8); return v; }
static uint32_t oot_warp_u32(uint64_t p, uint64_t off) { uint32_t v; memcpy(&v, (const void *)(p + off), 4); return v; }
static int oot_warp_pending(uint64_t evm) { return evm && oot_warp_u64(evm, OOT_WARP_PENDING) != 0; }
static int oot_warp_room(uint64_t mgr, uint64_t cap, uint64_t count, int need) {
    const int32_t c = (int32_t)oot_warp_u32(mgr, cap);
    return c > 0 && (int32_t)(oot_warp_u32(mgr, count) & 0xFFFFF) + need <= c;
}
static oot_guest_call *oot_warp_chain(int n) {   /* the first n records, each the next of the one before */
    for (int i = 0; i < n; i++) oot_warp_call[i].next = i + 1 < n ? &oot_warp_call[i + 1] : NULL;
    return n ? &oot_warp_call[0] : NULL;
}
static void oot_warp_end(int status) {
    fprintf(stderr, "[warp] warp %d: %d (%s)\n", oot_warp_number, status, status == WARP_DONE ? "arrived" : "not finished");
    oot_warp_phase = WS_IDLE; atomic_store(&oot_warp_state, status);
}
static void oot_warp_go(OotWarpPhase p) { oot_warp_phase = p; oot_warp_frames = 0; }

/* Plans a warp to spot s for Link young (1) or adult (0): straight there in his own age's world, else his Temple of
   Time, the age change there, then the spot */
static void oot_warp_plan(int s, int young) {
    int a = 0; while (a + 1 < OOT_WARP_AREAS && !(s >= oot_warp_areas[a].first && s < oot_warp_areas[a].first + oot_warp_areas[a].count)) a++;
    const OotWarpArea *area = &oot_warp_areas[a]; const OotWarpSpot *spot = &oot_warp_spots[s];
    const int want_young = !area->adult;
    oot_warp_count = 0;
    if (young != want_young) {
        oot_warp_steps[oot_warp_count++] = (OotWarpStep){0, young ? "Market_Child" : "Market_Adult", "LightPrelude", NULL, "DefaultParentEvent", "Temple of Time", 0, WARP_TEMPLE};
        oot_warp_steps[oot_warp_count++] = (OotWarpStep){1, want_young ? "Market_Child" : "Market_Adult", "", NULL,
            young ? "Market_Child_Field_ChildToAdult" : "Market_Adult_Field_AdultToChild", "age change", want_young, WARP_AGE};
    }
    oot_warp_steps[oot_warp_count++] = (OotWarpStep){0, area->banc, spot->spawn, spot->pos, "DefaultParentEvent", spot->label, 0, WARP_RUNNING};
    oot_warp_cur = 0; oot_warp_tries = 0;
    fprintf(stderr, "[warp] warp %d planned: %s / %s with Link %s: %d step%s\n", oot_warp_number, area->title, spot->label,
            young ? "young" : "adult", oot_warp_count, oot_warp_count == 1 ? "" : "s");
}

/* One frame step (the game's thread): the chain of the game's routines this frame asks for, or NULL */
static oot_guest_call *oot_warp_frame(void) {
    if (!oot_warp_base) return NULL;
    const uint64_t mgr = oot_warp_instance(OOT_WARP_DATA_SLOT), evm = oot_warp_instance(OOT_WARP_EVENT_SLOT);
    OotWarpStep *step = &oot_warp_steps[oot_warp_cur];
    oot_warp_frames++;
    switch (oot_warp_phase) {
    case WS_IDLE: {
        const int s = atomic_exchange(&oot_warp_wanted, -1);
        if (s < 0 || s >= OOT_WARP_SPOTS) return NULL;
        oot_warp_number++; oot_warp_spot = s;
        if (!mgr || !evm) { oot_warp_end(WARP_LOADING); return NULL; }
        if (oot_warp_pending(evm)) { oot_warp_end(WARP_SCENE); return NULL; }
        atomic_store(&oot_warp_state, WARP_RUNNING);
        oot_warp_bool = 2;
        oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_GET_BOOL], mgr, (uint64_t)(uintptr_t)&oot_warp_bool, oot_warp_h_young, 0, 0, NULL, 0 };
        oot_warp_go(WS_AGE); return oot_warp_chain(1);
    }
    case WS_AGE:
        if (!(oot_warp_call[0].answer & 1) || oot_warp_bool > 1) { oot_warp_end(WARP_NO_AGE); return NULL; }
        atomic_store(&oot_warp_last_young, oot_warp_bool);
        oot_warp_plan(oot_warp_spot, oot_warp_bool);
        oot_warp_go(WS_INIT);
        /* fall through: the first step at once */
    case WS_INIT:
        step = &oot_warp_steps[oot_warp_cur];
        atomic_store(&oot_warp_state, step->status);
        if (!mgr || !evm || oot_warp_pending(evm) || oot_warp_u32(evm, OOT_WARP_FLAGS) & 0x800 ||
            (!step->age_change && (!oot_warp_room(mgr, OOT_WARP_TEXT_CAP, OOT_WARP_TEXT_COUNT, 2) ||
                                   (!step->spawn[0] && !oot_warp_room(mgr, OOT_WARP_VEC_CAP, OOT_WARP_VEC_COUNT, 2))))) {
            /* the first step is refused at once; a later one (the game still finishing the one before) is retried */
            if (oot_warp_cur == 0 || ++oot_warp_tries >= OOT_WARP_RETRY_FRAMES)
                oot_warp_end(!mgr || !evm ? WARP_LOADING : oot_warp_pending(evm) ? WARP_SCENE : WARP_BUSY);
            return NULL;
        }
        memset(oot_warp_req, 0, sizeof oot_warp_req);
        oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_REQ_INIT], (uint64_t)(uintptr_t)oot_warp_req, 0, 0, 0, 0, NULL, 0 };
        oot_warp_go(WS_REQUEST); return oot_warp_chain(1);
    case WS_REQUEST: {
        char *name; memcpy(&name, oot_warp_req + OOT_WARP_REQ_NAME, 8);
        int32_t cap; memcpy(&cap, oot_warp_req + OOT_WARP_REQ_NAME_CAP, 4);
        if (!name || cap <= 1 || !evm) { fprintf(stderr, "[warp] warp %d: the request's set-up gave no name buffer (%p, %d)\n", oot_warp_number, (void *)name, cap); oot_warp_end(WARP_REFUSED); return NULL; }
        snprintf(name, (size_t)cap, "%s", step->event);
        oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_REQ], evm, (uint64_t)(uintptr_t)oot_warp_req, 0, 0, 0, NULL, 0 };
        oot_warp_go(WS_CLEAN); return oot_warp_chain(1);
    }
    case WS_CLEAN: {
        const int accepted = (int)(oot_warp_call[0].answer & 1);
        int n = 0;
        for (int i = 0; i < 2; i++) {   /* as the game's SeqOneShotRequestEvent: the members' vtable, then their clean-up */
            const uint64_t vt = oot_warp_base + OOT_WARP_MEMBER_VTABLE; memcpy(oot_warp_req + OOT_WARP_MEMBERS[i], &vt, 8);
            oot_warp_call[n++] = (oot_guest_call){ oot_warp_fn[OOT_WARP_REQ_END], (uint64_t)(uintptr_t)(oot_warp_req + OOT_WARP_MEMBERS[i]), 0, 0, 0, 0, NULL, 0 };
        }
        if (!accepted) {
            fprintf(stderr, "[warp] warp %d step %d/%d: %s refused\n", oot_warp_number, oot_warp_cur + 1, oot_warp_count, step->event);
            if (oot_warp_cur == 0 || ++oot_warp_tries >= OOT_WARP_RETRY_FRAMES) oot_warp_end(WARP_REFUSED); else oot_warp_go(WS_INIT);
            return oot_warp_chain(n);
        }
        if (!step->age_change && mgr) {   /* the reserved area: its loading follows the event's end */
            oot_warp_value[0] = step->area; oot_warp_value[1] = step->spawn;
            oot_warp_call[n++] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_value[0], oot_warp_h_area, 0, 0, NULL, 0 };
            oot_warp_call[n++] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_value[1], oot_warp_h_spawn, 0, 0, NULL, 0 };
            if (!step->spawn[0]) {
                oot_warp_call[n++] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_VEC3], mgr, (uint64_t)(uintptr_t)step->pos, oot_warp_h_pos, 0, 0, NULL, 0 };
                oot_warp_call[n++] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_VEC3], mgr, (uint64_t)(uintptr_t)oot_warp_no_rot, oot_warp_h_rot, 0, 0, NULL, 0 };
            }
        }
        fprintf(stderr, "[warp] warp %d step %d/%d: %s requested%s%s%s\n", oot_warp_number, oot_warp_cur + 1, oot_warp_count, step->event,
                step->age_change ? "" : "; reserved ", step->age_change ? "" : step->area, step->age_change ? "" : (step->spawn[0] ? " at its spawn point" : " at a position"));
        oot_warp_go(WS_WAIT_START); return oot_warp_chain(n);
    }
    case WS_WAIT_START:
        if (oot_warp_pending(evm)) { oot_warp_go(WS_WAIT_END); return NULL; }
        if (oot_warp_frames >= OOT_WARP_START_FRAMES) {
            fprintf(stderr, "[warp] warp %d step %d/%d: %s did not start in %d frames\n", oot_warp_number, oot_warp_cur + 1, oot_warp_count, step->event, OOT_WARP_START_FRAMES);
            oot_warp_end(WARP_NO_START);
            if (!step->age_change && mgr) {   /* no later event loads it */
                oot_warp_value[0] = ""; oot_warp_value[1] = "";
                oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_value[0], oot_warp_h_area, 0, 0, NULL, 0 };
                oot_warp_call[1] = (oot_guest_call){ oot_warp_fn[OOT_WARP_SET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_value[1], oot_warp_h_spawn, 0, 0, NULL, 0 };
                return oot_warp_chain(2);
            }
        }
        return NULL;
    case WS_WAIT_END:
        if (oot_warp_pending(evm)) return NULL;
        oot_warp_updates = oot_warp_settled = 0; oot_warp_text[0] = oot_warp_text[1] = NULL;
        oot_warp_go(WS_ARRIVE);
        /* fall through */
    case WS_ARRIVE: {
        if (++oot_warp_updates >= OOT_WARP_ARRIVE_MAX) { oot_warp_end(WARP_NO_ARRIVAL); return NULL; }
        if (oot_warp_frames > 1) {   /* the reads asked for on the frame before */
            const int got_next = (int)(oot_warp_call[0].answer & 1), got_cur = (int)(oot_warp_call[1].answer & 1);
            const char *reserved = got_next ? oot_warp_text[0] : NULL, *current = got_cur ? oot_warp_text[1] : NULL;
            const int calm = mgr && !oot_warp_pending(evm) && (!reserved || !reserved[0]);
            const int match = current && !strcmp(current, step->area);
            oot_warp_settled = calm ? oot_warp_settled + 1 : 0;
            if (oot_warp_settled >= (match ? OOT_WARP_SETTLE : OOT_WARP_SETTLE_OTHER)) {
                fprintf(stderr, "[warp] warp %d step %d/%d: arrived, %d updates after the event; area now %s%s\n", oot_warp_number, oot_warp_cur + 1,
                        oot_warp_count, oot_warp_updates, current ? current : "(none)", match ? "" : " (not the step's area)");
                if (step->age_change) {
                    oot_warp_bool = 2;
                    oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_GET_BOOL], mgr, (uint64_t)(uintptr_t)&oot_warp_bool, oot_warp_h_young, 0, 0, NULL, 0 };
                    oot_warp_go(WS_CHECK_AGE); return oot_warp_chain(1);
                }
                if (++oot_warp_cur >= oot_warp_count) { oot_warp_end(WARP_DONE); return NULL; }
                oot_warp_tries = 0; oot_warp_go(WS_INIT); return NULL;
            }
        }
        if (!mgr) return NULL;
        oot_warp_text[0] = oot_warp_text[1] = NULL;
        oot_warp_call[0] = (oot_guest_call){ oot_warp_fn[OOT_WARP_GET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_text[0], oot_warp_h_area, 0, 0, NULL, 0 };
        oot_warp_call[1] = (oot_guest_call){ oot_warp_fn[OOT_WARP_GET_TEXT], mgr, (uint64_t)(uintptr_t)&oot_warp_text[1], oot_warp_h_current, 0, 0, NULL, 0 };
        return oot_warp_chain(2);
    }
    case WS_CHECK_AGE:
        if (!(oot_warp_call[0].answer & 1) || oot_warp_bool != step->young) {
            fprintf(stderr, "[warp] warp %d: the age change did not happen (flag %d)\n", oot_warp_number, oot_warp_bool);
            oot_warp_end(WARP_NO_AGE_CHANGE); return NULL;
        }
        atomic_store(&oot_warp_last_young, oot_warp_bool);
        if (++oot_warp_cur >= oot_warp_count) { oot_warp_end(WARP_DONE); return NULL; }
        oot_warp_tries = 0; oot_warp_go(WS_INIT); return NULL;
    }
    return NULL;
}

/* The page: warp to spot s. 0 asked (the next frame steps carry it out), -1 not available (no hooks, a warp running) */
int oot_warp_request(int s) {
    if (!oot_warp_base || s < 0 || s >= OOT_WARP_SPOTS) { atomic_store(&oot_warp_state, WARP_NO_HOOK); return -1; }
    if (oot_warp_phase != WS_IDLE) return -1;
    atomic_store(&oot_warp_state, WARP_RUNNING);
    atomic_store(&oot_warp_wanted, s);
    return 0;
}
int oot_warp_status(void) { return atomic_load(&oot_warp_state); }
int oot_warp_link_young(void) { return atomic_load(&oot_warp_last_young); }

/* With the model swap's hooks (oot_model_swap_install): the routines checked word for word; none called otherwise */
static void oot_warp_install(const Module *m) {
    for (unsigned i = 0; i < OOT_WARP_FNS; i++) {
        const OotWarpSite *s = &OOT_WARP_SITES[i];
        if (s->off + 16 > m->text_end || memcmp(m->base + s->off, s->words, 16)) {
            fprintf(stderr, "[warp] main+%#llx is not the %s of update 131072: no 瞬移\n", (unsigned long long)s->off, s->what); return;
        }
        oot_warp_fn[i] = (uint64_t)(uintptr_t)m->base + s->off;
    }
    oot_warp_h_area = oot_warp_hash("Sequence_ReservedNextBanc"); oot_warp_h_spawn = oot_warp_hash("Sequence_ReservedNextStartPosName");
    oot_warp_h_pos = oot_warp_hash("Sequence_ReservedNextPosition"); oot_warp_h_rot = oot_warp_hash("Sequence_ReservedNextCancelSleepRot");
    oot_warp_h_young = oot_warp_hash("Sequence_IsChildhood"); oot_warp_h_current = oot_warp_hash("Sequence_CurrentBanc");
    if (oot_warp_h_area != 0xEE27BF71u || oot_warp_h_spawn != 0x0B570AB2u || oot_warp_h_pos != 0x52046B85u) {   /* Fast Travel's game.hpp */
        fprintf(stderr, "[warp] the GameData name hash is not the game's (%08x): no 瞬移\n", oot_warp_h_area); return;
    }
    oot_warp_base = (uintptr_t)m->base;
    fprintf(stderr, "[warp] 瞬移: %d areas, %d spots; the game's routines checked\n", OOT_WARP_AREAS, OOT_WARP_SPOTS);
}
