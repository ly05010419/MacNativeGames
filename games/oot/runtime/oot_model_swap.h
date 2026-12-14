/* 模型选择 without the − menu (Ocarina of Time on the Mac, 2026-12-05, user: "选模型时闪地图的问题，根治").

   OoT Character Select swaps the field Link only when the − menu closes (its Sequence/MinusMenuToMain graph), so the
   page used to open and close the menu, and the map page showed for a moment. The swap itself is a handful of the
   game's own routines (the mod's mods/field_swap.py, read 2026-12-04; offsets in main = its addresses - 0x80020000):
     pause    the "SceneTransition" pause: the pause table [main+0x4cba6d8] (+0 count, +8 entries of 32 bytes, the
              name's murmur3 at +8, a counter at +0x1c); request = counter + 1 and its listener [table+0x48] told
              (hash, 1), release = counter - 1 and (hash, 0) (SeqOneShotRequestPause / ReleasePause one-shot bodies,
              main+0xd9aec0 / +0xdad2c0)
     delete   the player of the current age: main+0x9454c0 (adult) / +0x32ab8d0 (child) (manager), 1 when gone
     create   main+0x945610 (manager, is child): the player is missing, so it is made, through the mod's model hook
     wake     main+0x943550 (manager, &position, &rotation 3x3): 1 when everybody is awake
   The manager is the resident actor manager, component 15 of the scene's component holder: RESIDENT_HOLDER(node) =
   [[[node + 8] + 8] + 0x1f0] (main+0x945110), RESIDENT_MGR(holder) (main+0x945170).

   This header runs that sequence from a hook on the game framework's frame step (main+0x346c7ec, the store of the
   frame's duration: every frame, between two frames, on the game's thread), through the zeldaVR hook body
   (oot_vr_hooks.h: calls into the game on its own stack). The scene comes from a second hook, on RESIDENT_HOLDER's
   entry (the game hands it the node when it makes an area's residents): no global leads to the scene within two
   steps (OOT_MODEL_SWAP_DIAG=1 searches and logs). While the swap runs (30 to 50 frames) the screen keeps the last
   picture (mtl_present_hold). Measured 2026-12-05 (swap-cs): Link -> Saria in 52 frames, back in 36, no menu.
   On by default on the Mac; OOT_MODEL_SWAP=0 leaves the hooks out and the page opens and closes the − menu. */
#pragma once
#include "runtime.h"
#include "oot_stub_area.h"
#include "oot_vr_hooks.h"
#include "oot_warp.h"       /* 瞬移: its frames run here while no swap does */
#include <mach/mach.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    OOT_MS_FN_CELL = 2048,              /* data page: the hook body's host function */
    OOT_MS_BODY = 0x6000,               /* stub area: the body, then five words a site (VR's end below 0x1000) */
    OOT_MS_STUBS = 0x6000 + OOT_HOOK_BODY_WORDS * 4,
};
typedef struct { uint64_t site; uint32_t word; int after; const char *what; } oot_ms_site;
static const oot_ms_site OOT_MS_SITES[] = {
    { 0x346c7ec, 0xf9008268u, 0, "the frame step: the store of the frame's duration (str x8, [x19, #0x100])" },
    { 0x945110, 0xf9400408u, 0, "RESIDENT_HOLDER's entry (ldr x8, [x0, #8]): x0 = a sequence node" },
};
enum { OOT_MS_COUNT = sizeof OOT_MS_SITES / sizeof *OOT_MS_SITES };
static uintptr_t oot_ms_stubs;
static int oot_ms_diag;   /* OOT_MODEL_SWAP_DIAG=1: search the globals for the scene object (step 1) */
static const Module *oot_ms_module;
static _Atomic uint64_t oot_ms_frames;
static _Atomic int oot_ms_hooked_frame;   /* the frame step's hook is in */
static int oot_ms_swap_on;                /* step 2 runs (OOT_MODEL_SWAP=1) */
static _Atomic uint64_t oot_ms_checked_scene, oot_ms_checked_holder;   /* the scene object RESIDENT_HOLDER saw last, and its holder
                                                                       (atomic: the DualSense trigger thread reads them, runtime_oot_scene) */

static int oot_ms_readable(uint64_t p) { return p >= 0x10000 && p < 0x800000000000ull && !(p & 7); }

/* The globals (one or two steps) in main's writable data that hold `want`; logged once per new scene object. */
static void oot_ms_find_global(uint64_t want, const char *what) {
    const Module *m = oot_ms_module; if (!m || !want) return;
    const uint64_t lo = m->data_off, hi = m->size;
    int found = 0;
    for (uint64_t o = lo; o + 8 <= hi && found < 12; o += 8) {
        uint64_t v; memcpy(&v, m->base + o, 8);
        if (v == want) { fprintf(stderr, "[model-swap] %s %#llx is held at main+%#llx\n", what, (unsigned long long)want, (unsigned long long)o); found++; continue; }
        /* one step through a heap object near `want` (the same or a neighbouring 4 GiB of the guest heap), read with
           vm_read_overwrite so an unmapped address fails instead of faulting (2026-12-05: a float 1.0, 0x3f800000,
           read as a pointer stopped the game) */
        if (!oot_ms_readable(v) || (v >> 32) + 1 < (want >> 32) || (v >> 32) > (want >> 32) + 1) continue;
        static uint64_t obj[0x2000 / 8]; vm_size_t got = 0;
        if (vm_read_overwrite(mach_task_self(), (vm_address_t)v, sizeof obj, (vm_address_t)obj, &got) != KERN_SUCCESS || got != sizeof obj) continue;
        for (unsigned k = 0; k < 0x2000 / 8; k++)
            if (obj[k] == want) { fprintf(stderr, "[model-swap] %s %#llx is at [main+%#llx] + %#x\n", what, (unsigned long long)want, (unsigned long long)o, k * 8); found++; break; }
    }
    if (!found) fprintf(stderr, "[model-swap] %s %#llx: no global found within two steps\n", what, (unsigned long long)want);
}

static oot_guest_call *oot_ms_holder_seen(oot_hook_regs *r) {
    static uint64_t last; static int n;
    const uint64_t node = r->x[0];
    if (!oot_ms_readable(node)) return NULL;
    uint64_t a, scene, holder = 0;
    memcpy(&a, (const void *)(uintptr_t)(node + 8), 8); if (!oot_ms_readable(a)) return NULL;
    memcpy(&scene, (const void *)(uintptr_t)(a + 8), 8); if (!oot_ms_readable(scene)) return NULL;
    memcpy(&holder, (const void *)(uintptr_t)(scene + 0x1f0), 8);
    oot_ms_checked_scene = scene; oot_ms_checked_holder = holder;   /* step 2 swaps in this scene (checked again then) */
    if (scene == last || n >= 8) return NULL;
    last = scene; n++;
    fprintf(stderr, "[model-swap] RESIDENT_HOLDER at frame %llu: node %#llx, [node+8] %#llx, scene %#llx, holder %#llx\n",
            (unsigned long long)atomic_load(&oot_ms_frames), (unsigned long long)node, (unsigned long long)a,
            (unsigned long long)scene, (unsigned long long)holder);
    if (oot_ms_diag) { oot_ms_find_global(scene, "the scene object"); oot_ms_find_global(a, "[node+8]"); }

    return NULL;
}

/* The scene object RESIDENT_HOLDER saw last and its component holder then, for the DualSense trigger thread's reads of
   Link's aim (runtime/oot_bow_state.h, feedback_game.h; any thread). 0 when the hook is not in or has not run yet. */
int runtime_oot_scene(uint64_t *scene, uint64_t *holder) {
    *holder = atomic_load(&oot_ms_checked_holder); *scene = atomic_load(&oot_ms_checked_scene);
    return *scene && *holder;
}

/* ---- step 2: the swap from the frame step ----------------------------------------------------------------------
   The scene object is the one the game hands RESIDENT_HOLDER when it makes an area's residents (recorded by the hook
   on its entry, each time); its component holder is at +0x1f0. */
enum { OOT_MS_PAUSE_VAR = 0x4e97e38, OOT_MS_CREATE_FLAG_VAR = 0x4e20e20,
       OOT_MS_RESIDENT_MGR = 0x945170, OOT_MS_DELETE_ADULT = 0x9454c0, OOT_MS_DELETE_CHILD = 0x32ab8d0,
       OOT_MS_CREATE = 0x945610, OOT_MS_WAKE = 0x943550, OOT_MS_TIMEOUT = 600 };
enum { MS_IDLE, MS_PAUSE, MS_MGR, MS_DELETE, MS_CREATE, MS_SETTLE, MS_WAKE, MS_RELEASE, MS_SHOW };
static _Atomic int oot_ms_request = -1;          /* 1: swap at the next frame step (oot_model_swap_request) */
static int oot_ms_state = MS_IDLE, oot_ms_frames_in, oot_ms_paused, oot_ms_child;
static uint64_t oot_ms_mgr;
static float oot_ms_place[12];                   /* the player's position (3) and rotation (3x3), as the mod's stash */
static int oot_ms_have_place;
static oot_guest_call oot_ms_call[3];
void mtl_present_hold(int on);   /* nvn_mtl.m: frames not presented, the screen keeps the last picture */
static const char *const oot_ms_names[] = { "idle", "pause", "manager", "delete", "create", "settle", "wake", "release", "show" };
/* After the wake the new player's first frames are long (swap-cs2: 8 frames of 128 to 159 ms in the next second, the
   game's own work: GPU 27 ms, submit 15 to 35 ms): the picture stays until OOT_MS_CALM frames in a row took under
   OOT_MS_CALM_NS each, OOT_MS_SHOW_MAX frames at most. The mod's own swap hid this under its 30-frame fade back. */
enum { OOT_MS_CALM = 6, OOT_MS_SHOW_MAX = 60 };
#define OOT_MS_CALM_NS 40000000ull
static uint64_t oot_ms_last_ns; static int oot_ms_calm;
#include <time.h>

static uint64_t oot_ms_u64(uint64_t a) { uint64_t v = 0; if (oot_ms_readable(a)) memcpy(&v, (const void *)(uintptr_t)a, 8); return v; }
static uint32_t oot_ms_murmur3(const char *s) {   /* the game's name hash (main+0x1739e0), seed 0 */
    const uint8_t *p = (const uint8_t *)s; size_t n = strlen(s), i = 0; uint32_t h = 0;
    for (; i + 4 <= n; i += 4) { uint32_t k; memcpy(&k, p + i, 4); k *= 0xcc9e2d51u; k = k << 15 | k >> 17; k *= 0x1b873593u; h ^= k; h = h << 13 | h >> 19; h = h * 5 + 0xe6546b64u; }
    uint32_t k = 0;
    switch (n & 3) { case 3: k ^= (uint32_t)p[i + 2] << 16; /* fall through */ case 2: k ^= (uint32_t)p[i + 1] << 8; /* fall through */
                     case 1: k ^= p[i]; k *= 0xcc9e2d51u; k = k << 15 | k >> 17; k *= 0x1b873593u; h ^= k; }
    h ^= (uint32_t)n; h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16; return h;
}
/* The "SceneTransition" pause as SeqOneShotRequestPause / ReleasePause do it: the entry's counter, then the listener
   [table + 0x48] told (hash, on). Returns the listener call, NULL when the table or the entry is missing. */
static oot_guest_call *oot_ms_pause(int on) {
    const uint64_t base = (uint64_t)(uintptr_t)oot_ms_module->base, table = oot_ms_u64(base + OOT_MS_PAUSE_VAR);
    if (!table) return NULL;
    uint32_t count; memcpy(&count, (const void *)(uintptr_t)table, 4);
    const uint64_t entries = oot_ms_u64(table + 8), hash = oot_ms_murmur3("SceneTransition");
    if (!entries || !count || count > 4096) return NULL;
    uint64_t e = 0;
    for (uint32_t i = 0; i < count; i++) { uint32_t h; memcpy(&h, (const void *)(uintptr_t)(entries + 32ull * i + 8), 4); if (h == hash) { e = entries + 32ull * i; break; } }
    if (!e) { fprintf(stderr, "[model-swap] no SceneTransition pause entry\n"); return NULL; }
    _Atomic uint32_t *counter = (_Atomic uint32_t *)(uintptr_t)(e + 0x1c);
    if (on) atomic_fetch_add(counter, 1);
    else { uint32_t c = atomic_load(counter); while ((c & 0x7fffffffu) && !atomic_compare_exchange_weak(counter, &c, c - 1)) {} }
    const uint64_t listener = table + 0x48, fn = oot_ms_u64(oot_ms_u64(listener));
    if (!fn) return NULL;
    oot_ms_call[2] = (oot_guest_call){ fn, listener, hash, (uint64_t)on, 0, 0, NULL, 0 };
    return &oot_ms_call[2];
}
/* The player of the age the manager has now: its position and rotation (actor + 0x31c, 48 bytes), as the mod's fs_stash. */
static void oot_ms_stash(uint64_t mgr) {
    uint8_t child; memcpy(&child, (const void *)(uintptr_t)(mgr + 0x70), 1);
    const uint64_t list = mgr + (child == 1 ? 0x38 : 0x48);
    uint32_t n; memcpy(&n, (const void *)(uintptr_t)list, 4);
    const uint64_t entry = n ? oot_ms_u64(list + 8) : 0;
    if (!entry) return;
    uint32_t id; memcpy(&id, (const void *)(uintptr_t)(entry + 0x10), 4);
    const uint64_t link = oot_ms_u64(entry + 8);
    if (id == 0xffffffffu || !link) return;
    uint32_t lid; memcpy(&lid, (const void *)(uintptr_t)(link + 0x48), 4);
    const uint64_t actor = oot_ms_u64(link + 0x40);
    if (lid != id || !actor) return;
    uint32_t state; memcpy(&state, (const void *)(uintptr_t)(actor + 0x2c), 4);
    if (state - 7 < 5) return;   /* already going away */
    memcpy(oot_ms_place, (const void *)(uintptr_t)(actor + 0x31c), sizeof oot_ms_place);
    oot_ms_have_place = 1;
}
static void oot_ms_go(int state) {
    fprintf(stderr, "[model-swap] F%llu %s -> %s (%d frames)\n", (unsigned long long)atomic_load(&oot_ms_frames), oot_ms_names[oot_ms_state], oot_ms_names[state], oot_ms_frames_in);
    oot_ms_state = state; oot_ms_frames_in = 0;
}
static oot_guest_call *oot_ms_abort(const char *why) {
    fprintf(stderr, "[model-swap] 【红】stopped at %s: %s\n", oot_ms_names[oot_ms_state], why);
    oot_ms_state = MS_IDLE;
    mtl_present_hold(0);
    if (oot_ms_paused) { oot_ms_paused = 0; return oot_ms_pause(0); }   /* never leave the game paused */
    return NULL;
}
static oot_guest_call *oot_ms_step(void) {
    const uint64_t base = (uint64_t)(uintptr_t)oot_ms_module->base;
    if (oot_ms_state != MS_IDLE && ++oot_ms_frames_in > OOT_MS_TIMEOUT) return oot_ms_abort("no answer within 600 frames");
    switch (oot_ms_state) {
    case MS_IDLE: {
        const int want = atomic_exchange(&oot_ms_request, -1);
        if (want < 0) return NULL;
        /* the scene the game handed RESIDENT_HOLDER when it made this area's residents, still holding the same holder
           (no global leads to it within two steps: OOT_MODEL_SWAP_DIAG, 2026-12-05); RESIDENT_MGR checks the
           component's type itself */
        const uint64_t scene = oot_ms_checked_scene;
        if (!scene || !oot_ms_checked_holder || oot_ms_u64(scene + 0x1f0) != oot_ms_checked_holder) {
            fprintf(stderr, "[model-swap] 【红】no scene seen with this holder (scene %#llx): not swapping\n", (unsigned long long)scene);
            return NULL;
        }
        oot_ms_have_place = 0; oot_ms_mgr = 0;
        /* the screen keeps the last picture while the residents are paused and the player is made again (swap-cs,
           2026-12-05: 36 to 52 frames in which the paused scene drew neither the player nor the people around) */
        mtl_present_hold(1);
        oot_ms_go(MS_PAUSE);
        oot_guest_call *c = oot_ms_pause(1);
        if (!c) return oot_ms_abort("no pause table");
        oot_ms_paused = 1;
        oot_ms_go(MS_MGR);
        const uint64_t holder = oot_ms_u64(scene + 0x1f0);
        if (!holder) return oot_ms_abort("the scene has no component holder");
        oot_ms_call[0] = (oot_guest_call){ base + OOT_MS_RESIDENT_MGR, holder, 0, 0, 0, 0, NULL, 0 };
        c->next = &oot_ms_call[0];
        return c;
    }
    case MS_MGR:
        oot_ms_mgr = oot_ms_call[0].answer;
        if (!oot_ms_mgr) return oot_ms_abort("the scene has no resident actor manager");
        oot_ms_go(MS_DELETE);
        /* fall through */
    case MS_DELETE:
        if (oot_ms_frames_in > 0 && (oot_ms_call[0].answer & 1) && (oot_ms_call[1].answer & 1)) {
            if (!oot_ms_have_place) return oot_ms_abort("no player position was found before the delete");
            oot_ms_go(MS_CREATE);
            const uint64_t flag = oot_ms_u64(base + OOT_MS_CREATE_FLAG_VAR);   /* as the stock create node's enter */
            if (flag) { uint32_t f; memcpy(&f, (const void *)(uintptr_t)(flag + 0x34), 4); f |= 0x2000; memcpy((void *)(uintptr_t)(flag + 0x34), &f, 4); }
            oot_ms_call[0] = (oot_guest_call){ base + OOT_MS_CREATE, oot_ms_mgr, (uint64_t)oot_ms_child, 0, 0, 0, NULL, 0 };
            return &oot_ms_call[0];
        }
        if (!oot_ms_have_place) oot_ms_stash(oot_ms_mgr);
        oot_ms_call[0] = (oot_guest_call){ base + OOT_MS_DELETE_ADULT, oot_ms_mgr, 0, 0, 0, 0, &oot_ms_call[1], 0 };
        oot_ms_call[1] = (oot_guest_call){ base + OOT_MS_DELETE_CHILD, oot_ms_mgr, 0, 0, 0, 0, NULL, 0 };
        return &oot_ms_call[0];
    case MS_CREATE:
        if (oot_ms_call[0].answer & 1) { oot_ms_go(MS_SETTLE); return NULL; }
        oot_ms_call[0] = (oot_guest_call){ base + OOT_MS_CREATE, oot_ms_mgr, (uint64_t)oot_ms_child, 0, 0, 0, NULL, 0 };
        return &oot_ms_call[0];
    case MS_SETTLE:   /* the mod's two SeqExecuteWaitCreateActor steps: two frames for the new actor */
        if (oot_ms_frames_in < 2) return NULL;
        oot_ms_go(MS_WAKE); oot_ms_call[0].answer = 0;
        /* fall through */
    case MS_WAKE:
        if (oot_ms_frames_in > 0 && (oot_ms_call[0].answer & 1)) {
            oot_ms_go(MS_RELEASE);
            oot_ms_paused = 0; oot_ms_calm = 0;
            oot_ms_go(MS_SHOW);   /* the pause goes now; the picture when the new player's frames are calm */
            fprintf(stderr, "[model-swap] F%llu swapped\n", (unsigned long long)atomic_load(&oot_ms_frames));
            return oot_ms_pause(0);
        }
        oot_ms_call[0] = (oot_guest_call){ base + OOT_MS_WAKE, oot_ms_mgr, (uint64_t)(uintptr_t)&oot_ms_place[0], (uint64_t)(uintptr_t)&oot_ms_place[3], 0, 0, NULL, 0 };
        return &oot_ms_call[0];
    case MS_SHOW: {
        const uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW), took = oot_ms_last_ns ? now - oot_ms_last_ns : UINT64_MAX;
        oot_ms_calm = took < OOT_MS_CALM_NS ? oot_ms_calm + 1 : 0;
        if (oot_ms_calm >= OOT_MS_CALM || oot_ms_frames_in >= OOT_MS_SHOW_MAX) {
            mtl_present_hold(0);
            fprintf(stderr, "[model-swap] F%llu shown after %d more frames (%s)\n", (unsigned long long)atomic_load(&oot_ms_frames),
                    oot_ms_frames_in, oot_ms_calm >= OOT_MS_CALM ? "calm" : "at most");
            oot_ms_state = MS_IDLE;
        }
        return NULL;
    }
    default: return oot_ms_abort("unknown state");
    }
}
/* The 模型选择 page (oot_model_select.h): swap to the character it stored, at the next frame step. 0 when the hooks are
   in (the swap will run), -1 when they are not (the caller opens and closes the − menu instead). */
int oot_model_swap_request(int child) {
    if (!oot_ms_swap_on || !atomic_load(&oot_ms_hooked_frame)) return -1;
    oot_ms_child = child;
    atomic_store(&oot_ms_request, 1);
    return 0;
}

static oot_guest_call *oot_ms_frame(oot_hook_regs *r) {
    (void)r;
    atomic_fetch_add_explicit(&oot_ms_frames, 1, memory_order_relaxed);
    oot_guest_call *c = oot_ms_swap_on ? oot_ms_step() : NULL;
    if (!c && oot_ms_state == MS_IDLE) c = oot_warp_frame();   /* 瞬移 (oot_warp.h) in the frames no swap needs */
    if (oot_ms_state == MS_SHOW || oot_ms_state == MS_IDLE) oot_ms_last_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    return c;
}

static oot_guest_call *oot_ms_dispatch(oot_hook_regs *r, uint64_t stub_return) {
    const uint64_t k = (stub_return - oot_ms_stubs) / (OOT_HOOK_STUB_WORDS * 4);
    if (k == 0) return oot_ms_frame(r);
    if (k == 1) return oot_ms_holder_seen(r);
    return NULL;
}

/* Installed on the Mac (OOT_MODEL_SWAP=0 leaves it out; OOT_MODEL_SWAP_DIAG=1 adds the global search); a site whose word
   differs is left alone (logged), and the page then opens and closes the − menu as before. */
static void oot_model_swap_install(Module *m) {
    const char *e = getenv("OOT_MODEL_SWAP_DIAG"), *s = getenv("OOT_MODEL_SWAP");
    oot_ms_diag = e && *e == '1'; oot_ms_swap_on = !(s && *s == '0');   /* on by default on the Mac (OOT_MODEL_SWAP=0: the menu path) */
    if ((!oot_ms_diag && !oot_ms_swap_on) || oot_pad_in_text()) return;
    const uintptr_t b = (uintptr_t)m->base;
    const uint64_t page = (m->file_size + 0x3fff) & ~0x3fffULL, pad = oot_pad_begin(m), limit = oot_pad_end(m);
    const uint64_t body = pad + OOT_MS_BODY, stubs = pad + OOT_MS_STUBS, end = stubs + OOT_MS_COUNT * OOT_HOOK_STUB_WORDS * 4;
    if (end > limit || page + OOT_MS_FN_CELL + 8 > m->size) { fprintf(stderr, "[model-swap] no room for the hooks\n"); return; }
    for (uint64_t k = body; k < end; k++) if (m->base[k]) { fprintf(stderr, "[model-swap] stub area already in use\n"); return; }
    for (uint64_t k = page + OOT_MS_FN_CELL; k < page + OOT_MS_FN_CELL + 8; k++) if (m->base[k]) { fprintf(stderr, "[model-swap] data page cell in use\n"); return; }
    uint32_t words[OOT_HOOK_BODY_WORDS];
    const char *err = oot_hook_body(b + body, b + page, OOT_MS_FN_CELL, words);
    if (err) { fprintf(stderr, "[model-swap] %s\n", err); return; }
    memcpy(m->base + body, words, sizeof words);
    void *host = runtime_hle_wrap_named((void *)oot_ms_dispatch, "our OOT model swap hooks");
    memcpy(m->base + page + OOT_MS_FN_CELL, &host, 8);
    oot_ms_stubs = b + stubs; oot_ms_module = m;
    int installed = 0;
    for (unsigned k = 0; k < OOT_MS_COUNT; k++) {
        const oot_ms_site *h = &OOT_MS_SITES[k];
        uint32_t have, stub[OOT_HOOK_STUB_WORDS]; memcpy(&have, m->base + h->site, 4);
        if (have != h->word) { fprintf(stderr, "[model-swap] main+%#llx holds %08x, not %08x: %s left alone\n", (unsigned long long)h->site, have, h->word, h->what); continue; }
        const uint64_t at = stubs + (uint64_t)k * OOT_HOOK_STUB_WORDS * 4;
        err = oot_hook_stub(have, h->after, b + at, b + h->site, b + body, stub);
        const uint32_t to = oot_vr_b(h->site, at);
        if (err || !to) { fprintf(stderr, "[model-swap] %s: %s\n", h->what, err ? err : "out of branch range"); continue; }
        memcpy(m->base + at, stub, sizeof stub);
        memcpy(m->base + h->site, &to, 4);
        if (k == 0) { atomic_store(&oot_ms_hooked_frame, 1); oot_warp_install(m); }
        installed++;
    }
    fprintf(stderr, "[model-swap] %d hooks (the swap %s, the global search %s)\n", installed, oot_ms_swap_on ? "on" : "off", oot_ms_diag ? "on" : "off");
}
