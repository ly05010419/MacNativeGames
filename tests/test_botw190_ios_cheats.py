"""Standalone verification of Breath of the Wild 1.9.0 RX-safe iOS build-time cheat veneers
(games/totk/runtime/botw190_ios_cheats.h wired into games/totk/runtime/game_patches_botw.c).

Verifies:
1. 1-for-1 alignment of all 7 cheat sites/retail/replacement words with make_mng_cheats.py (PR #2722).
2. Zero overlap with botw_pchtxt_sites.h, patch_sites.py, patch_nso.py, existing text_end veneers, and data-page slots.
3. Native Apple Silicon execution of all 7 veneers mapped strictly PROT_READ|PROT_EXEC (RX-only): toggling each cheat bit
   0 -> 1 -> 0 through the trailing data page (+0x60) without modifying any code page, while checking x16/x17/sp/lr/NZCV
   preservation and exact retail vs cheat semantics.
4. TOTK_BOTW_CHEATS parser edge cases (valid names/masks and fail-closed rejection of invalid/overflowing inputs).
5. End-to-end game_patches_botw.c wiring: macOS no-op compatibility, export-ios patching, CODE_PATCHED_AT_BUILD RX
   verification without writes, runtime_botw190_ios_cheat_set(), and mismatch detection.
"""
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'games/totk/runtime/botw190_ios_cheats.h'
PATCHES = ROOT / 'games/totk/runtime/game_patches_botw.c'
PCHTXT_SITES = ROOT / 'games/totk/runtime/botw_pchtxt_sites.h'
BOTW190_TEXT_END = 0x15a1c64
BOTW190_BID = 'cd57b23fa4bbad65803d9788c01821ee'


def parse_header_sites():
    text = HEADER.read_text()
    block = text.split('botw190_ios_cheat_sites[', 1)[1].split('};', 1)[0]
    rows = re.findall(
        r'\{(0x[0-9a-fA-F]+)u,\s*(0x[0-9a-fA-F]+)u,\s*(0x[0-9a-fA-F]+)u,\s*(\d+)u,\s*(\w+),\s*(\d+)u,\s*"([^"]+)"\}',
        block,
    )
    return [(int(o, 16), int(r, 16), int(c, 16), int(b), k, int(sw), n) for o, r, c, b, k, sw, n in rows]


class Botw190IosCheatsStaticChecks(unittest.TestCase):
    def test_sites_match_make_mng_cheats(self):
        sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
        import make_mng_cheats
        at = make_mng_cheats.BUILDS['botw190']
        expected = (
            [(o, r, c, 0) for o, r, c in at['durability']]
            + [(o, r, c, 1) for o, r, c in at['invincible']]
            + [(o, r, c, 2) for o, r, c in at['stamina']]
            + [(o, r, c, 3) for o, r, c in at['arrows']]
        )
        got = [(o, r, c, b) for o, r, c, b, _, _, _ in parse_header_sites()]
        self.assertEqual(got, expected)

    def test_no_overlap_with_pchtxt_or_rewriter_sites(self):
        sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
        import patch_sites
        reserved = patch_sites.sites('botw190', BOTW190_BID)
        site_ranges = [(off, 4) for off, _, _, _, _, _, _ in parse_header_sites()]
        self.assertEqual(patch_sites.overlaps(site_ranges, reserved), [])

        pchtxt = patch_sites.compiled_text(PCHTXT_SITES.read_text(), patch_sites.BOTW_DEFINED['botw190'])
        table = re.search(r'g_pchtxt_reserved\[\] = \{(.*?)\n\};', pchtxt, re.S).group(1)
        pch_ranges = [(int(a, 16), int(b, 16)) for a, b in re.findall(r'\{(0x[0-9a-f]+), (0x[0-9a-f]+)\}', table)]
        for off, sz in site_ranges:
            for r_off, r_sz in pch_ranges:
                self.assertFalse(off < r_off + r_sz and r_off < off + sz,
                                 f'cheat site {off:#x} overlaps botw_pchtxt_sites.h {r_off:#x}+{r_sz:#x}')

    def test_text_padding_and_data_slot_non_overlap(self):
        stub_base = (BOTW190_TEXT_END + 15) & ~15
        page_end = (BOTW190_TEXT_END + 0xfff) & ~0xfff
        lo = stub_base + 0x70
        hi = lo + 60 * 4
        self.assertLessEqual(hi, page_end)
        # Existing BotW 1.9.0 veneers that run on iOS or could coexist in padding (excluding Mac-only VR/5K heap).
        other_veneers = {
            'fov':           (stub_base + 0x20,  stub_base + 0x20 + 44),
            'blend_first':   (stub_base + 0x50,  stub_base + 0x50 + 24),
            'phys_tick':     (stub_base + 0x160, stub_base + 0x160 + 0x100),
            'emit_wait':     (stub_base + 0x260, stub_base + 0x260 + 40),
            'kf_angle':      (stub_base + 0x300, stub_base + 0x300 + 56),
            'arrow_gravity': (stub_base + 0x340, stub_base + 0x340 + 20),
            'sound_frame':   (stub_base + 0x360, stub_base + 0x360 + 20),
        }
        for name, (o_lo, o_hi) in other_veneers.items():
            self.assertFalse(lo < o_hi and o_lo < hi, f'ios cheats [{lo:#x},{hi:#x}) overlaps {name} [{o_lo:#x},{o_hi:#x})')

        slot_lo, slot_hi = 0x60, 0x64
        other_data = {
            'frame_step': (0x00, 0x08),
            'pad_tick':   (0x08, 0x0c),
            'out_page':   (0x10, 0x20),
            'ultrawide':  (0x20, 0x24),
            'handheld':   (0x28, 0x30),
            'fov':        (0x48, 0x50),
            'phys_tick':  (0x80, 0x100),
            'font_table': (0x1000, 0x4000),
        }
        for name, (d_lo, d_hi) in other_data.items():
            self.assertFalse(slot_lo < d_hi and d_lo < slot_hi, f'data slot overlaps {name}')

    def test_macos_paths_untouched(self):
        src = PATCHES.read_text()
        fn = src[src.index('static void patch_botw190_ios_cheats(Module *m)'):src.index('int runtime_botw190_ios_cheats_available')]
        self.assertIn('if (!ios_code()) return;', fn)
        self.assertIn('patch_botw190_ios_cheats(m);', src)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64' and shutil.which('xcrun'),
                     'native Apple Silicon execution probe requires macOS arm64 + Xcode clang')
class Botw190IosCheatsNativeProbe(unittest.TestCase):
    def test_rx_only_native_execution_and_env_parser(self):
        probe_src = r'''
#include "botw190_ios_cheats.h"
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int checks, failures;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum {
    FAKE_TEXT_END = 0x15a1c64u,
    FAKE_DATA_OFF = 0x15b0000u,
    FAKE_MAP_SIZE = FAKE_DATA_OFF + 0x4000u,
};

/* Helper functions invoked by guest code snippets placed inside the fake main image. */
static int g_wear_calls, g_wear_damage, g_wear_force_changed;
static _Atomic uint32_t *g_wear_toggle_mask;
static uint32_t g_wear_toggle_to;
static int wear_take(void *comp, int32_t *life) {
    (void)comp;
    g_wear_calls++;
    if (g_wear_toggle_mask) {
        atomic_store_explicit(g_wear_toggle_mask, g_wear_toggle_to, memory_order_release);
        g_wear_toggle_mask = NULL;
    }
    int32_t before = *life;
    int32_t after = before > g_wear_damage ? before - g_wear_damage : 0;
    *life = after;
    return g_wear_force_changed ? 1 : (after != before);
}

/* Native assembly templates copied verbatim into the fake main image at the real BotW 1.9.0 offsets.
   Each wrapper initializes canary values in x16/x17 and NZCV flags (N=1,Z=0,C=1,V=0 => 0xa0000000),
   runs the retail instruction at the exact offset, and returns a bitmask of preserved invariants. */

/* 1) Durability at 0x7b09e0: identical 7-word sequence from botw190_durability_probe.c, plus prologue/epilogue.
   Prologue is 5 words (0x14 bytes) so we place fn_dur at 0x7b09cc, putting mov x1, x0 at 0x7b09e4 and mov w21, w0 at 0x7b09f8! */
extern const uint32_t tpl_dur_start[], tpl_dur_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_dur_start:\n"
    "stp x29, x30, [sp, #-48]!\n"   /* +0x00 -> 0x7b09cc */
    "stp x20, x21, [sp, #16]\n"     /* +0x04 -> 0x7b09d0 */
    "mov x21, x1\n"                 /* +0x08 -> 0x7b09d4 */
    "mov x20, x2\n"                 /* +0x0c -> 0x7b09d8 */
    "sub sp, sp, #16\n"             /* +0x10 -> 0x7b09dc */
    "ldr x8, [x21]\n"               /* +0x14 -> 0x7b09e0 */
    "mov x1, x0\n"                  /* +0x18 -> 0x7b09e4 (SITE 0: 0xaa0003e1) */
    "mov x0, x21\n"                 /* +0x1c -> 0x7b09e8 */
    "ldr x8, [x8, #0x78]\n"         /* +0x20 -> 0x7b09ec */
    "blr x8\n"                      /* +0x24 -> 0x7b09f0 */
    "ldr x8, [x20]\n"               /* +0x28 -> 0x7b09f4 */
    "mov w21, w0\n"                 /* +0x2c -> 0x7b09f8 (SITE 1: 0x2a0003f5) */
    "mov w0, w21\n"                 /* +0x30 -> 0x7b09fc */
    "add sp, sp, #16\n"             /* +0x34 -> 0x7b0a00 */
    "ldp x20, x21, [sp, #16]\n"     /* +0x38 -> 0x7b0a04 */
    "ldp x29, x30, [sp], #48\n"     /* +0x3c -> 0x7b0a08 */
    "ret\n"                         /* +0x40 -> 0x7b0a0c */
    "_tpl_dur_end:\n"
);

/* 2) Invincible site 0 at 0xcc7174: str w19, [x0] (0xb9000013).
   int fn_inv0(int32_t *hp_ptr, int32_t new_hp, uint64_t *canary_out):
   sets x16/x17/NZCV, runs str w19, [x0], captures post-state into canary_out[0..2]. */
extern const uint32_t tpl_inv0_start[], tpl_inv0_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_inv0_start:\n"
    "stp x19, x20, [sp, #-16]!\n"   /* +0x00 -> 0xcc7158 */
    "mov w19, w1\n"                 /* +0x04 -> 0xcc715c */
    "mov x20, x2\n"                 /* +0x08 -> 0xcc7160 */
    "movz x16, #0x1616\n"           /* +0x0c -> 0xcc7164 */
    "movz x17, #0x1717\n"           /* +0x10 -> 0xcc7168 */
    "movz x9, #0xa000, lsl #16\n"   /* +0x14 -> 0xcc716c (N=1, C=1) */
    "msr nzcv, x9\n"                /* +0x18 -> 0xcc7170 */
    ".long 0xb9000013\n"            /* +0x1c -> 0xcc7174 (SITE 2: str w19, [x0]) */
    "mrs x9, nzcv\n"                /* +0x20 -> 0xcc7178 */
    "str x16, [x20, #0]\n"          /* +0x24 */
    "str x17, [x20, #8]\n"          /* +0x28 */
    "str x9,  [x20, #16]\n"         /* +0x2c */
    "ldp x19, x20, [sp], #16\n"     /* +0x30 */
    "ret\n"                         /* +0x34 */
    "_tpl_inv0_end:\n"
);

/* 3) Invincible site 2 at 0xcc4e50 (`bl 0xb952b8` = 0x97fb411a) + callee at 0xb952b8 + site 1 at 0xcc4e70 (`str w25, [x21]`):
   inv2 runs at 0xcc4e34..0xcc4e54 (branches to epilogue at 0xcc4e90), inv1 runs at 0xcc4e58..0xcc4e88. */
extern const uint32_t tpl_ice_callee_start[], tpl_ice_callee_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_ice_callee_start:\n"      /* placed at 0xb952b8 */
    "ldr w9, [x0]\n"
    "sub w9, w9, #4\n"
    "str w9, [x0]\n"
    "str x30, [x1, #24]\n"          /* record observed LR (x30) inside callee into canary[3] */
    "mov w0, #0x42\n"
    "ret\n"
    "_tpl_ice_callee_end:\n"
);

extern const uint32_t tpl_inv2_start[], tpl_inv2_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_inv2_start:\n"            /* placed at 0xcc4e34 */
    "stp x29, x30, [sp, #-32]!\n"   /* +0x00 -> 0xcc4e34 */
    "stp x19, x20, [sp, #16]\n"     /* +0x04 -> 0xcc4e38 */
    "mov x19, x1\n"                 /* +0x08 -> 0xcc4e3c (out_ptr) */
    "mov x20, x30\n"                /* +0x0c -> 0xcc4e40 (save original lr) */
    "movz x16, #0x3636\n"           /* +0x10 -> 0xcc4e44 */
    "movz x17, #0x3737\n"           /* +0x14 -> 0xcc4e48 */
    "nop\n"                         /* +0x18 -> 0xcc4e4c (spacer; x0 keeps 64-bit hp_ptr) */
    ".long 0x97fb411a\n"            /* +0x1c -> 0xcc4e50 (SITE 4: bl 0xb952b8) */
    "nop\n"                         /* +0x20 -> 0xcc4e54 (patched to b 0xcc4e90 before RX seal) */
    "_tpl_inv2_end:\n"
);

/* Invincible site 1 at 0xcc4e70 (`str w25, [x21]` = 0xb90002b9) in 6 setup words (0xcc4e58..0xcc4e6c) + site at 0xcc4e70. */
extern const uint32_t tpl_inv1_box_start[], tpl_inv1_box_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_inv1_box_start:\n"        /* placed at 0xcc4e58 */
    "stp x21, x25, [sp, #-16]!\n"   /* +0x00 -> 0xcc4e58 */
    "mov x21, x0\n"                 /* +0x04 -> 0xcc4e5c */
    "mov w25, w1\n"                 /* +0x08 -> 0xcc4e60 */
    "movz x16, #0x2626\n"           /* +0x0c -> 0xcc4e64 */
    "movz x17, #0x2727\n"           /* +0x10 -> 0xcc4e68 */
    "msr nzcv, x3\n"                /* +0x14 -> 0xcc4e6c (caller passes nzcv in x3!) */
    ".long 0xb90002b9\n"            /* +0x18 -> 0xcc4e70 (SITE 3: str w25, [x21]) */
    "mrs x9, nzcv\n"                /* +0x1c -> 0xcc4e74 */
    "str x16, [x2, #0]\n"           /* +0x20 -> 0xcc4e78 */
    "str x17, [x2, #8]\n"           /* +0x24 -> 0xcc4e7c */
    "str x9,  [x2, #16]\n"          /* +0x28 -> 0xcc4e80 */
    "ldp x21, x25, [sp], #16\n"     /* +0x2c -> 0xcc4e84 */
    "ret\n"                         /* +0x30 -> 0xcc4e88 */
    "_tpl_inv1_box_end:\n"
);

/* inv2 epilogue placed at 0xcc4e90 (distance from 0xcc4e54 = +0x3c = +15 words -> b +0x3c = 0x1400000f) */
extern const uint32_t tpl_inv2_epi_start[], tpl_inv2_epi_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_inv2_epi_start:\n"        /* placed at 0xcc4e90 */
    "str x16, [x19, #0]\n"
    "str x17, [x19, #8]\n"
    "cmp x30, x20\n"
    "cset x9, eq\n"                 /* 1 if x30 was NOT clobbered (ON path), 0 if BL ran (OFF path) */
    "str x9,  [x19, #16]\n"
    "ldp x19, x20, [sp, #16]\n"
    "ldp x29, x30, [sp], #32\n"
    "ret\n"
    "_tpl_inv2_epi_end:\n"
);

/* 4) Stamina site at 0xcc7430: str s8, [x19, #0xa4] (0xbd00a668).
   void fn_stam(void *obj, float new_stamina, uint64_t *canary_out) */
extern const uint32_t tpl_stam_start[], tpl_stam_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_stam_start:\n"            /* placed at 0xcc7414 */
    "stp x19, x20, [sp, #-32]!\n"   /* +0x00 -> 0xcc7414 */
    "str d8, [sp, #16]\n"           /* +0x04 -> 0xcc7418 */
    "mov x19, x0\n"                 /* +0x08 -> 0xcc741c */
    "fmov s8, s0\n"                 /* +0x0c -> 0xcc7420 */
    "movz x16, #0x4646\n"           /* +0x10 -> 0xcc7424 */
    "movz x17, #0x4747\n"           /* +0x14 -> 0xcc7428 */
    "msr nzcv, x2\n"                /* +0x18 -> 0xcc742c */
    ".long 0xbd00a668\n"            /* +0x1c -> 0xcc7430 (SITE 5: str s8, [x19, #0xa4]) */
    "mrs x9, nzcv\n"                /* +0x20 -> 0xcc7434 */
    "str x16, [x1, #0]\n"
    "str x17, [x1, #8]\n"
    "str x9,  [x1, #16]\n"
    "ldr d8, [sp, #16]\n"
    "ldp x19, x20, [sp], #32\n"
    "ret\n"
    "_tpl_stam_end:\n"
);

/* 5) Arrows site at 0xd939c0: sub w8, w9, w22 (0x4b160128) -> sub w8, w9, #0 (0x51000128).
   int32_t fn_arrows(int32_t have, int32_t cost, uint64_t *canary_out, uint64_t nzcv_in) */
extern const uint32_t tpl_arr_start[], tpl_arr_end[];
__asm__(
    ".text\n.p2align 2\n"
    "_tpl_arr_start:\n"             /* placed at 0xd939a4 */
    "stp x22, x23, [sp, #-16]!\n"   /* +0x00 -> 0xd939a4 */
    "mov w9, w0\n"                  /* +0x04 -> 0xd939a8 */
    "mov w22, w1\n"                 /* +0x08 -> 0xd939ac */
    "movz x16, #0x5656\n"           /* +0x0c -> 0xd939b0 */
    "movz x17, #0x5757\n"           /* +0x10 -> 0xd939b4 */
    "msr nzcv, x3\n"                /* +0x14 -> 0xd939b8 */
    "mov w8, wzr\n"                 /* +0x18 -> 0xd939bc */
    ".long 0x4b160128\n"            /* +0x1c -> 0xd939c0 (SITE 6: sub w8, w9, w22) */
    "mrs x9, nzcv\n"                /* +0x20 -> 0xd939c4 */
    "str x16, [x2, #0]\n"
    "str x17, [x2, #8]\n"
    "str x9,  [x2, #16]\n"
    "mov w0, w8\n"
    "ldp x22, x23, [sp], #16\n"
    "ret\n"
    "_tpl_arr_end:\n"
);

static void copy_code(uint8_t *base, uint32_t off, const uint32_t *s, const uint32_t *e) {
    memcpy(base + off, s, (size_t)((const uint8_t *)e - (const uint8_t *)s));
}

static void test_env_parser(void) {
    static const struct { const char *in; uint32_t want; int bad; } cases[] = {
        {NULL, 0u, 0},
        {"", 0u, 0},
        {"   ", 0u, 0},
        {"0", 0u, 0},
        {"off", 0u, 0},
        {"NONE", 0u, 0},
        {"all", 0x0fu, 0},
        {"ALL", 0x0fu, 0},
        {"durability", 0x01u, 0},
        {"invincible", 0x02u, 0},
        {"god", 0x02u, 0},
        {"health", 0x02u, 0},
        {"stamina", 0x04u, 0},
        {"arrows", 0x08u, 0},
        {"arrow", 0x08u, 0},
        {"durability, stamina", 0x05u, 0},
        {" Invincible , Arrows ", 0x0au, 0},
        {"0x0", 0x00u, 0},
        {"0x5", 0x05u, 0},
        {"0x0F", 0x0fu, 0},
        {"15", 0x0fu, 0},
        {"9", 0x09u, 0},
        {"0x10", 0u, 1},
        {"16", 0u, 1},
        {"9999999999999999999999999999999", 0u, 1},
        {"0xffffffff", 0u, 1},
        {"durability,", 0u, 1},
        {",stamina", 0u, 1},
        {"durability,,stamina", 0u, 1},
        {"durability,bogus", 0u, 1},
        {"bogus", 0u, 1},
        {"0x", 0u, 1},
        {"0xgg", 0u, 1},
        {"-1", 0u, 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint32_t got = 0xdeadbeefu;
        int bad = -1;
        botw190_ios_cheats_parse_env(cases[i].in, &got, &bad);
        CHECK(got == cases[i].want && bad == cases[i].bad,
              "parse_env(%s): got=%#x bad=%d want=%#x bad=%d",
              cases[i].in ? cases[i].in : "NULL", got, bad, cases[i].want, cases[i].bad);
    }
}

int main(void) {
    test_env_parser();

    uint8_t *base = mmap(NULL, FAKE_MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED && ((uintptr_t)base & 0x3fffu) == 0, "mmap failed");
    if (base == MAP_FAILED) return 1;

    /* Copy executable harnesses into exact BotW 1.9.0 offsets. */
    copy_code(base, 0x7b09ccu, tpl_dur_start, tpl_dur_end);
    copy_code(base, 0xcc7158u, tpl_inv0_start, tpl_inv0_end);
    copy_code(base, 0xb952b8u, tpl_ice_callee_start, tpl_ice_callee_end);
    copy_code(base, 0xcc4e34u, tpl_inv2_start, tpl_inv2_end);
    {
        /* Patch inv2's branch at 0xcc4e54 to jump to inv2 epilogue at 0xcc4e90. */
        uint32_t jmp = botw190_ios_branch(0xcc4e54u, 0xcc4e90u, 0);
        memcpy(base + 0xcc4e54u, &jmp, 4);
    }
    copy_code(base, 0xcc4e58u, tpl_inv1_box_start, tpl_inv1_box_end);
    copy_code(base, 0xcc4e90u, tpl_inv2_epi_start, tpl_inv2_epi_end);
    copy_code(base, 0xcc7414u, tpl_stam_start, tpl_stam_end);
    copy_code(base, 0xd939a4u, tpl_arr_start, tpl_arr_end);

    /* Verify every single retail instruction word sits at its exact expected offset before patching. */
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++) {
        uint32_t have = 0;
        memcpy(&have, base + botw190_ios_cheat_sites[i].off, 4);
        CHECK(have == botw190_ios_cheat_sites[i].retail,
              "pre-patch retail mismatch site %u (%s) at +%#x: have=%08x want=%08x",
              i, botw190_ios_cheat_sites[i].name, botw190_ios_cheat_sites[i].off,
              have, botw190_ios_cheat_sites[i].retail);
    }

    /* Build and install veneers (simulating Mac export-ios build step). */
    uint32_t veneer[BOTW190_IOS_CHEATS_STUB_WORDS], branches[BOTW190_IOS_CHEATS_SITE_COUNT];
    CHECK(botw190_ios_cheats_build(FAKE_TEXT_END, FAKE_DATA_OFF, veneer, branches) == 1, "build failed");
    const uint64_t stub = botw190_ios_cheats_stub_at(FAKE_TEXT_END);
    memcpy(base + stub, veneer, sizeof veneer);
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++)
        memcpy(base + botw190_ios_cheat_sites[i].off, &branches[i], 4);

    /* Seal entire code image [0, FAKE_DATA_OFF) strictly PROT_READ | PROT_EXEC!
       Only the trailing data page [FAKE_DATA_OFF, FAKE_DATA_OFF + 0x4000) stays RW! */
    sys_icache_invalidate(base, FAKE_DATA_OFF);
    CHECK(mprotect(base, FAKE_DATA_OFF, PROT_READ | PROT_EXEC) == 0, "mprotect RX failed");

    _Atomic uint32_t *mask = (_Atomic uint32_t *)(void *)(base + FAKE_DATA_OFF + BOTW190_IOS_CHEATS_SLOT);
    CHECK(atomic_load(mask) == 0u, "default mask not 0");

    typedef int (*dur_fn_t)(int32_t *life, void *comp, void *weapon);
    typedef void (*inv0_fn_t)(int32_t *hp, int32_t val, uint64_t canary[3]);
    typedef void (*inv1_fn_t)(int32_t *hp, int32_t val, uint64_t canary[3], uint64_t nzcv);
    typedef int (*inv2_fn_t)(int32_t *hp, uint64_t canary[4]);
    typedef void (*stam_fn_t)(void *obj, float val, uint64_t canary[3], uint64_t nzcv);
    typedef int32_t (*arr_fn_t)(int32_t have, int32_t cost, uint64_t canary[3], uint64_t nzcv);

    dur_fn_t  fn_dur  = (dur_fn_t)(void *)(base + 0x7b09ccu);
    inv0_fn_t fn_inv0 = (inv0_fn_t)(void *)(base + 0xcc7158u);
    inv1_fn_t fn_inv1 = (inv1_fn_t)(void *)(base + 0xcc4e58u);
    inv2_fn_t fn_inv2 = (inv2_fn_t)(void *)(base + 0xcc4e34u);
    stam_fn_t fn_stam = (stam_fn_t)(void *)(base + 0xcc7414u);
    arr_fn_t  fn_arr  = (arr_fn_t)(void *)(base + 0xd939a4u);

    void *vtable[16] = {0};
    vtable[0x78 / 8] = (void *)wear_take;
    void *comp = vtable, *weapon = vtable;

    /* Test all 16 combinations of the 4 cheat bits plus OFF -> ON -> OFF live transitions! */
    const uint32_t seq[] = {0x0, 0x1, 0x2, 0x4, 0x8, 0x3, 0x5, 0x6, 0x9, 0xa, 0xc, 0x7, 0xb, 0xd, 0xe, 0xf, 0x0};
    for (size_t si = 0; si < sizeof seq / sizeof *seq; si++) {
        const uint32_t m = seq[si];
        atomic_store_explicit(mask, m, memory_order_release);

        /* Durability */
        g_wear_calls = 0; g_wear_damage = 100;
        int32_t life = 300;
        int changed = fn_dur(&life, &comp, &weapon);
        if (m & BOTW190_IOS_CHEAT_DURABILITY) {
            CHECK(changed == 0 && life == 300 && g_wear_calls == 1, "m=%#x dur ON: ch=%d life=%d", m, changed, life);
        } else {
            CHECK(changed == 1 && life == 200 && g_wear_calls == 1, "m=%#x dur OFF: ch=%d life=%d", m, changed, life);
        }

        /* Invincible site 0 */
        int32_t hp0 = 120;
        uint64_t c0[3] = {0};
        fn_inv0(&hp0, 80, c0);
        CHECK(hp0 == ((m & BOTW190_IOS_CHEAT_INVINCIBLE) ? 120 : 80), "m=%#x inv0 hp=%d", m, hp0);
        CHECK(c0[0] == 0x1616u && c0[1] == 0x1717u && c0[2] == 0xa0000000u, "m=%#x inv0 canary %llx %llx %llx", m,
              (unsigned long long)c0[0], (unsigned long long)c0[1], (unsigned long long)c0[2]);

        /* Invincible site 1 */
        int32_t hp1 = 120;
        uint64_t c1[3] = {0};
        fn_inv1(&hp1, 60, c1, 0x50000000ull);
        CHECK(hp1 == ((m & BOTW190_IOS_CHEAT_INVINCIBLE) ? 120 : 60), "m=%#x inv1 hp=%d", m, hp1);
        CHECK(c1[0] == 0x2626u && c1[1] == 0x2727u && c1[2] == 0x50000000u, "m=%#x inv1 canary %llx %llx %llx", m,
              (unsigned long long)c1[0], (unsigned long long)c1[1], (unsigned long long)c1[2]);

        /* Invincible site 2 (ice-water BL 0xb952b8) */
        int32_t hp2 = 40;
        uint64_t c2[4] = {0};
        int ret2 = fn_inv2(&hp2, c2);
        if (m & BOTW190_IOS_CHEAT_INVINCIBLE) {
            CHECK(hp2 == 40 && c2[2] == 1u && c2[3] == 0u,
                  "m=%#x inv2 ON: hp=%d lr_preserved=%llu callee_lr=%#llx",
                  m, hp2, (unsigned long long)c2[2], (unsigned long long)c2[3]);
        } else {
            uint64_t want_lr = (uint64_t)(uintptr_t)(base + 0xcc4e54u);
            CHECK(hp2 == 36 && ret2 == 0x42 && c2[2] == 0u && c2[3] == want_lr,
                  "m=%#x inv2 OFF: hp=%d ret=%#x lr=%llu callee_lr=%#llx want=%#llx",
                  m, hp2, ret2, (unsigned long long)c2[2], (unsigned long long)c2[3], (unsigned long long)want_lr);
        }
        CHECK(c2[0] == 0x3636u && c2[1] == 0x3737u, "m=%#x inv2 x16/x17 %llx %llx", m,
              (unsigned long long)c2[0], (unsigned long long)c2[1]);

        /* Stamina */
        _Alignas(16) uint8_t stam_obj[0x100] = {0};
        float init_st = 1000.0f, drained = 750.0f, after_st = 0.0f;
        memcpy(stam_obj + 0xa4, &init_st, 4);
        uint64_t cs[3] = {0};
        fn_stam(stam_obj, drained, cs, 0xc0000000ull);
        memcpy(&after_st, stam_obj + 0xa4, 4);
        CHECK(after_st == ((m & BOTW190_IOS_CHEAT_STAMINA) ? 1000.0f : 750.0f), "m=%#x stamina=%g", m, after_st);
        CHECK(cs[0] == 0x4646u && cs[1] == 0x4747u && cs[2] == 0xc0000000u, "m=%#x stamina canary", m);

        /* Arrows */
        uint64_t ca[3] = {0};
        int32_t left = fn_arr(25, 1, ca, 0x90000000ull);
        CHECK(left == ((m & BOTW190_IOS_CHEAT_ARROWS) ? 25 : 24), "m=%#x arrows left=%d", m, left);
        CHECK(ca[0] == 0x5656u && ca[1] == 0x5757u && ca[2] == 0x90000000u, "m=%#x arrows canary", m);
    }

    /* Durability mid-call toggle consistency: toggling bit 0 between site 0 (0x7b09e4) and site 1 (0x7b09f8)
       must keep site 1 consistent with site 0's latched decision for both OFF->ON and ON->OFF transitions. */
    {
        /* OFF -> ON mid-call: site 0 passes &life (wear applies -> 200), site 1 must still report changed=1. */
        atomic_store_explicit(mask, 0u, memory_order_release);
        g_wear_calls = 0; g_wear_damage = 100; g_wear_force_changed = 0;
        g_wear_toggle_mask = mask; g_wear_toggle_to = BOTW190_IOS_CHEAT_DURABILITY;
        int32_t life = 300;
        int changed = fn_dur(&life, &comp, &weapon);
        CHECK(changed == 1 && life == 200 && g_wear_calls == 1 && atomic_load(mask) == BOTW190_IOS_CHEAT_DURABILITY,
              "dur OFF->ON mid-call: ch=%d life=%d calls=%d mask=%#x", changed, life, g_wear_calls, atomic_load(mask));
        /* Subsequent call now observes ON at both sites. */
        changed = fn_dur(&life, &comp, &weapon);
        CHECK(changed == 0 && life == 200 && g_wear_calls == 2,
              "dur after OFF->ON: ch=%d life=%d calls=%d", changed, life, g_wear_calls);

        /* ON -> OFF mid-call: site 0 passes scratch slot (real life stays 300); force wear_take to return w0=1
           so a buggy site 1 reading the flipped OFF mask would return 1 instead of latched 0! */
        atomic_store_explicit(mask, BOTW190_IOS_CHEAT_DURABILITY, memory_order_release);
        g_wear_calls = 0; g_wear_damage = 100; g_wear_force_changed = 1;
        g_wear_toggle_mask = mask; g_wear_toggle_to = 0u;
        life = 300;
        changed = fn_dur(&life, &comp, &weapon);
        CHECK(changed == 0 && life == 300 && g_wear_calls == 1 && atomic_load(mask) == 0u,
              "dur ON->OFF mid-call: ch=%d life=%d calls=%d mask=%#x", changed, life, g_wear_calls, atomic_load(mask));
        /* Subsequent call now observes OFF at both sites. */
        g_wear_force_changed = 0;
        changed = fn_dur(&life, &comp, &weapon);
        CHECK(changed == 1 && life == 200 && g_wear_calls == 2,
              "dur after ON->OFF: ch=%d life=%d calls=%d", changed, life, g_wear_calls);
    }

    munmap(base, FAKE_MAP_SIZE);
    printf("{\"probe\":\"botw190-ios-cheats-rx\",\"checks\":%d,\"failures\":%d}\n", checks, failures);
    return failures ? 1 : 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='botw190-ios-cheats-') as tmp:
            src = Path(tmp) / 'probe.c'
            exe = Path(tmp) / 'probe'
            src.write_text(probe_src)
            build = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I', str(ROOT / 'games/totk/runtime'), str(src), '-o', str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('"failures":0}', run.stdout)

    def test_game_patches_botw_wiring_mac_and_ios_modes(self):
        """Compile game_patches_botw.c itself (-DGAME_BOTW190) and verify:
        1. Mac mode (TOTK_EXPORT_IOS unset): patch_botw190_ios_cheats is a no-op and runtime APIs report unavailable.
        2. iOS export mode (TOTK_EXPORT_IOS=1, CODE_PATCHED_AT_BUILD=0): installs 7 veneers, default mask 0, runtime API works.
        3. iOS device mode (CODE_PATCHED_AT_BUILD=1 with RX-sealed code): verifies embedded words without writing RX pages,
           applies TOTK_BOTW_CHEATS, supports runtime_botw190_ios_cheat_set(), rejects invalid bits, and catches RX tamper."""
        harness = r'''
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static jmp_buf g_fail_jmp;
static int g_fail_armed;
static char g_fail_msg[256];

_Noreturn void runtime_fail(const char *m) {
    snprintf(g_fail_msg, sizeof g_fail_msg, "%s", m ? m : "(null)");
    if (g_fail_armed) longjmp(g_fail_jmp, 1);
    fprintf(stderr, "UNEXPECTED runtime_fail: %s\n", g_fail_msg);
    exit(2);
}

/* Include game_patches_botw.c directly so we test the real static patch_botw190_ios_cheats() + exported runtime APIs. */
#include "game_patches_botw.c"

static int checks, failures;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum {
    FAKE_TEXT_END = 0x15a1c64u,
    FAKE_FILE_SZ  = 0x15b0000u,
    FAKE_DATA_OFF = 0x15b0000u,
    FAKE_MAP_SIZE = FAKE_DATA_OFF + 0x4000u,
};

int main(void) {
    uint8_t *base = mmap(NULL, FAKE_MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(base != MAP_FAILED, "mmap");
    Module m = {
        .name = "main",
        .base = base,
        .file_size = FAKE_FILE_SZ,
        .text_end = FAKE_TEXT_END,
        .size = FAKE_MAP_SIZE,
    };

    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++)
        memcpy(base + botw190_ios_cheat_sites[i].off, &botw190_ios_cheat_sites[i].retail, 4);

#if !CODE_PATCHED_AT_BUILD
    /* 1) Mac mode: TOTK_EXPORT_IOS unset => no-op, retail words preserved, API unavailable. */
    unsetenv("TOTK_EXPORT_IOS");
    patch_botw190_ios_cheats(&m);
    CHECK(!runtime_botw190_ios_cheats_available(), "mac: must be unavailable");
    CHECK(runtime_botw190_ios_cheats_supported() == 0u, "mac: supported 0");
    CHECK(runtime_botw190_ios_cheat_set(BOTW190_IOS_CHEAT_DURABILITY, 1) == 0, "mac: set refused");
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++) {
        uint32_t w = 0; memcpy(&w, base + botw190_ios_cheat_sites[i].off, 4);
        CHECK(w == botw190_ios_cheat_sites[i].retail, "mac: site %u modified", i);
    }

    /* 2) Export-iOS mode: TOTK_EXPORT_IOS set => writes 7 veneers + 7 branches, ignores TOTK_BOTW_CHEATS for deterministic export. */
    setenv("TOTK_EXPORT_IOS", "/tmp/unused", 1);
    setenv("TOTK_BOTW_CHEATS", "all", 1);
    patch_botw190_ios_cheats(&m);
    CHECK(runtime_botw190_ios_cheats_available() == 1, "export: available");
    CHECK(runtime_botw190_ios_cheats_supported() == BOTW190_IOS_CHEAT_ALL, "export: supported");
    CHECK(runtime_botw190_ios_cheats_mask() == 0u, "export: initial mask must stay 0");
    CHECK(runtime_botw190_ios_cheat_set(BOTW190_IOS_CHEAT_STAMINA, 1) == 1, "export: set stamina on");
    CHECK(runtime_botw190_ios_cheats_mask() == BOTW190_IOS_CHEAT_STAMINA, "export: stamina bit set");
    CHECK(runtime_botw190_ios_cheat_set(BOTW190_IOS_CHEAT_STAMINA, 0) == 1, "export: set stamina off");
    CHECK(runtime_botw190_ios_cheats_mask() == 0u, "export: stamina bit cleared");
    CHECK(runtime_botw190_ios_cheat_set(0u, 1) == 0, "export: 0 bit rejected");
    CHECK(runtime_botw190_ios_cheat_set(0x10u, 1) == 0, "export: unsupported bit rejected");
    CHECK(runtime_botw190_ios_cheats_set_mask(0x0fu) == 1 && runtime_botw190_ios_cheats_mask() == 0x0fu, "export: set_mask");
    CHECK(runtime_botw190_ios_cheats_set_mask(0x1fu) == 0 && runtime_botw190_ios_cheats_mask() == 0x0fu, "export: invalid set_mask rejected");

    /* 3) Export-iOS retail mismatch must fail cleanly without touching code. */
    uint8_t *bad = mmap(NULL, FAKE_MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    Module mb = {.name = "main", .base = bad, .file_size = FAKE_FILE_SZ, .text_end = FAKE_TEXT_END, .size = FAKE_MAP_SIZE};
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++)
        memcpy(bad + botw190_ios_cheat_sites[i].off, &botw190_ios_cheat_sites[i].retail, 4);
    uint32_t bogus = 0x12345678u;
    memcpy(bad + botw190_ios_cheat_sites[3].off, &bogus, 4);
    volatile int caught = 0;
    g_fail_armed = 1;
    if (setjmp(g_fail_jmp) == 0) {
        patch_botw190_ios_cheats(&mb);
    } else {
        caught = 1;
    }
    g_fail_armed = 0;
    CHECK(caught == 1 && strstr(g_fail_msg, "retail instructions") != NULL, "export mismatch caught: %s", g_fail_msg);
    munmap(bad, FAKE_MAP_SIZE);
#else
    /* Simulated iOS device mode (CODE_PATCHED_AT_BUILD=1): pre-patch image, seal code PROT_READ|PROT_EXEC, verify no RX writes! */
    uint32_t veneer[BOTW190_IOS_CHEATS_STUB_WORDS], branches[BOTW190_IOS_CHEATS_SITE_COUNT];
    CHECK(botw190_ios_cheats_build(FAKE_TEXT_END, FAKE_DATA_OFF, veneer, branches) == 1, "ios: build");
    memcpy(base + botw190_ios_cheats_stub_at(FAKE_TEXT_END), veneer, sizeof veneer);
    for (unsigned i = 0; i < BOTW190_IOS_CHEATS_SITE_COUNT; i++)
        memcpy(base + botw190_ios_cheat_sites[i].off, &branches[i], 4);
    CHECK(mprotect(base, FAKE_DATA_OFF, PROT_READ | PROT_EXEC) == 0, "ios: mprotect RX");

    /* Default unset TOTK_BOTW_CHEATS => mask 0 */
    unsetenv("TOTK_BOTW_CHEATS");
    patch_botw190_ios_cheats(&m);
    CHECK(runtime_botw190_ios_cheats_available() == 1 && runtime_botw190_ios_cheats_mask() == 0u, "ios: default off");

    /* Explicit TOTK_BOTW_CHEATS => parsed into writable data page without touching RX pages */
    setenv("TOTK_BOTW_CHEATS", "durability,arrows", 1);
    patch_botw190_ios_cheats(&m);
    CHECK(runtime_botw190_ios_cheats_mask() == (BOTW190_IOS_CHEAT_DURABILITY | BOTW190_IOS_CHEAT_ARROWS), "ios: env mask");

    /* Runtime toggle updates RW data page only */
    CHECK(runtime_botw190_ios_cheat_set(BOTW190_IOS_CHEAT_INVINCIBLE, 1) == 1, "ios: toggle inv on");
    CHECK(runtime_botw190_ios_cheats_mask() == (BOTW190_IOS_CHEAT_DURABILITY | BOTW190_IOS_CHEAT_INVINCIBLE | BOTW190_IOS_CHEAT_ARROWS), "ios: inv on");
    CHECK(runtime_botw190_ios_cheat_set(BOTW190_IOS_CHEAT_DURABILITY, 0) == 1, "ios: toggle dur off");
    CHECK(runtime_botw190_ios_cheats_mask() == (BOTW190_IOS_CHEAT_INVINCIBLE | BOTW190_IOS_CHEAT_ARROWS), "ios: dur off");

    /* Tampered embedded RX word must trigger runtime_fail */
    CHECK(mprotect(base, FAKE_DATA_OFF, PROT_READ | PROT_WRITE) == 0, "ios: mprotect RW for tamper");
    uint32_t badw = 0xd503201fu;
    memcpy(base + botw190_ios_cheat_sites[0].off, &badw, 4);
    CHECK(mprotect(base, FAKE_DATA_OFF, PROT_READ | PROT_EXEC) == 0, "ios: mprotect RX again");
    volatile int caught = 0;
    g_fail_armed = 1;
    if (setjmp(g_fail_jmp) == 0) {
        patch_botw190_ios_cheats(&m);
    } else {
        caught = 1;
    }
    g_fail_armed = 0;
    CHECK(caught == 1 && strstr(g_fail_msg, "not patched at build time") != NULL, "ios tamper caught: %s", g_fail_msg);
#endif

    munmap(base, FAKE_MAP_SIZE);
    printf("{\"probe\":\"game-patches-botw-mode\",\"ios_build\":%d,\"checks\":%d,\"failures\":%d}\n",
           CODE_PATCHED_AT_BUILD, checks, failures);
    return failures ? 1 : 0;
}
'''
        gfx = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        with tempfile.TemporaryDirectory(prefix='botw190-wiring-') as tmp:
            for label, extra_defs in (
                ('mac_and_export', []),
                ('ios_device_rx', ['-DTARGET_OS_IPHONE=1']),
            ):
                with self.subTest(mode=label):
                    c = Path(tmp) / f'{label}.c'
                    exe = Path(tmp) / label
                    # For ios_device_rx, override CODE_PATCHED_AT_BUILD cleanly without breaking macOS system headers.
                    src_text = harness
                    if extra_defs:
                        src_text = src_text.replace(
                            '#include "game_patches_botw.c"',
                            '#include <TargetConditionals.h>\n#undef TARGET_OS_IPHONE\n#define TARGET_OS_IPHONE 1\n#include "game_patches_botw.c"',
                        )
                    c.write_text(src_text)
                    build = subprocess.run(
                        ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                         '-Wno-unused-function', '-Wno-deprecated-declarations', '-Wno-unused-variable',
                         '-DGAME_BOTW=1', '-DGAME_BOTW190=1',
                         '-I', str(ROOT / 'games/totk/runtime'), '-I', str(gfx / 'include'),
                         '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip', '-framework', 'CoreFoundation',
                         str(c), '-o', str(exe)],
                        capture_output=True, text=True, timeout=60,
                    )
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('"failures":0}', run.stdout)


if __name__ == '__main__':
    unittest.main()
