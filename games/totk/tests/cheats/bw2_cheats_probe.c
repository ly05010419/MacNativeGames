/* Probe for every MacNativeGames built-in cheat for Breath of the Wild NS2 Edition (GAME_BOTW2, 417ADA05F4C747CD).
   Runs the real interpreter (runtime/cheat_vm.c) over runtime/cheats_mng.h and verifies for all 12 code cheats:
     1. Every code write (04000000) is guarded by a retail-word check (14050000), 4-byte aligned, inside .text, and any
        emitted B/BL stays inside .text (never a code cave).
     2. Independent regression table: every cheat's exact name, site list, write order, and atomic group membership match
        hardcoded expectations (so accidentally splitting an atomic group or reordering a transient-free sequence fails).
     3. Matching retail words write every target patch word cleanly, and a second run is idempotent (0 writes).
     4. Disabling the cheat (reverse-order WriteLog restore matching runtime/cheats.c) restores 100% of retail words.
     5. Mismatched words (both all-mismatch and single-word mismatch per atomic group) suppress writes completely.
     6. All 12 cheats enabled simultaneously have zero address overlap and 100% clean full restore.
   Prints one JSON line; exit 1 on any failure. */
#include "cheat_vm.h"
#include "cheats_mng.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GAME_BOTW2
#error "bw2_cheats_probe.c must be compiled with -DGAME_BOTW2=1"
#endif

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

enum {
    CODE_END = 0x16627f0u,
    MAIN_SIZE = 0x1663000u,
    EXPECT_SECTIONS = 13, /* 1 heading + 12 cheats */
    MAX_CHEATS = 32,
    MAX_SITES = 32,
    MAX_ALL_SITES = 128,
};
#define EXPECT_BID "417ADA05F4C747CD"

typedef struct {
    uint32_t off;
    uint32_t retail;
    uint32_t patch;
    int group;
} Site;

typedef struct {
    uint32_t off;
    int group;
} ExpectSite;

typedef struct {
    const char *name;
    int ngroups;
    int nsites;
    ExpectSite sites[MAX_SITES];
} ExpectCheat;

/* Hardcoded independent ground truth for cheat order, write order, and atomic group membership.
   Splitting any multi-word atomic group (e.g. the 5-word EventFlow AddRupee guard) or changing transient-free write
   order will fail verification even if the generated cheat syntax itself stays well-formed. */
static const ExpectCheat EXPECT_CHEATS[EXPECT_SECTIONS - 1] = {
    {
        "MNG: Equipment Never Wears Out", 1, 2,
        {{0x428b84, 0}, {0x428b98, 0}},
    },
    {
        "MNG: Invincible (Including Ice Water)", 3, 3,
        {{0x96183c, 0}, {0x95f3e8, 1}, {0x95f3c8, 2}},
    },
    {
        "MNG: Infinite Stamina", 1, 1,
        {{0x961b20, 0}},
    },
    {
        "MNG: Infinite Arrows", 1, 1,
        {{0xa3c544, 0}},
    },
    {
        "MNG: Master Sword Never Loses Energy", 2, 2,
        {{0x421930, 0}, {0x9704c8, 1}},
    },
    {
        "MNG: Instant Champion Abilities", 7, 7,
        {{0x97044c, 0}, {0x970468, 1}, {0x970484, 2}, {0x9704a0, 3}, {0x930ab8, 4}, {0x978c70, 5}, {0x978a9c, 6}},
    },
    {
        "MNG: Items & Materials Never Decrease", 6, 8,
        {{0xa40dbc, 0}, {0xa3d1fc, 1}, {0xa3e7ac, 2}, {0xa42fc8, 3},
         {0xa3e27c, 4}, {0xa3e280, 4},
         {0xa3c0a0, 5}, {0xa3c010, 5}},
    },
    {
        "MNG: Rupees Never Decrease", 4, 8,
        {{0xb2ec94, 0}, {0xb2eccc, 1}, {0x2ac4b8, 2},
         {0xe53a70, 3}, {0xe53a74, 3}, {0xe53a78, 3}, {0xe53a7c, 3}, {0xe53a6c, 3}},
    },
    {
        "MNG: One-Hit Kill", 1, 2,
        {{0x4264f8, 0}, {0x4264fc, 0}},
    },
    {
        "MNG: Move Speed 1.5x", 1, 1,
        {{0x971ec8, 0}},
    },
    {
        "MNG: Moon Jump", 6, 6,
        {{0x94a4a8, 0}, {0x916258, 1}, {0x94bacc, 2}, {0x94710c, 3}, {0x94ba54, 4}, {0x94b9b4, 5}},
    },
    {
        "MNG: Freeze Time of Day", 1, 1,
        {{0x12d283c, 0}},
    },
};

typedef struct {
    uint32_t off;
    uint32_t orig;
    uint32_t last;
} LogEntry;

typedef struct {
    LogEntry e[MAX_ALL_SITES];
    int n;
} WriteLog;

static uint8_t *main_mem;
static int writes;
static WriteLog *active_log;

static int ok(uint64_t a, unsigned n) {
    return a >= (uintptr_t)main_mem && a - (uintptr_t)main_mem <= MAIN_SIZE && n <= MAIN_SIZE - (a - (uintptr_t)main_mem);
}

static int rd(void *c, uint64_t a, void *out, unsigned n) {
    (void)c;
    if (!ok(a, n)) return 0;
    memcpy(out, (void *)(uintptr_t)a, n);
    return 1;
}

static int wr(void *c, uint64_t a, const void *in, unsigned n) {
    (void)c;
    if (!ok(a, n) || n != 4) return 0;
    uint32_t off = (uint32_t)(a - (uintptr_t)main_mem);
    uint32_t cur = 0, val = 0;
    memcpy(&cur, main_mem + off, 4);
    memcpy(&val, in, 4);
    if (cur == val) return 1;
    if (active_log) {
        int found = 0;
        for (int i = 0; i < active_log->n; i++) {
            if (active_log->e[i].off == off) {
                active_log->e[i].last = val;
                found = 1;
                break;
            }
        }
        if (!found && active_log->n < MAX_ALL_SITES) {
            active_log->e[active_log->n++] = (LogEntry){.off = off, .orig = cur, .last = val};
        }
    }
    memcpy(main_mem + off, &val, 4);
    writes++;
    return 1;
}

static uint32_t word_at(uint32_t off) {
    uint32_t w = 0;
    memcpy(&w, main_mem + off, 4);
    return w;
}

static void put_word(uint32_t off, uint32_t w) {
    memcpy(main_mem + off, &w, 4);
}

static void restore_log(WriteLog *l) {
    for (int i = l->n; i-- > 0;) {
        uint32_t cur = word_at(l->e[i].off);
        CHECK(cur == l->e[i].last, "restore mismatch at 0x%x: cur=0x%08x last=0x%08x", l->e[i].off, cur, l->e[i].last);
        if (cur == l->e[i].last) put_word(l->e[i].off, l->e[i].orig);
    }
    l->n = 0;
}

static void run_cheat(const Cheat *c, uint64_t *saved) {
    CheatEnv env = {.base = {(uintptr_t)main_mem, 0, 0, 0}, .read = rd, .write = wr, .saved = saved};
    char err[160] = "";
    CHECK(cheat_run(c, &env, err, sizeof err) == 1, "%s: cheat_run failed: %s", c->name, err);
}

/* Parse a guarded code cheat composed of patch() / patch_atomic() blocks:
   each block has k nested `14050000 off retail` guards, followed by k `04000000 off patch` writes, followed by k `20000000`. */
static int extract_sites(const Cheat *c, Site *out, int max_out, int *out_groups) {
    int n = 0, grp = 0;
    uint32_t g_off[MAX_SITES], g_ret[MAX_SITES];
    int depth = 0, writes_in_grp = 0;
    for (unsigned i = 0; i < c->n;) {
        unsigned len = cheat_insn_len(c->w, c->n, i);
        CHECK(len > 0, "%s: invalid insn at %u", c->name, i);
        if (!len) break;
        uint32_t op = c->w[i];
        if (op == 0x14050000u) {
            CHECK(len == 3 && writes_in_grp == 0 && depth < MAX_SITES, "%s: unexpected 14050000 at %u", c->name, i);
            g_off[depth] = c->w[i + 1];
            g_ret[depth] = c->w[i + 2];
            depth++;
        } else if (op == 0x04000000u) {
            CHECK(len == 3 && depth > 0, "%s: unguarded 04000000 at %u", c->name, i);
            uint32_t off = c->w[i + 1], val = c->w[i + 2];
            int match = -1;
            for (int d = 0; d < depth; d++) {
                if (g_off[d] == off) { match = d; break; }
            }
            CHECK(match >= 0, "%s: 04000000 at 0x%x has no matching 14050000 guard", c->name, off);
            CHECK((off & 3u) == 0 && off + 4u <= CODE_END, "%s: offset 0x%x out of .text", c->name, off);
            if ((val & 0x7C000000u) == 0x14000000u) {
                int64_t rel = (int64_t)((uint64_t)(val & 0x03FFFFFFu) << 38) >> 36;
                uint64_t to = (uint64_t)off + (uint64_t)rel;
                CHECK(to < CODE_END, "%s: B/BL at 0x%x targets 0x%llx outside .text", c->name, off, (unsigned long long)to);
            }
            if (match >= 0 && n < max_out) {
                out[n++] = (Site){.off = off, .retail = g_ret[match], .patch = val, .group = grp};
            }
            writes_in_grp++;
        } else if (op == 0x20000000u) {
            CHECK(depth > 0, "%s: stray 20000000 at %u", c->name, i);
            depth--;
            if (depth == 0) {
                CHECK(writes_in_grp > 0, "%s: empty guard group %d", c->name, grp);
                grp++;
                writes_in_grp = 0;
            }
        } else {
            CHECK(0, "%s: unexpected opcode 0x%08x at %u", c->name, op, i);
        }
        i += len;
    }
    CHECK(depth == 0 && n > 0, "%s: unbalanced guards (depth=%d, sites=%d)", c->name, depth, n);
    *out_groups = grp;
    return n;
}

static void verify_expected_groups(const Cheat *c, const ExpectCheat *exp, const Site *sites, int n, int ngroups) {
    CHECK(!strcmp(c->name, exp->name), "cheat name got '%s' want '%s'", c->name, exp->name);
    CHECK(ngroups == exp->ngroups, "%s: group count got %d want %d", c->name, ngroups, exp->ngroups);
    CHECK(n == exp->nsites, "%s: site count got %d want %d", c->name, n, exp->nsites);
    int limit = n < exp->nsites ? n : exp->nsites;
    for (int i = 0; i < limit; i++) {
        CHECK(sites[i].off == exp->sites[i].off && sites[i].group == exp->sites[i].group,
              "%s: site[%d] got (0x%x, grp=%d) want (0x%x, grp=%d)",
              c->name, i, sites[i].off, sites[i].group, exp->sites[i].off, exp->sites[i].group);
    }
}

static void verify_one_cheat(const Cheat *c, const ExpectCheat *exp, const Site *sites, int n, int ngroups) {
    uint64_t saved[16] = {0};
    WriteLog log = {.n = 0};

    verify_expected_groups(c, exp, sites, n, ngroups);

    /* 1. Retail match -> writes all n sites in exact expected write order. */
    for (int i = 0; i < n; i++) put_word(sites[i].off, sites[i].retail);
    writes = 0; active_log = &log;
    run_cheat(c, saved);
    CHECK(writes == n, "%s: retail match expected %d writes, got %d", c->name, n, writes);
    CHECK(log.n == n, "%s: WriteLog expected %d entries, got %d", c->name, n, log.n);
    for (int i = 0; i < n; i++) {
        CHECK(word_at(sites[i].off) == sites[i].patch, "%s: site 0x%x got 0x%08x want 0x%08x",
              c->name, sites[i].off, word_at(sites[i].off), sites[i].patch);
        if (i < log.n && i < exp->nsites) {
            CHECK(log.e[i].off == exp->sites[i].off,
                  "%s: WriteLog[%d] offset 0x%x != expected write order 0x%x",
                  c->name, i, log.e[i].off, exp->sites[i].off);
        }
    }

    /* 2. Idempotency -> second run performs 0 writes. */
    writes = 0;
    run_cheat(c, saved);
    CHECK(writes == 0, "%s: rerun expected 0 writes, got %d", c->name, writes);
    for (int i = 0; i < n; i++) {
        CHECK(word_at(sites[i].off) == sites[i].patch, "%s: rerun site 0x%x changed", c->name, sites[i].off);
    }

    /* 3. Disable -> restore puts back 100% of retail words. */
    active_log = NULL;
    restore_log(&log);
    for (int i = 0; i < n; i++) {
        CHECK(word_at(sites[i].off) == sites[i].retail, "%s: restore site 0x%x got 0x%08x want 0x%08x",
              c->name, sites[i].off, word_at(sites[i].off), sites[i].retail);
    }

    /* 4. Full mismatch -> 0 writes, memory untouched. */
    for (int i = 0; i < n; i++) put_word(sites[i].off, sites[i].retail ^ 0x5A5A5A5Au);
    writes = 0; active_log = &log;
    run_cheat(c, saved);
    CHECK(writes == 0 && log.n == 0, "%s: full mismatch wrote %d words", c->name, writes);
    for (int i = 0; i < n; i++) {
        CHECK(word_at(sites[i].off) == (sites[i].retail ^ 0x5A5A5A5Au), "%s: mismatch site 0x%x modified", c->name, sites[i].off);
    }

    /* 5. Single-word mismatch within each hardcoded expected group -> entire expected group suppressed. */
    for (int g = 0; g < exp->ngroups; g++) {
        for (int p = 0; p < exp->nsites && p < n; p++) {
            if (exp->sites[p].group != g) continue;
            for (int i = 0; i < n; i++) put_word(sites[i].off, sites[i].retail);
            put_word(exp->sites[p].off, sites[p].retail ^ 1u);
            writes = 0; log.n = 0; active_log = &log;
            run_cheat(c, saved);
            for (int i = 0; i < exp->nsites && i < n; i++) {
                if (exp->sites[i].group != g) continue;
                uint32_t want = (i == p) ? (sites[i].retail ^ 1u) : sites[i].retail;
                CHECK(word_at(exp->sites[i].off) == want,
                      "%s: expected group %d partial mismatch (p=%d) leaked write at 0x%x",
                      c->name, g, p, exp->sites[i].off);
            }
            active_log = NULL;
            restore_log(&log);
        }
    }
}

int main(void) {
    static Cheat cs[MAX_CHEATS];
    char err[128] = "";
    main_mem = calloc(1, MAIN_SIZE);
    if (!main_mem) { fprintf(stderr, "oom\n"); return 1; }

    int n = cheat_parse(mng_cheats_text, cs, MAX_CHEATS, err, sizeof err);
    CHECK(n == EXPECT_SECTIONS, "expected %d sections, got %d (%s)", EXPECT_SECTIONS, n, err);
    CHECK(!strcmp(MNG_CHEATS_BID, EXPECT_BID), "bid=%s want %s", MNG_CHEATS_BID, EXPECT_BID);
    CHECK(n > 0 && !strcmp(cs[0].name, "MacNativeGames") && cs[0].n == 0, "heading mismatch: %s (%u)", cs[0].name, cs[0].n);

    Site all_sites[MAX_ALL_SITES];
    int total_sites = 0;
    for (int k = 1; k < n && k < EXPECT_SECTIONS; k++) {
        Site sites[MAX_SITES];
        int ngroups = 0;
        int ns = extract_sites(&cs[k], sites, MAX_SITES, &ngroups);
        verify_one_cheat(&cs[k], &EXPECT_CHEATS[k - 1], sites, ns, ngroups);
        for (int i = 0; i < ns; i++) {
            for (int j = 0; j < total_sites; j++) {
                CHECK(all_sites[j].off != sites[i].off, "duplicate write offset 0x%x in %s", sites[i].off, cs[k].name);
            }
            if (total_sites < MAX_ALL_SITES) all_sites[total_sites++] = sites[i];
        }
    }

    /* 6. All 12 cheats active together, then all disabled and restored cleanly. */
    uint64_t saved[16] = {0};
    WriteLog logs[MAX_CHEATS];
    memset(logs, 0, sizeof logs);
    for (int i = 0; i < total_sites; i++) put_word(all_sites[i].off, all_sites[i].retail);
    writes = 0;
    for (int k = 1; k < n; k++) {
        active_log = &logs[k];
        run_cheat(&cs[k], saved);
    }
    CHECK(writes == total_sites, "all-on expected %d writes, got %d", total_sites, writes);
    for (int i = 0; i < total_sites; i++) {
        CHECK(word_at(all_sites[i].off) == all_sites[i].patch, "all-on site 0x%x not patched", all_sites[i].off);
    }
    active_log = NULL;
    for (int k = n - 1; k >= 1; k--) restore_log(&logs[k]);
    for (int i = 0; i < total_sites; i++) {
        CHECK(word_at(all_sites[i].off) == all_sites[i].retail, "all-off site 0x%x not restored", all_sites[i].off);
    }

    free(main_mem);
    printf("{\"probe\":\"bw2-cheats\",\"build\":\"%s\",\"cheats\":%d,\"sites\":%d,\"checks\":%d,\"failures\":%d}\n",
           MNG_CHEATS_BID, n - 1, total_sites, checks, failures);
    return failures ? 1 : 0;
}
