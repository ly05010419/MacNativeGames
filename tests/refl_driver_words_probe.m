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
#ifdef GAME_NS2
        expect(@"cs", @[@"c0+0x4"], 1, NULL, "NVN2 compute: the x count (Tears of the Kingdom NS2's f841011d, 41463eb7)");
        expect(@"cs", @[@"c0+0x8", @"c0+0xc"], 1, NULL, "NVN2 compute: the y and z counts");
        expect(@"cs", @[@"c0+0x4", @"c0+0x0"], 0, "c0+0x0", "NVN2 compute: one unfilled word refuses the shader");
        {   // the reason names only what is unfilled
            NSDictionary *j = @{@"route": @"B", @"bindings": @[], @"stage": @"cs", @"drv_unfillable": @[@"c0+0x4", @"c0+0x0"]};
            nvn_refl o; char err[256] = ""; nvn_refl_from_json(j, &o, err, sizeof err); free(o.c1); cases++;
            if (strstr(err, "c0+0x4")) { failures++; printf("FAIL the reason names c0+0x4, which the replay fills (%s)\n", err); }
        }
        printf("%d reflection driver-word cases (NVN2)\n", cases);
#else
        expect(@"cs", @[@"c0+0x4"], 0, "c0+0x4", "NVN compute: c0+0x4 has no known meaning in Switch 1 games");
        printf("%d reflection driver-word cases (NVN)\n", cases);
#endif
    }
    return failures != 0;
}
