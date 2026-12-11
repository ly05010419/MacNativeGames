/* The test driver inserts production driver_bank_cache, g_draw_binst, driver_bank_fill, driver_bank_same,
   driver_bank_keep and driver_bank_binst here (nvn_mtl.m). Vertex c0+0x644 is the draw's base instance (nvn_refl.h
   NVN_C0_BASE_INSTANCE): Pokopia's 8 instanced vertex shaders index their per-instance data by
   (gl_InstanceIndex - gl_BaseInstance) + c0[0x644]. The bank of a shader that reads it holds the draw's base instance,
   a cached bank never serves a draw at another base instance, and the banks of the shaders that do not read it are
   unchanged (0 there, no new bank per base instance). No Metal device or game data needed. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "nvn_obj.h"
#import "nvn_refl.h"
#include <stdio.h>
#include <string.h>

#define RED_ONCE(k, ...) ((void)0)

static struct { p_bind_buf ubo[6][16], ssbo[6][16]; uint64_t tex[6][128], samp[6][128]; } S;
static uint32_t g_dispatch_grid[3];

@interface NvShader : NSObject { @public nvn_refl rf; uint32_t ab_binst; } @end
@implementation NvShader @end

/* PRODUCTION_CACHE */

/* PRODUCTION_BANK */

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static uint32_t word(const uint8_t *d, unsigned off) { uint32_t v; memcpy(&v, d + off, 4); return v; }

int main(void) {
    @autoreleasepool {
        static uint8_t d[0xA00], e[0xA00];
        S.ssbo[0][1] = (p_bind_buf){0, 1, 0x1000, 64};
        S.samp[0][27] = 0x77;   // c2's sampler 27 is the word at 0x640: c2+0x644 is its upper half

        driver_bank_fill(d, 0, 0, 61);
        CHECK(word(d, NVN_C0_BASE_INSTANCE) == 61, "vertex c0+0x644 is %u, not the draw's base instance 61", word(d, NVN_C0_BASE_INSTANCE));
        CHECK(word(d, 0x640) == 0, "vertex c0+0x640 (added to the vertex ID, not established) is %u, not 0", word(d, 0x640));
        { float ps; memcpy(&ps, d + 0x610, 4); CHECK(ps == 2047.9375f, "the vertex point-size limit moved (%g)", ps); }
        CHECK(word(d, 0x120) == 0x1000, "the vertex storage table moved");
        driver_bank_fill(d, 0, 1, 61);
        CHECK(word(d, NVN_C0_BASE_INSTANCE) == 0, "fragment c0+0x644 is %u: only the vertex stage's is known", word(d, NVN_C0_BASE_INSTANCE));
        driver_bank_fill(d, 0, 5, 61);
        CHECK(word(d, NVN_C0_BASE_INSTANCE) == 0, "compute c0+0x644 is %u: a dispatch has no base instance", word(d, NVN_C0_BASE_INSTANCE));
        driver_bank_fill(d, 2, 0, 61);
        CHECK(word(d, 0x640) == 0x77 && word(d, 0x644) == 0, "c2's sampler table changed with the base instance (%#x %#x)", word(d, 0x640), word(d, 0x644));

        /* the cache: a bank is the one driver_bank_fill would write now */
        driver_bank_cache c = {0};
        driver_bank_keep(&c, 0, 0, 61);
        CHECK(driver_bank_same(&c, 0, 0, 61), "the bank of base instance 61 is not reused for another draw at 61");
        CHECK(!driver_bank_same(&c, 0, 0, 62), "the bank of base instance 61 served a draw at 62");
        CHECK(!driver_bank_same(&c, 0, 0, 0), "the bank of base instance 61 served a shader that does not read it");
        S.ssbo[0][1].size = 128;
        CHECK(!driver_bank_same(&c, 0, 0, 61), "a changed vertex storage binding kept the bank");
        S.ssbo[0][1].size = 64;
        driver_bank_keep(&c, 0, 1, 0);
        CHECK(driver_bank_same(&c, 0, 1, 0) && driver_bank_same(&c, 0, 1, 99), "fragment banks depend on a base instance they do not hold");
        /* whatever the base instances, a reused bank holds the bytes driver_bank_fill would write */
        const uint32_t bi[] = {0, 1, 61, 62, 0xffffffffu};
        for (int stage = 0; stage < 6; stage++) for (int bank = 0; bank <= 2; bank += 2)
            for (unsigned a = 0; a < 5; a++) for (unsigned b = 0; b < 5; b++) {
                driver_bank_cache k = {0};
                driver_bank_fill(d, bank, stage, bi[a]); driver_bank_keep(&k, bank, stage, bi[a]);
                if (!driver_bank_same(&k, bank, stage, bi[b])) continue;
                driver_bank_fill(e, bank, stage, bi[b]);
                CHECK(!memcmp(d, e, sizeof d), "stage %d bank %d: the bank of base instance %u served %u with other bytes", stage, bank, bi[a], bi[b]);
            }

        /* which base instance a shader's vertex c0 holds */
        NvShader *reader = [NvShader new], *other = [NvShader new];
        reader->rf.drv_binst = 1;
        g_draw_binst = 61;
        CHECK(driver_bank_binst(reader, 0, 0) == 61, "a vertex shader that reads c0+0x644 is given %u, not the draw's 61", driver_bank_binst(reader, 0, 0));
        CHECK(driver_bank_binst(other, 0, 0) == 0, "a vertex shader that does not read it is given %u", driver_bank_binst(other, 0, 0));
        CHECK(driver_bank_binst(reader, 2, 0) == 0, "c2 is given a base instance");
        CHECK(driver_bank_binst(reader, 0, 1) == 0, "a fragment shader is given a base instance");
        printf("%d driver bank base-instance checks\n", checks);
    }
    return failures != 0;
}
