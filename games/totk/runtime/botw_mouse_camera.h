/* Mac BotW direct mouse camera (rebased from PR #2231 by @xiaoTN).
   Feed relative mouse motion to the game's camera actions after stick shaping,
   using the frame ratio that the actions multiply their turn by. The game still owns the camera
   pose, collisions, aiming speeds and transitions.
   Camera sites and axis scaling: https://github.com/Ctrl-Arnav/BreathWindRecomp/blob/main/tools/patches.py */
#pragma once
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    MOUSE_CAMERA_PAGE_OFFSET = 0x100,
    MOUSE_FRAME = 0, MOUSE_STICK = 1, MOUSE_CHASE = 4, MOUSE_SURF = 6, MOUSE_WAKEBOARD = 8,
    MOUSE_AIM = 10, MOUSE_ITEM = 12, MOUSE_REVERSE_X = 13, MOUSE_REVERSE_Y = 14,
};

typedef struct {
    _Atomic uint64_t motion;
    _Atomic uint32_t read, reverse_x, reverse_y;
    float pitch_scale;
} BotwMouseCameraPage;

enum {
    MOUSE_MOTION_SLOT = MOUSE_CAMERA_PAGE_OFFSET + offsetof(BotwMouseCameraPage, motion),
    MOUSE_READ_SLOT = MOUSE_CAMERA_PAGE_OFFSET + offsetof(BotwMouseCameraPage, read),
    MOUSE_REVERSE_X_SLOT = MOUSE_CAMERA_PAGE_OFFSET + offsetof(BotwMouseCameraPage, reverse_x),
    MOUSE_REVERSE_Y_SLOT = MOUSE_CAMERA_PAGE_OFFSET + offsetof(BotwMouseCameraPage, reverse_y),
    MOUSE_PITCH_SLOT = MOUSE_CAMERA_PAGE_OFFSET + offsetof(BotwMouseCameraPage, pitch_scale),
};

_Static_assert(MOUSE_CAMERA_PAGE_OFFSET >= 0x100,
               "mouse camera fields must sit at data_page + 0x100 or higher");
_Static_assert((MOUSE_MOTION_SLOT & 7) == 0 && (MOUSE_READ_SLOT & 3) == 0 &&
               (MOUSE_REVERSE_X_SLOT & 3) == 0 && (MOUSE_REVERSE_Y_SLOT & 3) == 0 &&
               (MOUSE_PITCH_SLOT & 3) == 0,
               "mouse camera data-page slots must match ARM64 load/store alignment");

#ifdef GAME_BOTW190
enum {
    MOUSE_CAMERA_PAUSE_STATE = 0x1e1611cu,
};
_Static_assert(MOUSE_CAMERA_PAGE_OFFSET >= FOV_GAME_SLOT + sizeof(float) &&
               MOUSE_CAMERA_PAGE_OFFSET >= FOV_FACTOR_SLOT + sizeof(float),
               "mouse camera must have its own space after the FOV fields");
_Static_assert(MOUSE_CAMERA_PAGE_OFFSET >= BOTW_PHYS_TICK_TABLE + BOTW_PHYS_WORLDS * sizeof(BotwPhysTickSlot),
               "mouse camera must have its own space after the Havok deactivation table");
_Static_assert(MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage) <= 0x1000,
               "mouse camera fields must precede the font table");
#elif defined(GAME_BOTW2)
enum {
    MOUSE_CAMERA_PAUSE_STATE = 0x1f01b44u,
    BW2_MOUSE_CAMERA_VENEER_WORDS = 84,   /* 10 + 9 + 3*11 + 2*10 + 2*6 = 84 words (336 bytes) */
};
_Static_assert(MOUSE_CAMERA_PAGE_OFFSET >= 0x100,
               "bw2 mouse camera must sit at data_page + 0x100 or higher (after FOV +0x48 and phys_tick +0x80..0xff)");
_Static_assert(MOUSE_CAMERA_PAGE_OFFSET + sizeof(BotwMouseCameraPage) <= 0x4000,
               "bw2 mouse camera fields must fit within the 16 KiB data page");
#endif

/* Weak fallbacks so standalone patch probes link without gamepad.m, threads.c, or hle_stack.c;
   the full runtime supplies strong definitions. */
__attribute__((weak)) int runtime_mouse_enabled(void) { return 0; }
__attribute__((weak)) uint64_t runtime_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
__attribute__((weak)) void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }

static BotwMouseCameraPage *mouse_camera_page;
static uint32_t *mouse_camera_pause;
static _Atomic int mouse_camera_active;
static pthread_mutex_t mouse_camera_lock = PTHREAD_MUTEX_INITIALIZER;
static double mouse_camera_x, mouse_camera_y;
static uint64_t mouse_camera_last_read;

int runtime_botw_mouse_camera_active(void) {
    return atomic_load_explicit(&mouse_camera_active, memory_order_relaxed);
}

int runtime_botw_mouse_camera_move(double dx, double dy, int sensitivity, int invert_y) {
    if (!runtime_botw_mouse_camera_active()) return 0;
    if (!isfinite(dx) || !isfinite(dy)) return 1;
    const double degrees_per_point = 0.09 * sensitivity / 50.0;
    pthread_mutex_lock(&mouse_camera_lock);
    mouse_camera_x += dx * degrees_per_point;
    mouse_camera_y += dy * (invert_y ? degrees_per_point : -degrees_per_point);
    pthread_mutex_unlock(&mouse_camera_lock);
    return 1;
}

void runtime_botw_mouse_camera_reset(void) {
    if (!mouse_camera_page) return;
    pthread_mutex_lock(&mouse_camera_lock);
    mouse_camera_x = mouse_camera_y = 0;
    atomic_store_explicit(&mouse_camera_page->motion, 0, memory_order_release);
    pthread_mutex_unlock(&mouse_camera_lock);
}

static void botw_mouse_camera_frame(float ratio) {
    uint64_t now = runtime_now_ns();
    pthread_mutex_lock(&mouse_camera_lock);
    if (atomic_exchange_explicit(&mouse_camera_page->read, 0, memory_order_relaxed))
        mouse_camera_last_read = now;
    /* The map and motion puzzles still use the usual stick and gyro paths. A few frames of
       grace keep the routes stable when a camera action skips reading its input. */
    int active = runtime_mouse_enabled() &&
                 !__atomic_load_n(mouse_camera_pause, __ATOMIC_RELAXED) &&
                 mouse_camera_last_read && now - mouse_camera_last_read < 80000000;
    float input[2] = {0, 0};
    if (active && (mouse_camera_x || mouse_camera_y)) {
        const double yaw_per_tilt = 1.6 * 1.78;
        const double scale = 1.0 / (yaw_per_tilt * fmaxf(ratio, 0.05f));
        int reverse_x = atomic_load_explicit(&mouse_camera_page->reverse_x, memory_order_relaxed) & 1;
        int reverse_y = atomic_load_explicit(&mouse_camera_page->reverse_y, memory_order_relaxed) & 1;
        if (mouse_camera_x) input[0] = (float)(mouse_camera_x * (reverse_x ? -scale : scale));
        if (mouse_camera_y) input[1] = (float)(mouse_camera_y * (reverse_y ? -scale : scale) * 1.78);
    }
    uint64_t packed;
    memcpy(&packed, input, sizeof packed);
    mouse_camera_x = mouse_camera_y = 0;
    atomic_store_explicit(&mouse_camera_page->motion, packed, memory_order_release);
    atomic_store_explicit(&mouse_camera_active, active, memory_order_relaxed);
    pthread_mutex_unlock(&mouse_camera_lock);
}

#ifdef GAME_BOTW190
/* Breath of the Wild 1.9.0 direct mouse camera sites (PR #2231 by @xiaoTN):
   - VFR::calc (main+0x151d494): call host after ratio (+0x3c) is stored
   - Camera stick input (main+0x0d57fe0): return mouse motion directly when non-zero
   - Chase / shield-surfing / wakeboarding pitch (main+0x0bf5334, 0x0c1a52c, 0x0c22104): linear pitch
   - Bow / scope and held-item aiming (main+0x0bf0bfc, 0x0bf2c0c): use horizontal scale for vertical
   - Axis inversion getters (main+0x0d17024, 0x0d1703c -> 0x0d35af0, 0x0d35b10): record reverse flags */
static const struct { uint32_t off, original; } botw190_mouse_camera_sites[] = {
    {0x151d494u, 0xb9407a68u}, /* VFR has just set the frame ratio */
    {0x0d57fe0u, 0xd100c3ffu}, /* Camera stick input, writes a Vector2f to x0 */
    {0x0d57fe4u, 0xfd000be8u},
    {0x0bf5330u, 0x1e200801u}, {0x0bf5334u, 0x1e208803u}, /* chase pitch */
    {0x0c1a528u, 0x1e200801u}, {0x0c1a52cu, 0x1e208803u}, /* shield surfing */
    {0x0c22100u, 0x1e200801u}, {0x0c22104u, 0x1e208803u}, /* wakeboarding */
    {0x0bf0becu, 0xf9416668u}, {0x0bf0bfcu, 0xbd400101u}, /* bow / scope scale */
    {0x0bf2c04u, 0xf9415e68u}, {0x0bf2c0cu, 0xbd400101u}, /* held item scale */
    {0x0d17024u, 0x94007ab3u}, {0x0d1703cu, 0x94007ab5u}, /* game axis inversion */
};

static void botw_mouse_camera_install(Module *m) {
    const char *option = getenv("TOTK_MOUSE_DIRECT");
    if (ios_code() || vr_labo_enabled() || (option && !strcmp(option, "0"))) return;
    for (size_t i = 0; i < sizeof botw190_mouse_camera_sites / sizeof *botw190_mouse_camera_sites; i++) {
        uint32_t off = botw190_mouse_camera_sites[i].off;
        if (off + 4 > m->text_end ||
            memcmp(m->base + off, &botw190_mouse_camera_sites[i].original, 4)) {
            fprintf(stderr, "[botw] direct mouse camera disabled: unexpected instruction at main+%#x\n", off);
            return;
        }
    }

    /* Branch veneers. Within the camera action, keep x16/x17 and NZCV intact. At the
       stick entry they are caller-saved. Only the VFR veneer calls the host. */
    const uint32_t load_motion = 0xf9400211u | ((MOUSE_MOTION_SLOT / 8) << 10); /* ldr x17,[x16,#motion] */
    uint32_t stick[] = {
        0, 0x52800031u, 0xb9000211u | ((MOUSE_READ_SLOT / 4) << 10), /* adrp; mov w17,#1; str w17,[x16,#read] */
        load_motion, 0xb4000071u,                /* load motion; cbz x17, original */
        0xf9000011u, 0xd65f03c0u,                /* str x17,[x0]; ret */
        0xd100c3ffu, 0,                          /* original: sub sp,sp,#0x30; b resume */
    };
    uint32_t frame[] = {
        0xf81f0ffeu, 0xbd403e60u, 0x580000d0u, 0xd63f0200u, /* save LR; ldr s0,[x19,#0x3c]; ldr/blr host */
        0xf84107feu, 0xb9407a68u, 0, 0xd503201fu,            /* restore LR; ldr w8,[x19,#0x78]; b resume */
        0, 0,                                               /* host wrapper address */
    };
    uint32_t pitch[] = {
        0xa9bf47f0u, 0, load_motion, 0xb40000b1u, /* save x16/x17; adrp; load motion; cbz original */
        0xbd400201u | ((MOUSE_PITCH_SLOT / 4) << 10), /* ldr s1,[x16,#pitch_scale] */
        0x1e210801u, 0x1e204023u, 0x14000002u,   /* fmul s1,s0,s1; fmov s3,s1; b restore */
        0x1e208803u, 0xa8c147f0u, 0,             /* original fnmul; restore x16/x17; b resume */
    };
    uint32_t aim[] = {
        0xa9bf47f0u, 0, load_motion, 0xb4000091u,
        0, 0xbd400221u, 0x14000002u,              /* load the horizontal scale through x19; b restore */
        0xbd400101u, 0xa8c147f0u, 0,              /* original ldr s1,[x8]; restore; b resume */
    };
    uint32_t reverse[] = {
        0xf81f0ffeu, 0, 0,                        /* save LR; bl original getter; adrp x16,page */
        0, 0xf84107feu, 0xd65f03c0u,              /* store w0 into the corresponding axis field; restore LR; ret */
    };

    /* Split across two free executable spans so nothing collides with phys_tick (+0x160..+0x260),
       emit_wait (+0x260..+0x288), kf_angle (+0x300), font_typing (+0..+0x5c) or capture_res (+0x60..+0xe4):
       - frame + stick (76 B) in text padding at +0x290..+0x2dc (112 B window before +0x300);
       - 3*pitch + 2*aim + 2*reverse (260 B) in the patch-area tail at +0xf0..+0x1f4 (304 B window before data). */
    const uint64_t text_slot = ((m->text_end + 15) & ~15ULL) + 0x290;
    const uint64_t text_slot_end = ((m->text_end + 15) & ~15ULL) + 0x300;
    const uint64_t text_page_end = (m->text_end + 0xfff) & ~0xfffULL;
    const uint64_t data = (m->file_size + 0x3fff) & ~0x3fffULL;
    const uint64_t tail_slot = ((m->file_size + 15) & ~15ULL) + 0xf0;
    const size_t text_size = sizeof frame + sizeof stick;
    const size_t tail_size = 3 * sizeof pitch + 2 * sizeof aim + 2 * sizeof reverse;
    if (data + 0x4000 != m->size ||
        text_slot + text_size > text_slot_end || text_slot + text_size > text_page_end ||
        tail_slot < m->patch_off || tail_slot + tail_size > data ||
        MOUSE_CAMERA_PAUSE_STATE + 4 > m->patch_off) {
        fprintf(stderr, "[botw] direct mouse camera disabled: module layout\n");
        return;
    }
    for (size_t i = 0; i < text_size; i++) {
        if (m->base[text_slot + i]) {
            fprintf(stderr, "[botw] direct mouse camera disabled: text veneer padding is occupied\n");
            return;
        }
    }
    for (size_t i = 0; i < tail_size; i++) {
        if (m->base[tail_slot + i]) {
            fprintf(stderr, "[botw] direct mouse camera disabled: patch-tail veneer padding is occupied\n");
            return;
        }
    }
    for (size_t i = 0; i < sizeof(BotwMouseCameraPage); i++) {
        if (m->base[data + MOUSE_CAMERA_PAGE_OFFSET + i]) {
            fprintf(stderr, "[botw] direct mouse camera disabled: data-page slot is occupied\n");
            return;
        }
    }

    const uintptr_t base = (uintptr_t)m->base;
    mouse_camera_page = (void *)(m->base + data + MOUSE_CAMERA_PAGE_OFFSET);
    mouse_camera_page->pitch_scale = (1.6f * 1.78f) / (2.0892f * 1.78f);
    mouse_camera_pause = (void *)(m->base + MOUSE_CAMERA_PAUSE_STATE);
    mouse_camera_last_read = 0;
    uintptr_t host = (uintptr_t)runtime_hle_wrap_named((void *)botw_mouse_camera_frame, "BotW mouse camera frame");
    memcpy(frame + 8, &host, sizeof host);

    uint64_t at = text_slot, site = botw190_mouse_camera_sites[MOUSE_FRAME].off;
    frame[6] = branch_to(at + 24, site + 4);
    put_words(m, at, frame, sizeof frame / 4, "mouse camera frame");
    put_word(m, site, branch_to(site, at), "mouse camera frame");
    at += sizeof frame;

    site = botw190_mouse_camera_sites[MOUSE_STICK].off;
    stick[0] = adrp_reg(16, base + at, base + data);
    stick[8] = branch_to(at + 32, site + 4);
    put_words(m, at, stick, sizeof stick / 4, "mouse camera read");
    put_word(m, site, branch_to(site, at), "mouse camera read");

    at = tail_slot;
    const unsigned pitch_sites[] = {MOUSE_CHASE, MOUSE_SURF, MOUSE_WAKEBOARD};
    for (unsigned i = 0; i < sizeof pitch_sites / sizeof *pitch_sites; i++) {
        site = botw190_mouse_camera_sites[pitch_sites[i]].off;
        pitch[1] = adrp_reg(16, base + at + 4, base + data);
        pitch[10] = branch_to(at + 40, site + 4);
        put_words(m, at, pitch, sizeof pitch / 4, "mouse camera pitch");
        put_word(m, site, branch_to(site, at), "mouse camera pitch");
        at += sizeof pitch;
    }
    const unsigned aim_sites[] = {MOUSE_AIM, MOUSE_ITEM};
    for (unsigned i = 0; i < sizeof aim_sites / sizeof *aim_sites; i++) {
        site = botw190_mouse_camera_sites[aim_sites[i]].off;
        aim[1] = adrp_reg(16, base + at + 4, base + data);
        aim[4] = i ? 0xf9416271u : 0xf9416a71u; /* ldr x17,[x19,#0x2c0 or #0x2d0] */
        aim[9] = branch_to(at + 36, site + 4);
        put_words(m, at, aim, sizeof aim / 4, "mouse aim scale");
        put_word(m, site, branch_to(site, at), "mouse aim scale");
        at += sizeof aim;
    }
    const uint64_t getters[] = {0x0d35af0, 0x0d35b10};
    for (unsigned i = 0; i < 2; i++) {
        site = botw190_mouse_camera_sites[MOUSE_REVERSE_X + i].off;
        reverse[1] = branch_to(at + 4, getters[i]) | 0x80000000u;
        reverse[2] = adrp_reg(16, base + at + 8, base + data);
        reverse[3] = 0xb9000200u | (((i ? MOUSE_REVERSE_Y_SLOT : MOUSE_REVERSE_X_SLOT) / 4) << 10);
        put_words(m, at, reverse, sizeof reverse / 4, "mouse camera inversion");
        put_word(m, site, branch_to(site, at) | 0x80000000u, "mouse camera inversion");
        at += sizeof reverse;
    }
    fprintf(stderr, "[botw] direct mouse camera installed (TOTK_MOUSE_DIRECT=0: stick input)\n");
}
#elif defined(GAME_BOTW2)
/* Breath of the Wild NS2 (1.9.0 Switch 2 Edition) direct mouse camera:
   Counterparts of all 15 BotW 1.9.0 text sites + BSS pause state (verified against unmodified bw2 main.elf):
   - VFR::calc (main+0x13cc998): call host after ratio (+0x3c) is stored; original ldr w8, [x19, #0xa8]
   - Camera stick input (main+0x09ff660): entry has pacibsp before sub sp, #0x30 / str d8, [sp, #0x10]
   - Chase / shield-surfing / wakeboarding pitch (main+0x088a350, 0x08b039c, 0x08b8188): fnmul s2, s0, s0
   - Bow / scope and held-item aiming (main+0x0885b1c, 0x0887b9c): horizontal scales at [x19, #0x2d0] / #0x2c0
   - Axis inversion getters (main+0x09bc7bc, 0x09bc7d4 -> 0x09db650, 0x09db670): record reverse_x / reverse_y
   - BSS pause state (main+0x1f01b44): active pause bitmask read by isPaused (main+0x09eca74) */
static void bw2_patch_mouse_camera(Module *m, uint64_t page, uint64_t stub) {
    if (bw2_off("TOTK_MOUSE_DIRECT")) {
        fprintf(stderr, "[totk] " EDITION_NAME ": direct mouse camera off (TOTK_MOUSE_DIRECT=0): stick input\n");
        return;
    }
    enum {
        BW2_MC_FRAME = 0x13cc998u,
        BW2_MC_STICK = 0x09ff660u,
        BW2_MC_CHASE = 0x088a350u,
        BW2_MC_SURF = 0x08b039cu,
        BW2_MC_WAKEBOARD = 0x08b8188u,
        BW2_MC_AIM = 0x0885b1cu,
        BW2_MC_ITEM = 0x0887b9cu,
        BW2_MC_REVERSE_X = 0x09bc7bcu,
        BW2_MC_REVERSE_Y = 0x09bc7d4u,
        BW2_MC_GETTER_X = 0x09db650u,
        BW2_MC_GETTER_Y = 0x09db670u,
    };
    const uint64_t v_frame = stub;
    const uint64_t v_stick = v_frame + 10 * 4;
    const uint64_t v_chase = v_stick + 9 * 4;
    const uint64_t v_surf = v_chase + 11 * 4;
    const uint64_t v_wake = v_surf + 11 * 4;
    const uint64_t v_aim = v_wake + 11 * 4;
    const uint64_t v_item = v_aim + 10 * 4;
    const uint64_t v_rev_x = v_item + 10 * 4;
    const uint64_t v_rev_y = v_rev_x + 6 * 4;

    const EditionWord words[] = {
        {BW2_MC_FRAME,      0xb940aa68u /* ldr w8, [x19, #0xa8] */,     edition_branch(BW2_MC_FRAME, v_frame)},
        {BW2_MC_STICK,      0xd503237fu /* pacibsp */,                  edition_branch(BW2_MC_STICK, v_stick)},
        {0x09ff664u,        0xd100c3ffu /* sub sp, sp, #0x30 */,        0xd100c3ffu},
        {0x09ff668u,        0xfd000be8u /* str d8, [sp, #0x10] */,      0xfd000be8u},
        {0x088a34cu,        0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {BW2_MC_CHASE,      0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(BW2_MC_CHASE, v_chase)},
        {0x08b0398u,        0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {BW2_MC_SURF,       0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(BW2_MC_SURF, v_surf)},
        {0x08b8184u,        0x1e200801u /* fmul s1, s0, s0 */,          0x1e200801u},
        {BW2_MC_WAKEBOARD,  0x1e208802u /* fnmul s2, s0, s0 */,         edition_branch(BW2_MC_WAKEBOARD, v_wake)},
        {0x0885b0cu,        0xf9416668u /* ldr x8, [x19, #0x2c8] */,    0xf9416668u},
        {BW2_MC_AIM,        0xbd400101u /* ldr s1, [x8] */,             edition_branch(BW2_MC_AIM, v_aim)},
        {0x0887b94u,        0xf9415e68u /* ldr x8, [x19, #0x2b8] */,    0xf9415e68u},
        {BW2_MC_ITEM,       0xbd400101u /* ldr s1, [x8] */,             edition_branch(BW2_MC_ITEM, v_item)},
        {BW2_MC_REVERSE_X,  0x94007ba5u /* bl main+0x9db650 */,         edition_branch(BW2_MC_REVERSE_X, v_rev_x) | 0x80000000u},
        {BW2_MC_REVERSE_Y,  0x94007ba7u /* bl main+0x9db670 */,         edition_branch(BW2_MC_REVERSE_Y, v_rev_y) | 0x80000000u},
        {BW2_MC_GETTER_X,   0x9000a748u /* adrp x8, main+0x1ec3000 */,  0x9000a748u},
        {BW2_MC_GETTER_Y,   0x9000a748u /* adrp x8, main+0x1ec3000 */,  0x9000a748u},
    };
    const unsigned nwords = (unsigned)(sizeof words / sizeof *words);

    /* Minimal synthetic test images (e.g. test_bw2_patches.c) leave unexercised regions zero-filled;
       any real image (or any partial mismatch) populates these sites and must pass edition_check(). */
    int any_present = 0;
    for (unsigned i = 0; i < nwords; i++) {
        uint32_t w = 0;
        if (words[i].off + 4 <= m->text_end) memcpy(&w, m->base + words[i].off, 4);
        if (w) { any_present = 1; break; }
    }
    if (!any_present) return;

    edition_check(m, words, nwords, EDITION_NAME ": direct mouse camera code differs from verified 1.9.0");
    if (MOUSE_CAMERA_PAUSE_STATE + 4 > m->patch_off)
        runtime_fail(EDITION_NAME ": direct mouse camera pause state outside module BSS");
    for (size_t i = 0; i < sizeof(BotwMouseCameraPage); i++)
        if (m->base[page + MOUSE_CAMERA_PAGE_OFFSET + i])
            runtime_fail(EDITION_NAME ": direct mouse camera data-page slot in use");

    const uintptr_t base = (uintptr_t)m->base;
    const uint32_t load_motion = 0xf9400211u | ((MOUSE_MOTION_SLOT / 8) << 10); /* ldr x17, [x16, #motion] */
    uint32_t code[BW2_MOUSE_CAMERA_VENEER_WORDS];
    unsigned pos = 0;

    /* frame veneer (10 words): save LR, load VFR ratio [x19, #0x3c], call host, restore LR, original ldr w8,[x19,#0xa8], b resume */
    uintptr_t host = (uintptr_t)runtime_hle_wrap_named((void *)botw_mouse_camera_frame, "BotW2 mouse camera frame");
    uint32_t frame[10] = {
        0xf81f0ffeu, 0xbd403e60u, 0x580000d0u, 0xd63f0200u,
        0xf84107feu, 0xb940aa68u, edition_branch(v_frame + 24, BW2_MC_FRAME + 4), 0xd503201fu,
        0, 0,
    };
    memcpy(frame + 8, &host, sizeof host);
    memcpy(code + pos, frame, sizeof frame); pos += 10;

    /* stick veneer (9 words): mark read=1; if motion != 0 store [x0] and ret (unsigned LR); else pacibsp and b resume */
    uint32_t stick[9] = {
        edition_adrp(16, base + v_stick, base + page),
        0x52800031u, 0xb9000211u | ((MOUSE_READ_SLOT / 4) << 10),
        load_motion, 0xb4000071u,
        0xf9000011u, 0xd65f03c0u,
        0xd503237fu, edition_branch(v_stick + 32, BW2_MC_STICK + 4),
    };
    memcpy(code + pos, stick, sizeof stick); pos += 9;

    /* pitch veneers (3 x 11 words): linear s0 * pitch_scale into s1 and s2 when motion != 0, else original fnmul s2, s0, s0 */
    const uint64_t pitch_sites[3] = {BW2_MC_CHASE, BW2_MC_SURF, BW2_MC_WAKEBOARD};
    const uint64_t pitch_stubs[3] = {v_chase, v_surf, v_wake};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t pitch[11] = {
            0xa9bf47f0u, edition_adrp(16, base + pitch_stubs[i] + 4, base + page), load_motion, 0xb40000b1u,
            0xbd400201u | ((MOUSE_PITCH_SLOT / 4) << 10),
            0x1e210801u, 0x1e204022u /* fmov s2, s1 */, 0x14000002u,
            0x1e208802u /* fnmul s2, s0, s0 */, 0xa8c147f0u, edition_branch(pitch_stubs[i] + 40, pitch_sites[i] + 4),
        };
        memcpy(code + pos, pitch, sizeof pitch); pos += 11;
    }

    /* aim / item scale veneers (2 x 10 words): use horizontal scale [x19, #0x2d0 / #0x2c0] when motion != 0 */
    const uint64_t aim_sites[2] = {BW2_MC_AIM, BW2_MC_ITEM};
    const uint64_t aim_stubs[2] = {v_aim, v_item};
    const uint32_t aim_horiz[2] = {0xf9416a71u /* ldr x17, [x19, #0x2d0] */, 0xf9416271u /* ldr x17, [x19, #0x2c0] */};
    for (unsigned i = 0; i < 2; i++) {
        uint32_t aim[10] = {
            0xa9bf47f0u, edition_adrp(16, base + aim_stubs[i] + 4, base + page), load_motion, 0xb4000091u,
            aim_horiz[i], 0xbd400221u, 0x14000002u,
            0xbd400101u, 0xa8c147f0u, edition_branch(aim_stubs[i] + 36, aim_sites[i] + 4),
        };
        memcpy(code + pos, aim, sizeof aim); pos += 10;
    }

    /* reverse X / Y veneers (2 x 6 words): call original getter, save w0 to data page, return w0 unchanged */
    const uint64_t rev_getters[2] = {BW2_MC_GETTER_X, BW2_MC_GETTER_Y};
    const uint64_t rev_stubs[2] = {v_rev_x, v_rev_y};
    const uint32_t rev_slots[2] = {MOUSE_REVERSE_X_SLOT, MOUSE_REVERSE_Y_SLOT};
    for (unsigned i = 0; i < 2; i++) {
        uint32_t rev[6] = {
            0xf81f0ffeu, edition_branch(rev_stubs[i] + 4, rev_getters[i]) | 0x80000000u,
            edition_adrp(16, base + rev_stubs[i] + 8, base + page),
            0xb9000200u | ((rev_slots[i] / 4) << 10),
            0xf84107feu, 0xd65f03c0u,
        };
        memcpy(code + pos, rev, sizeof rev); pos += 6;
    }

    edition_place(m, stub, code, sizeof code, EDITION_NAME ": direct mouse camera veneer space in use");

    mouse_camera_page = (void *)(m->base + page + MOUSE_CAMERA_PAGE_OFFSET);
    mouse_camera_page->pitch_scale = (1.6f * 1.78f) / (2.0892f * 1.78f);
    mouse_camera_pause = (void *)(m->base + MOUSE_CAMERA_PAUSE_STATE);
    mouse_camera_last_read = 0;
    atomic_store_explicit(&mouse_camera_active, 0, memory_order_relaxed);
    edition_write(m, words, nwords);
    fprintf(stderr, "[totk] " EDITION_NAME ": direct mouse camera installed (data +%#x, veneer +%#llx..+%#llx; TOTK_MOUSE_DIRECT=0: stick input)\n",
            MOUSE_CAMERA_PAGE_OFFSET, (unsigned long long)stub, (unsigned long long)(stub + sizeof code));
}
#endif
