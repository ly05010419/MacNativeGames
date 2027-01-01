// The reflection parser's check of the driver-segment words a translated shader reads (games/totk nvn_refl.m), compiled
// without game files. The translator lists the words it found no fill for (drv_unfillable), from its own copy of the
// replay's table (tools/totk_xlate/Service.cs DrvFillC0); the replay fills what nvn_mtl.m driver_bank_fill writes. The
// two copies drifted: since 2026-11-12 (3254273a) the replay gives a compute shader the dispatch's thread-group counts at
// c0+0x4, 0x8 and 0xc too, where NVN2 compute shaders read them (seedds/nxnative dmsh_abi.h DMSH_C0_DISPATCH_NVN2),
// while the translator's copy has only 0x200. Tears of the Kingdom NS2's compute shaders f841011d and 41463eb7 number
// their groups gy * c0[0x4] + gx; the parser refused them from the translator's list and the game stopped at its first
// such dispatch (2026-12-10). A word the replay fills is accepted; every other listed word still refuses the shader.
// Vertex c0+0x644 is the draw's base instance (nvn_refl.h NVN_C0_BASE_INSTANCE): Pokopia's 8 instanced vertex shaders
// read it and were refused until 2026-12-11; the replay writes it for a vertex shader whose drv_reads list it (drv_binst).
// Built twice: with GAME_NS2 (Switch 2 games) and without (Switch 1 games, whose c0+0x4 has no known meaning).
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <string.h>
#import "nvn_refl.h"

static int cases, failures;

static void expect(NSString *stage, NSArray *unfillable, int accepted, const char *mentions, const char *what) {
    NSMutableDictionary *j = [@{@"route": @"B", @"bindings": @[], @"stage": stage} mutableCopy];
    if (unfillable) j[@"drv_unfillable"] = unfillable;
    nvn_refl o; char err[256] = "";
    int failed = nvn_refl_from_json(j, &o, err, sizeof err);
    free(o.c1);
    cases++;
    if (failed == accepted) { failures++; printf("FAIL %s: %s (%s)\n", what, accepted ? "refused" : "accepted", err); return; }
    if (mentions && !strstr(err, mentions)) { failures++; printf("FAIL %s: the reason does not name %s (%s)\n", what, mentions, err); }
}

/* drv_binst: the vertex shader reads the draw's base instance, from the translator's drv_reads */
static void binst(NSDictionary *drv_reads, int expected, const char *what) {
    NSDictionary *j = @{@"route": @"B", @"bindings": @[], @"stage": @"vs", @"drv_reads": drv_reads};
    nvn_refl o; char err[256] = "";
    int failed = nvn_refl_from_json(j, &o, err, sizeof err);
    free(o.c1);
    cases++;
    if (failed || o.drv_binst != expected) { failures++; printf("FAIL %s: drv_binst %d, expected %d (%s)\n", what, o.drv_binst, expected, err); }
}

/* Legacy vec4-only reflection JSON (e.g. 2026-11-09 iOS libtotk_xlate.a without word_offsets) verified against MSL. */
static void expect_msl(NSString *stage, NSDictionary *drv_reads, NSArray *unfillable, NSString *msl, int accepted, int want_binst, const char *what) {
    NSDictionary *j = @{@"route": @"B", @"bindings": @[], @"stage": stage, @"drv_reads": drv_reads, @"drv_unfillable": unfillable};
    nvn_refl o; char err[256] = "";
    int failed = nvn_refl_from_json_msl(j, msl, &o, err, sizeof err);
    free(o.c1);
    cases++;
    if (failed == accepted) { failures++; printf("FAIL %s: %s (%s)\n", what, accepted ? "refused" : "accepted", err); return; }
    if (accepted && want_binst >= 0 && o.drv_binst != want_binst) { failures++; printf("FAIL %s: drv_binst %d, expected %d\n", what, o.drv_binst, want_binst); }
}

int main(void) {
    @autoreleasepool {
        expect(@"cs", nil, 1, NULL, "a shader with no unfilled words");
        expect(@"cs", @[], 1, NULL, "an empty list");
        expect(@"cs", @[@"c0+0x200", @"c0+0x40c"], 1, NULL, "compute: NVN's thread-group counts and the storage table");
        expect(@"cs", @[@"c0+0x410"], 0, "c0+0x410", "compute: past the storage table");
        expect(@"cs", @[@"c0+0x0"], 0, "c0+0x0", "compute: c0+0x0, which the replay leaves 0");
        expect(@"cs", @[@"c0+0x10"], 0, "c0+0x10", "compute: c0+0x10, past the counts");
        expect(@"cs", @[@"c0 dynamic index"], 0, "dynamic", "compute: a computed index");
        expect(@"cs", @[@"c0+0x4x"], 0, "c0+0x4x", "an entry the parser cannot read");
        expect(@"vs", @[@"c0+0x610"], 1, NULL, "vertex: the point-size limit");
        expect(@"vs", @[@"c0+0x614"], 0, "c0+0x614", "vertex: the word after the point-size limit");
        expect(@"vs", @[@"c0+0x4"], 0, "c0+0x4", "vertex: the compute counts' words are not the vertex stage's");
        expect(@"ps", @[@"c0+0x510", @"c0+0x60c"], 1, NULL, "fragment: the storage table");
        expect(@"ps", @[@"c0+0x610"], 0, "c0+0x610", "fragment: past the storage table");
        expect(@"ps", @[@"c2+0x168", @"c2+0x20"], 1, NULL, "c2: texture handles");
        expect(@"ps", @[@"c2+0x164"], 0, "c2+0x164", "c2: between the image and texture tables");
        expect(@"gs", @[@"c0+0x410"], 0, "c0+0x410", "geometry: a stage the replay's table does not describe keeps the translator's verdict");
        expect(@"vs", @[@"c0+0x644"], 1, NULL, "vertex: the draw's base instance (Pokopia's instanced vertex shaders)");
        expect(@"vs", @[@"c0+0x640"], 0, "c0+0x640", "vertex: c0+0x640 (added to the vertex ID, not established)");
        expect(@"vs", @[@"c0+0x648"], 0, "c0+0x648", "vertex: the word after the base instance");
        expect(@"ps", @[@"c0+0x644"], 0, "c0+0x644", "fragment: a base instance only the vertex stage's c0 holds");
        expect(@"cs", @[@"c0+0x644"], 0, "c0+0x644", "compute: a dispatch has no base instance");
        binst(@{@"0": @{@"vec4_offsets": @[@1600], @"word_offsets": @[@1604], @"dynamic": @NO}}, 1, "c0 word 0x644 (Pokopia's 71a56745)");
        binst(@{@"0": @{@"vec4_offsets": @[@1600], @"word_offsets": @[@1600], @"dynamic": @NO}}, 0, "c0 word 0x640 only");
        binst(@{@"0": @{@"vec4_offsets": @[], @"word_offsets": @[], @"dynamic": @YES}}, 1, "a computed c0 index may land on the base instance");
        binst(@{@"2": @{@"vec4_offsets": @[@1600], @"word_offsets": @[@1604], @"dynamic": @NO}}, 0, "c2+0x644 is a sampler handle");
        {
            NSDictionary *legacy_vs = @{@"0": @{@"vec4_offsets": @[@1600], @"dynamic": @NO}};
            expect_msl(@"vs", legacy_vs, @[@"c0+0x640"],
                       @"struct S { constant _16* vp_c0 [[id(0)]]; }; int x = as_type<int>((*spvDescriptorSet0.vp_c0)._m0[100].y);",
                       1, 1, "legacy vec4-only vs c0[100].y (c0+0x644) accepted and sets drv_binst");
            expect_msl(@"vs", legacy_vs, @[@"c0+0x640"],
                       @"int x = as_type<int>((*spvDescriptorSet0.vp_c0)._m0[100].x);",
                       0, -1, "legacy vec4-only vs c0[100].x (c0+0x640) still refused");
            expect_msl(@"vs", legacy_vs, @[@"c0+0x640"],
                       @"int x = as_type<int>((*spvDescriptorSet0.vp_c0)._m0[0100].y);",
                       0, -1, "legacy vec4-only vs octal/leading-zero [0100].y refused");
        }
        {
            /* c2+0x160 has unfilled .x/.y (0x160/0x164) and filled .z/.w (0x168/0x16c);
               c2+0x960 has filled .x/.y (0x960/0x964) and unfilled .z/.w (0x968/0x96c).
               Legacy vec4-only entries must verify every read word in the bank and never
               short-circuit on a filled base word (0x960) or skip another vec4 (0x960.z). */
            NSDictionary *legacy_c2_160 = @{@"2": @{@"vec4_offsets": @[@0x160], @"dynamic": @NO}};
            NSDictionary *legacy_c2_960 = @{@"2": @{@"vec4_offsets": @[@0x960], @"dynamic": @NO}};
            NSDictionary *legacy_c2_mix = @{@"2": @{@"vec4_offsets": @[@0x160, @0x960], @"dynamic": @NO}};
            expect_msl(@"ps", legacy_c2_160, @[@"c2+0x160"],
                       @"uint h = (*spvDescriptorSet0.fp_c2)._m0[22].y;",
                       0, -1, "legacy vec4-only ps c2[22].y (unfilled c2+0x164) refused");
            expect_msl(@"ps", legacy_c2_160, @[@"c2+0x160"],
                       @"uint h = (*spvDescriptorSet0.fp_c2)._m0[22].z;",
                       1, -1, "legacy vec4-only ps c2[22].z (filled c2+0x168) accepted");
            expect_msl(@"ps", legacy_c2_960, @[@"c2+0x960"],
                       @"uint h = (*spvDescriptorSet0.fp_c2)._m0[150].z;",
                       0, -1, "legacy vec4-only ps c2[150].z (unfilled c2+0x968) refused despite filled base c2+0x960");
            expect_msl(@"ps", legacy_c2_960, @[@"c2+0x960"],
                       @"uint h = (*spvDescriptorSet0.fp_c2)._m0[150].x;",
                       1, -1, "legacy vec4-only ps c2[150].x (filled c2+0x960) accepted");
            expect_msl(@"ps", legacy_c2_960, @[@"c2+0x960"], nil,
                       0, -1, "legacy vec4-only ps c2+0x960 without MSL refused when .z/.w are unfilled");
            expect_msl(@"ps", @{@"2": @{@"vec4_offsets": @[@32, @(4294967328ULL)], @"dynamic": @NO}}, @[@"c2+0x20"], nil,
                       0, -1, "legacy vec4-only ps without MSL refuses >32-bit vec4_offsets entry (no narrowing)");
            expect_msl(@"ps", @{@"2": @{@"vec4_offsets": @[@32, @32.5], @"dynamic": @NO}}, @[@"c2+0x20"], nil,
                       0, -1, "legacy vec4-only ps without MSL refuses fractional vec4_offsets entry");
            expect_msl(@"ps", legacy_c2_mix, @[@"c2+0x160"],
                       @"uint a = (*spvDescriptorSet0.fp_c2)._m0[22].z; uint b = (*spvDescriptorSet0.fp_c2)._m0[150].z;",
                       0, -1, "legacy vec4-only ps mixed c2[22].z + unflagged c2[150].z (0x968) refused");
            expect_msl(@"ps", legacy_c2_mix, @[@"c2+0x160"],
                       @"uint a = (*spvDescriptorSet0.fp_c2)._m0[22].z; uint b = (*spvDescriptorSet0.fp_c2)._m0[150].x;",
                       1, -1, "legacy vec4-only ps mixed c2[22].z + c2[150].x (both filled) accepted");
            expect(@"cs", @[@"c0+0x100000004"], 0, "c0+0x100000004", "over-wide >32-bit hex offset refused (no %x truncation)");
        }
#ifdef GAME_NS2
        expect(@"cs", @[@"c0+0x4"], 1, NULL, "NVN2 compute: the x count (Tears of the Kingdom NS2's f841011d, 41463eb7)");
        expect(@"cs", @[@"c0+0x8", @"c0+0xc"], 1, NULL, "NVN2 compute: the y and z counts");
        expect(@"cs", @[@"c0+0x4", @"c0+0x0"], 0, "c0+0x0", "NVN2 compute: one unfilled word refuses the shader");
        {   // the reason names only what is unfilled
            NSDictionary *j = @{@"route": @"B", @"bindings": @[], @"stage": @"cs", @"drv_unfillable": @[@"c0+0x4", @"c0+0x0"]};
            nvn_refl o; char err[256] = ""; nvn_refl_from_json(j, &o, err, sizeof err); free(o.c1); cases++;
            if (strstr(err, "c0+0x4")) { failures++; printf("FAIL the reason names c0+0x4, which the replay fills (%s)\n", err); }
        }
        {
            NSDictionary *legacy_cs = @{@"0": @{@"vec4_offsets": @[@0], @"dynamic": @NO}};
            NSDictionary *modern_cs = @{@"0": @{@"vec4_offsets": @[@0], @"word_offsets": @[@0], @"dynamic": @NO}};
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"struct S { constant _16* cp_c0 [[id(0)]]; }; int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                       1, -1, "legacy vec4-only NVN2 cs f841011d reading cp_c0._m0[0].y (c0+0x4) accepted");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"uint3 v = (*spvDescriptorSet0.cp_c0)._m0[0u].yzw;",
                       1, -1, "legacy vec4-only NVN2 cs reading cp_c0._m0[0u].yzw (c0+0x4..0xc) accepted");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"uint2 v = (*spvDescriptorSet0.cp_c0)._m0[0].xy;",
                       0, -1, "legacy vec4-only NVN2 cs reading mixed unfilled .xy refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].x);",
                       0, -1, "legacy vec4-only NVN2 cs reading cp_c0._m0[0].x (c0+0x0) refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"float4 v = (*spvDescriptorSet0.cp_c0)._m0[0];",
                       0, -1, "legacy vec4-only NVN2 cs reading whole cp_c0._m0[0] refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"helper(spvDescriptorSet0.cp_c0); int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                       0, -1, "legacy vec4-only NVN2 cs passing cp_c0 to helper refused conservatively");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = as_type<int>(helper(ds.cp_c0)._m0[0].y);",
                       0, -1, "legacy vec4-only NVN2 cs helper(ds.cp_c0)._m0[0].y call result refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = as_type<int>(helper (*ds.cp_c0)._m0[0].y);",
                       0, -1, "legacy vec4-only NVN2 cs helper (*ds.cp_c0)._m0[0].y with space refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = as_type<int>(helper/*c*/(*ds.cp_c0)._m0[0].y);",
                       0, -1, "legacy vec4-only NVN2 cs helper/*c*/(*ds.cp_c0)._m0[0].y refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = helper<int>(*ds.cp_c0)._m0[0].y;",
                       0, -1, "legacy vec4-only NVN2 cs template call helper<int>(*ds.cp_c0)._m0[0].y refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = (helper)(*ds.cp_c0)._m0[0].y;",
                       0, -1, "legacy vec4-only NVN2 cs paren callee (helper)(*ds.cp_c0)._m0[0].y refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"int x = fn[0](*ds.cp_c0)._m0[0].y;",
                       0, -1, "legacy vec4-only NVN2 cs indexed callee fn[0](*ds.cp_c0)._m0[0].y refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"return (*spvDescriptorSet0.cp_c0)._m0[0].y;",
                       1, -1, "legacy vec4-only NVN2 cs return (*ds.cp_c0)._m0[0].y accepted");
            {
                NSDictionary *legacy_cs_cross = @{
                    @"0": @{@"vec4_offsets": @[@0], @"dynamic": @NO},
                    @"2": @{@"vec4_offsets": @[@0x960], @"dynamic": @NO},
                };
                expect_msl(@"cs", legacy_cs_cross, @[@"c0+0x0"],
                           @"uint a = (*spvDescriptorSet0.cp_c0)._m0[0].y; uint b = (*spvDescriptorSet0.cp_c2)._m0[150].z;",
                           0, -1, "legacy vec4-only NVN2 cs cross-bank c0[0].y + unflagged c2[150].z (0x968) refused");
                expect_msl(@"cs", legacy_cs_cross, @[@"c0+0x0"],
                           @"uint a = (*spvDescriptorSet0.cp_c0)._m0[0].y; uint b = (*spvDescriptorSet0.cp_c2)._m0[150].x;",
                           1, -1, "legacy vec4-only NVN2 cs cross-bank c0[0].y + c2[150].x (both filled) accepted");
            }
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"/* (*spvDescriptorSet0.cp_c0)._m0[0].y */ int x = 0;",
                       0, -1, "legacy vec4-only NVN2 cs comment-only forged deref refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"const char *s = \"(*spvDescriptorSet0.cp_c0)._m0[0].y\";",
                       0, -1, "legacy vec4-only NVN2 cs string-literal forged deref refused");
            expect_msl(@"cs", legacy_cs, @[@"c0+0x0"],
                       @"// (*spvDescriptorSet0.cp_c0)._m0[0].x\nint x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                       1, -1, "legacy vec4-only NVN2 cs ignores commented-out read and accepts real .y read");
            expect_msl(@"cs", @{@"0": @{@"vec4_offsets": @[@0], @"dynamic": @YES}}, @[@"c0+0x0"],
                       @"int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                       0, -1, "legacy vec4-only NVN2 cs with dynamic=true refused");
            expect_msl(@"cs", modern_cs, @[@"c0+0x0"],
                       @"int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                       0, -1, "modern json with word_offsets keeps exact word verdict");
        }
        printf("%d reflection driver-word cases (NVN2)\n", cases);
#else
        expect(@"cs", @[@"c0+0x4"], 0, "c0+0x4", "NVN compute: c0+0x4 has no known meaning in Switch 1 games");
        expect_msl(@"cs", @{@"0": @{@"vec4_offsets": @[@0], @"dynamic": @NO}}, @[@"c0+0x0"],
                   @"int x = as_type<int>((*spvDescriptorSet0.cp_c0)._m0[0].y);",
                   0, -1, "Switch 1 refuses legacy vec4-only cs cp_c0._m0[0].y");
        printf("%d reflection driver-word cases (NVN)\n", cases);
#endif
    }
    return failures != 0;
}
