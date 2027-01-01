/* Breath of the Wild 1.9.0 (CD57B23FA4BBAD65) RX-safe iOS build-time toggleable veneers for the four MacNativeGames
   built-in cheats (make_mng_cheats.py, PR #2722):
     bit 0 (0x1): Equipment Never Wears Out       (main+0x7b09e4, main+0x7b09f8)
     bit 1 (0x2): Invincible Including Ice Water  (main+0xcc7174, main+0xcc4e70, main+0xcc4e50)
     bit 2 (0x4): Infinite Stamina                (main+0xcc7430)
     bit 3 (0x8): Infinite Arrows                 (main+0xd939c0)

   On iOS (TARGET_OS_IPHONE), guest code pages [0, page_up(text_end)) are signed R-X pages mapped from __TOTKX and
   cannot be modified at runtime. Instead, during build-time export (TOTK_EXPORT_IOS / export-ios), each cheat site is
   patched once to branch to a self-contained veneer placed in main's unused text-end padding (STUB_BASE + 0x70 .. +0x15f,
   240 bytes = 60 instructions). At runtime on device (CODE_PATCHED_AT_BUILD), the embedded RX words are only verified,
   and every veneer atomically reads a 32-bit bitmask at main trailing data page + 0x60 (default 0 = all OFF). Toggling
   any cheat via runtime_botw190_ios_cheat_set() or TOTK_BOTW_CHEATS only updates that writable data-page word.

   Register / flag / stack safety across all 7 sites:
   - Every veneer preserves x0..x30, v0..v31, and NZCV flags (`stp`, `str`, `adrp`, `add`, `ldr`, `tbnz`, `ldp`, `b`
     never alter NZCV).
   - Durability sites 0x7b09e4 (`mov x1, x0` -> `add x1, sp, #8`) and 0x7b09f8 (`mov w21, w0` -> `mov w21, wzr`) form
     a single call-consistent pair across the straight-line virtual call sequence 0x7b09e4..0x7b09f8: site 0 allocates
     a 16-byte stack frame (`stp x16, x17, [sp, #-32]!`), latches the loaded mask at `[new_sp, #0]` while zeroing the
     scratch life word at `[new_sp, #8]`, restores x16/x17 leaving `sp = new_sp` (16-byte aligned), and executes either
     `mov x1, x0` (OFF) or `add x1, sp, #8` (ON). Site 1 saves/restores x17 in the now-dead `[new_sp, #8]` scratch slot,
     follows ONLY the latched mask at `[new_sp, #0]` (ignoring mid-call toggles), and pops the 16-byte frame (`add sp, sp, #16`).
   - Site 0xcc4e50 (`bl main+0xb952b8` -> `nop`) restores sp/x16/x17 BEFORE setting `x30 = base + 0xcc4e54` via
     `adrp x30` + `add x30` and tail-branching `b main+0xb952b8` on the OFF path (so the callee observes the exact
     retail return address 0xcc4e54 and returns directly there), and skips the call with `x30` untouched on the ON path.
   - Sites 0xcc7174 (`str w19, [x0]`), 0xcc4e70 (`str w25, [x21]`), and 0xcc7430 (`str s8, [x19, #0xa4]`) neither read
     nor modify sp/x16/x17, so the veneer skips the store on bit=1 before the shared `ldp`/`b` epilogue.
   - Site 0xd939c0 (`sub w8, w9, w22` -> `sub w8, w9, #0`, non-flag-setting) neither reads nor modifies sp/x16/x17 and
     shares the `ldp`/`b` epilogue.

   Non-overlap guarantees (BotW 1.9.0 text_end = 0x15a1c64, STUB_BASE = 0x15a1c70, 4 KiB page end = 0x15a2000):
   - Text padding +0x70..+0x15f (240 B) stays clear of blend_first_step (+0x50..+0x67), kf_angle (+0x300..+0x337),
     and even Mac-only fov (+0x20..+0x4b), phys_tick (+0x160..+0x25f), emit_wait (+0x260..+0x287), arrow_gravity
     (+0x340..+0x353), and sound_frame (+0x360..+0x373); VR camera (+0x80) and 5K heap (+0x100) are Mac-only.
   - Data page +0x60 (4 B) stays clear of frame_step (+0x00), render/output (+0x10/+0x28), ultrawide (+0x20),
     FOV (+0x48/+0x4c), phys_tick (+0x80..+0xff), and font table (+0x1000..+0x3fff).
   - None of the 7 instruction sites overlap any entry in botw_pchtxt_sites.h or patch_nso.py.

   Self-contained header (standard C11 only) so standalone probes (tests/test_botw190_ios_cheats.py) can include it. */
#pragma once

#include <ctype.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

enum {
    BOTW190_IOS_CHEAT_DURABILITY = 1u << 0,
    BOTW190_IOS_CHEAT_INVINCIBLE = 1u << 1,
    BOTW190_IOS_CHEAT_STAMINA    = 1u << 2,
    BOTW190_IOS_CHEAT_ARROWS     = 1u << 3,
    BOTW190_IOS_CHEAT_ALL        = 0x0fu,

    BOTW190_IOS_CHEATS_SLOT       = 0x60u,
    BOTW190_IOS_CHEATS_STUB_SKIP  = 0x70u,
    BOTW190_IOS_CHEATS_STUB_WORDS = 60u,
    BOTW190_IOS_CHEATS_STUB_BYTES = BOTW190_IOS_CHEATS_STUB_WORDS * 4u,
    BOTW190_IOS_CHEATS_SITE_COUNT = 7u,

    BOTW190_IOS_ICE_WATER_TARGET  = 0xb952b8u,   /* decoded BL target of retail 0x97fb411a at main+0xcc4e50 */
};

typedef enum {
    BOTW190_IOS_VENEER_NOP_SKIP  = 0,   /* 7 words (28 B) */
    BOTW190_IOS_VENEER_SWAP_REG  = 1,   /* 9 words (36 B) */
    BOTW190_IOS_VENEER_DUR_ENTRY = 2,   /* 11 words (44 B): latch bit 0 on 16B stack frame + zero scratch */
    BOTW190_IOS_VENEER_DUR_EXIT  = 3,   /* 9 words (36 B): follow latched bit 0 + pop 16B stack frame */
    BOTW190_IOS_VENEER_BL_SKIP   = 4,   /* 10 words (40 B): OFF sets LR=off+4 and tail-branches B target */
} Botw190IosVeneerKind;

typedef struct {
    uint32_t off;
    uint32_t retail;
    uint32_t cheat;
    uint8_t  bit;
    uint8_t  kind;
    uint16_t stub_word;
    const char *name;
} Botw190IosCheatSite;

static const Botw190IosCheatSite botw190_ios_cheat_sites[BOTW190_IOS_CHEATS_SITE_COUNT] = {
    {0x7b09e4u, 0xaa0003e1u, 0x910023e1u, 0u, BOTW190_IOS_VENEER_DUR_ENTRY,  0u, "durability: scratch life ptr"},
    {0x7b09f8u, 0x2a0003f5u, 0x2a1f03f5u, 0u, BOTW190_IOS_VENEER_DUR_EXIT,  11u, "durability: unchanged return"},
    {0xcc7174u, 0xb9000013u, 0xd503201fu, 1u, BOTW190_IOS_VENEER_NOP_SKIP,  20u, "invincible: hp write 1"},
    {0xcc4e70u, 0xb90002b9u, 0xd503201fu, 1u, BOTW190_IOS_VENEER_NOP_SKIP,  27u, "invincible: hp write 2"},
    {0xcc4e50u, 0x97fb411au, 0xd503201fu, 1u, BOTW190_IOS_VENEER_BL_SKIP,   34u, "invincible: ice-water damage call"},
    {0xcc7430u, 0xbd00a668u, 0xd503201fu, 2u, BOTW190_IOS_VENEER_NOP_SKIP,  44u, "stamina: drain store"},
    {0xd939c0u, 0x4b160128u, 0x51000128u, 3u, BOTW190_IOS_VENEER_SWAP_REG,  51u, "arrows: count subtract"},
};

static inline uint64_t botw190_ios_cheats_stub_at(uint64_t text_end) {
    return ((text_end + 15u) & ~15ULL) + BOTW190_IOS_CHEATS_STUB_SKIP;
}

static inline unsigned botw190_ios_veneer_words(uint8_t kind) {
    switch (kind) {
    case BOTW190_IOS_VENEER_NOP_SKIP:  return 7u;
    case BOTW190_IOS_VENEER_SWAP_REG:  return 9u;
    case BOTW190_IOS_VENEER_DUR_ENTRY: return 11u;
    case BOTW190_IOS_VENEER_DUR_EXIT:  return 9u;
    case BOTW190_IOS_VENEER_BL_SKIP:   return 10u;
    default:                           return 0u;
    }
}

static inline uint32_t botw190_ios_branch(uint64_t site_off, uint64_t target_off, int link) {
    int64_t delta = (int64_t)target_off - (int64_t)site_off;
    if ((delta & 3) || delta < -(1 << 27) || delta >= (1 << 27)) return 0u;
    return (link ? 0x94000000u : 0x14000000u) | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}

static inline uint32_t botw190_ios_adrp(unsigned rd, uint64_t pc_off, uint64_t page_off) {
    int64_t pages = (int64_t)(page_off >> 12) - (int64_t)(pc_off >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) return 0u;
    uint32_t imm = (uint32_t)pages & 0x1fffffu;
    return 0x90000000u | ((imm & 3u) << 29) | ((imm >> 2) << 5) | (rd & 31u);
}

static inline uint32_t botw190_ios_tbnz_w17(uint8_t bit, uint32_t rel_words) {
    return 0x37000011u | (((uint32_t)bit & 31u) << 19) | ((rel_words & 0x3fffu) << 5);
}

static inline int botw190_ios_decode_bl(uint32_t insn, uint64_t site_off, uint64_t *target_off) {
    if ((insn >> 26) != 0x25u) return 0;
    int32_t imm26 = (int32_t)(insn & 0x3ffffffu);
    if (imm26 & (1 << 25)) imm26 -= (1 << 26);
    int64_t dst = (int64_t)site_off + (int64_t)imm26 * 4;
    if (dst < 0) return 0;
    *target_off = (uint64_t)dst;
    return 1;
}

/* Position-independent build of all 60 veneer instructions and 7 entry branches (valid for any 4 KiB-aligned base).
   Returns 1 on success, 0 if layout/range checks fail. */
static inline int botw190_ios_cheats_build(uint64_t text_end, uint64_t data_off,
                                           uint32_t veneer[BOTW190_IOS_CHEATS_STUB_WORDS],
                                           uint32_t branches[BOTW190_IOS_CHEATS_SITE_COUNT]) {
    const uint64_t stub = botw190_ios_cheats_stub_at(text_end);
    const uint64_t page_end = (text_end + 0xfffu) & ~0xfffULL;
    if ((data_off & 0xfffu) != 0 || stub + BOTW190_IOS_CHEATS_STUB_BYTES > page_end) return 0;

    const uint32_t STP_X16_X17    = 0xa9bf47f0u;                                        /* stp x16, x17, [sp, #-16]! */
    const uint32_t STP_X16_X17_32 = 0xa9be47f0u;                                        /* stp x16, x17, [sp, #-32]! */
    const uint32_t STP_X17_XZR_16 = 0xa9017ff1u;                                        /* stp x17, xzr, [sp, #16] */
    const uint32_t LDP_X16_X17    = 0xa8c147f0u;                                        /* ldp x16, x17, [sp], #16 */
    const uint32_t STR_X17_SP8    = 0xf90007f1u;                                        /* str x17, [sp, #8] */
    const uint32_t LDR_W17_SP0    = 0xb94003f1u;                                        /* ldr w17, [sp, #0] */
    const uint32_t LDR_X17_SP8    = 0xf94007f1u;                                        /* ldr x17, [sp, #8] */
    const uint32_t ADD_SP_16      = 0x910043ffu;                                        /* add sp, sp, #16 */
    const uint32_t LDR_W17_SLOT   = 0xb9400211u | ((BOTW190_IOS_CHEATS_SLOT / 4u) << 10); /* ldr w17, [x16, #0x60] */

    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++) {
        const Botw190IosCheatSite *s = &botw190_ios_cheat_sites[i];
        const unsigned nw = botw190_ios_veneer_words(s->kind);
        if (!nw || s->off + 4u > text_end || (uint32_t)s->stub_word + nw > BOTW190_IOS_CHEATS_STUB_WORDS) return 0;

        const uint64_t v = stub + (uint64_t)s->stub_word * 4u;
        uint32_t *w = &veneer[s->stub_word];
        uint32_t entry = botw190_ios_branch(s->off, v, 0);
        if (!entry) return 0;
        branches[i] = entry;

        if (s->kind == BOTW190_IOS_VENEER_DUR_EXIT) {
            uint32_t ret_b = botw190_ios_branch(v + 32u, s->off + 4u, 0);
            if (!ret_b) return 0;
            w[0] = STR_X17_SP8;                        /* save caller x17 in dead scratch slot [new_sp, #8] */
            w[1] = LDR_W17_SP0;                        /* load latched mask saved by DUR_ENTRY at [new_sp, #0] */
            w[2] = botw190_ios_tbnz_w17(s->bit, 3u);   /* bit=1 -> cheat instr at w[5] */
            w[3] = s->retail;
            w[4] = 0x14000002u;                        /* b +8 -> w[6] */
            w[5] = s->cheat;
            w[6] = LDR_X17_SP8;                        /* restore caller x17 */
            w[7] = ADD_SP_16;                          /* pop 16B DUR_ENTRY frame -> exact original sp */
            w[8] = ret_b;
            continue;
        }

        uint32_t adrp = botw190_ios_adrp(16u, v + 4u, data_off);
        if (!adrp) return 0;

        if (s->kind == BOTW190_IOS_VENEER_DUR_ENTRY) {
            uint32_t ret_off = botw190_ios_branch(v + 28u, s->off + 4u, 0);
            uint32_t ret_on  = botw190_ios_branch(v + 40u, s->off + 4u, 0);
            if (!ret_off || !ret_on) return 0;
            w[0]  = STP_X16_X17_32;                    /* allocate 16B frame + spill x16/x17 */
            w[1]  = adrp;
            w[2]  = LDR_W17_SLOT;
            w[3]  = STP_X17_XZR_16;                    /* latch mask at [new_sp, #0], zero scratch at [new_sp, #8] */
            w[4]  = botw190_ios_tbnz_w17(s->bit, 4u);  /* bit=1 -> w[8] */
            w[5]  = LDP_X16_X17;                       /* restore x16/x17; sp = new_sp */
            w[6]  = s->retail;
            w[7]  = ret_off;
            w[8]  = LDP_X16_X17;                       /* restore x16/x17; sp = new_sp */
            w[9]  = s->cheat;                          /* add x1, sp, #8 -> [new_sp, #8] zeroed scratch */
            w[10] = ret_on;
            continue;
        }

        w[0] = STP_X16_X17;
        w[1] = adrp;
        w[2] = LDR_W17_SLOT;

        if (s->kind == BOTW190_IOS_VENEER_NOP_SKIP) {
            uint32_t ret_b = botw190_ios_branch(v + 24u, s->off + 4u, 0);
            if (!ret_b) return 0;
            w[3] = botw190_ios_tbnz_w17(s->bit, 2u);   /* bit=1 -> skip retail instr -> w[5] */
            w[4] = s->retail;
            w[5] = LDP_X16_X17;
            w[6] = ret_b;
        } else if (s->kind == BOTW190_IOS_VENEER_SWAP_REG) {
            uint32_t ret_b = botw190_ios_branch(v + 32u, s->off + 4u, 0);
            if (!ret_b) return 0;
            w[3] = botw190_ios_tbnz_w17(s->bit, 3u);   /* bit=1 -> cheat instr at w[6] */
            w[4] = s->retail;
            w[5] = 0x14000002u;                        /* b +8 -> w[7] */
            w[6] = s->cheat;
            w[7] = LDP_X16_X17;
            w[8] = ret_b;
        } else if (s->kind == BOTW190_IOS_VENEER_BL_SKIP) {
            uint64_t target = 0;
            if (!botw190_ios_decode_bl(s->retail, s->off, &target) || target != BOTW190_IOS_ICE_WATER_TARGET) return 0;
            uint32_t lr_adrp = botw190_ios_adrp(30u, v + 20u, (s->off + 4u) & ~0xfffULL);
            uint32_t lr_add  = 0x910003deu | (((s->off + 4u) & 0xfffu) << 10); /* add x30, x30, #lo12(s->off + 4) */
            uint32_t tail_b  = botw190_ios_branch(v + 28u, target, 0);
            uint32_t ret_on  = botw190_ios_branch(v + 36u, s->off + 4u, 0);
            if (!lr_adrp || !tail_b || !ret_on) return 0;
            w[3] = botw190_ios_tbnz_w17(s->bit, 5u);   /* bit=1 -> skip BL -> w[8] (x30 untouched) */
            w[4] = LDP_X16_X17;                        /* restore sp/x16/x17 before tail-branch */
            w[5] = lr_adrp;                            /* x30 = page(base + s->off + 4) */
            w[6] = lr_add;                             /* x30 = base + s->off + 4 (exact retail LR) */
            w[7] = tail_b;                             /* tail-branch b target (returns directly to s->off + 4) */
            w[8] = LDP_X16_X17;
            w[9] = ret_on;
        } else {
            return 0;
        }
    }
    return 1;
}

static inline int botw190_ios_tok_eq(const char *s, size_t n, const char *lit) {
    size_t i = 0;
    for (; i < n && lit[i]; i++) {
        if (tolower((unsigned char)s[i]) != lit[i]) return 0;
    }
    return i == n && lit[i] == '\0';
}

/* Parse TOTK_BOTW_CHEATS into a bitmask in [0, BOTW190_IOS_CHEAT_ALL].
   Accepts empty/unset/"0"/"off"/"none" (= 0), "all" (= 0xf), comma-separated names
   (durability, invincible|god|health, stamina, arrows|arrow), or bounded decimal/hex mask (0..15, 0x0..0xf).
   Fail-closed: any malformed or out-of-range token returns *out_mask = 0 and sets *bad = 1. */
static inline void botw190_ios_cheats_parse_env(const char *env, uint32_t *out_mask, int *bad) {
    *out_mask = 0u;
    if (bad) *bad = 0;
    if (!env || !*env) return;

    uint32_t mask = 0u;
    const char *p = env;
    int saw_token = 0;
    while (*p) {
        const char *comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        const char *a = p, *b = end;
        while (a < b && isspace((unsigned char)*a)) a++;
        while (b > a && isspace((unsigned char)b[-1])) b--;
        size_t len = (size_t)(b - a);
        if (len == 0) {
            if (!saw_token && !comma) return;   /* whitespace-only string => default 0 */
            if (bad) *bad = 1;
            return;
        }
        saw_token = 1;
        if (botw190_ios_tok_eq(a, len, "off") || botw190_ios_tok_eq(a, len, "none")) {
            /* explicit 0 */
        } else if (botw190_ios_tok_eq(a, len, "all")) {
            mask |= BOTW190_IOS_CHEAT_ALL;
        } else if (botw190_ios_tok_eq(a, len, "durability")) {
            mask |= BOTW190_IOS_CHEAT_DURABILITY;
        } else if (botw190_ios_tok_eq(a, len, "invincible") || botw190_ios_tok_eq(a, len, "god") ||
                   botw190_ios_tok_eq(a, len, "health")) {
            mask |= BOTW190_IOS_CHEAT_INVINCIBLE;
        } else if (botw190_ios_tok_eq(a, len, "stamina")) {
            mask |= BOTW190_IOS_CHEAT_STAMINA;
        } else if (botw190_ios_tok_eq(a, len, "arrows") || botw190_ios_tok_eq(a, len, "arrow")) {
            mask |= BOTW190_IOS_CHEAT_ARROWS;
        } else if (len >= 3 && a[0] == '0' && (a[1] == 'x' || a[1] == 'X')) {
            uint32_t v = 0u;
            for (size_t i = 2; i < len; i++) {
                unsigned char c = (unsigned char)a[i];
                uint32_t d;
                if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
                else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
                else { if (bad) *bad = 1; return; }
                if (v > (BOTW190_IOS_CHEAT_ALL >> 4)) { if (bad) *bad = 1; return; }
                v = (v << 4) | d;
            }
            if (v > BOTW190_IOS_CHEAT_ALL) { if (bad) *bad = 1; return; }
            mask |= v;
        } else if (isdigit((unsigned char)a[0])) {
            uint32_t v = 0u;
            for (size_t i = 0; i < len; i++) {
                unsigned char c = (unsigned char)a[i];
                if (!isdigit(c)) { if (bad) *bad = 1; return; }
                v = v * 10u + (uint32_t)(c - '0');
                if (v > BOTW190_IOS_CHEAT_ALL) { if (bad) *bad = 1; return; }
            }
            mask |= v;
        } else {
            if (bad) *bad = 1;
            return;
        }
        if (!comma) break;
        p = comma + 1;
        if (!*p) { if (bad) *bad = 1; return; }   /* trailing comma */
    }
    *out_mask = mask;
}
