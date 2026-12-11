/* The order of a GOB's 16-byte pieces, per texture (tests/test_gob_order.py runs this).
   A texture's nvn_texdesc.gob_switch2 picks the Tegra X1's order (0) or the Switch 2's (1); an NVN2 device asks for the X1's
   with flag 0x10000 (nvn_tex.h), as Tears of the Kingdom, Nintendo Switch 2 Edition does for the Switch 1 game's files.
   usage: gob_order_probe cpu | gpu3 | gpu4   (exit 0 pass, 1 fail, 77 no Metal device / no Metal 4 here)
   cpu:  the device rule; both orders against hand formulas over a whole GOB; the Switch 2's is the X1's with offset bits
         5 and 6 exchanged; nvn_bl_offset is the X1's; nvn_swizzle / nvn_deswizzle place every byte where the texture's
         order says and read it back, and the other order does not.
   gpu3: nvn_deswz_gpu_encode (the untiling kernel) and nvn_texels_gpu_encode (ReadTexels / WriteTexels regions) give the
         CPU's bytes in both orders.
   gpu4: nvn_deswz_gpu_encode_m4, the encoder the game's uploads use, gives the CPU's bytes in both orders. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvn_tex.h"
#include "nvn_deswizzle.h"
#include "nvn_deswizzle_gpu.h"

_Static_assert(sizeof(nvn_texdesc) == 40, "the order bit takes a spare bit: texture objects keep their size (nvn_obj.h FITS)");

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; if (failures < 20) { fprintf(stderr, "FAIL line %d: ", __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } } while (0)

static uint32_t x1_hand(uint32_t x, uint32_t y) { return (x % 64 / 32) * 256 + (y % 8 / 2) * 64 + (x % 32 / 16) * 32 + (y % 2) * 16 + x % 16; }
static uint32_t s2_hand(uint32_t x, uint32_t y) {
    return (x % 64 / 32) * 256 + (y % 8 / 4) * 128 + (x % 32 / 16) * 64 + (y % 4 / 2) * 32 + (y % 2) * 16 + x % 16;
}
static uint32_t swap56(uint32_t o) { return (o & ~0x60u) | ((o >> 1) & 0x20u) | ((o << 1) & 0x40u); }

typedef struct { const char *name; int target, format; uint32_t w, h, depth, levels; unsigned level, layer; } tcase;
/* NVN targets: 1 = 2D, 2 = 3D, 4 = 2D array. Formats: 0x01 R8, 0x25 RGBA8, 0x41 BC1 (8-byte blocks), 0x4d BC7 (16). */
static const tcase k_cases[] = {
    {"R8 64x8", 1, 0x01, 64, 8, 1, 1, 0, 0},
    {"RGBA8 300x200 level 1", 1, 0x25, 300, 200, 1, 2, 1, 0},
    {"BC1 256x128", 1, 0x41, 256, 128, 1, 1, 0, 0},
    {"BC7 512x512 level 2", 1, 0x4d, 512, 512, 1, 3, 2, 0},
    {"RGBA8 3D 64x64x4", 2, 0x25, 64, 64, 4, 1, 0, 0},
    {"RGBA8 array 128x96, layer 2", 4, 0x25, 128, 96, 3, 1, 0, 2},
};

static nvn_texdesc desc_of(const tcase *c, unsigned s2) {
    nvn_texdesc d = {.target = c->target, .format = c->format, .width = c->w, .height = c->h, .depth = c->depth,
                     .levels = c->levels, .samples = 1, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5};
    d.gob_switch2 = s2;
    return d;
}

typedef struct { uint32_t rb, rows, slices, bpb; uint64_t base; unsigned th, td; size_t pitch, lin_size, size; } geom_t;
static int geom_of(const nvn_texdesc *d, const tcase *c, geom_t *g) {
    nvn_texlayout L; nvn_tex_layout(d, &L);
    if (nvn_deswizzle_geom(d, c->level, c->layer, &g->rb, &g->rows, &g->slices, &g->base, &g->th, &g->td, &g->bpb)) return -1;
    g->pitch = g->rb + 16; g->lin_size = g->pitch * g->rows * g->slices; g->size = L.size;
    return 0;
}
static void pattern(uint8_t *p, size_t n, unsigned seed) { for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(i * 7 + (i >> 8) * 3 + seed); }

static void cpu_checks(void) {
    CHECK(nvn_gob_switch2_of_device(0x10000) == 0, "flag 0x10000: the X1's order");
    CHECK(nvn_gob_switch2_of_device(0x10400) == 0, "flag 0x10400 (Xenoblade 2 NS2): the X1's order");
    CHECK(nvn_gob_switch2_of_device(0) == 1, "no flags: the Switch 2's order");
    CHECK(nvn_gob_switch2_of_device(0x400) == 1, "flag 0x400 alone: the Switch 2's order");
    for (uint32_t y = 0; y < 8; y++)
        for (uint32_t x = 0; x < 64; x++) {
            uint64_t a = nvn_bl_offset_order(x, y, 0, 64, 8, 0, 0, 0), b = nvn_bl_offset_order(x, y, 0, 64, 8, 0, 0, 1);
            CHECK(a == x1_hand(x, y), "X1 order at (%u, %u): %llu, hand %u", x, y, (unsigned long long)a, x1_hand(x, y));
            CHECK(b == s2_hand(x, y), "Switch 2 order at (%u, %u): %llu, hand %u", x, y, (unsigned long long)b, s2_hand(x, y));
            CHECK(b == swap56((uint32_t)a), "Switch 2 order at (%u, %u) is not the X1's with bits 5 and 6 exchanged", x, y);
        }
    for (unsigned th = 0; th < 5; th++)
        for (uint32_t i = 0; i < 4000; i += 37) {
            uint32_t x = i * 13 % 1024, y = i % 300, z = i % 3;
            CHECK(nvn_bl_offset(x, y, z, 1024, 300, th, 1) == nvn_bl_offset_order(x, y, z, 1024, 300, th, 1, 0),
                  "nvn_bl_offset is not the X1's order at (%u, %u, %u) th %u", x, y, z, th);
        }
    for (size_t k = 0; k < sizeof k_cases / sizeof *k_cases; k++)
        for (unsigned s2 = 0; s2 < 2; s2++) {
            const tcase *c = &k_cases[k]; nvn_texdesc d = desc_of(c, s2); geom_t g;
            if (geom_of(&d, c, &g)) { CHECK(0, "%s: no geometry", c->name); continue; }
            if (k == 0) CHECK(g.th == 0 && g.td == 0 && g.rb == 64 && g.rows == 8, "%s: one GOB (th %u)", c->name, g.th);
            uint8_t *lin = malloc(g.lin_size), *back = malloc(g.lin_size), *st = calloc(1, g.size);
            pattern(lin, g.lin_size, (unsigned)k + s2);
            CHECK(nvn_swizzle(&d, c->level, c->layer, lin, g.pitch, st) == 0, "%s order %u: swizzle", c->name, s2);
            size_t wrong = 0;
            for (uint32_t z = 0; z < g.slices; z++)
                for (uint32_t y = 0; y < g.rows; y++)
                    for (uint32_t x = 0; x < g.rb; x++)
                        wrong += st[g.base + nvn_bl_offset_order(x, y, z, g.rb, g.rows, g.th, g.td, s2)]
                                 != lin[((size_t)z * g.rows + y) * g.pitch + x];
            CHECK(!wrong, "%s order %u: %zu bytes not where the texture's order puts them", c->name, s2, wrong);
            memset(back, 0, g.lin_size);
            CHECK(nvn_deswizzle(&d, c->level, c->layer, st, back, g.pitch) == 0, "%s order %u: deswizzle", c->name, s2);
            size_t diff = 0;
            for (size_t r = 0; r < (size_t)g.rows * g.slices; r++) diff += memcmp(back + r * g.pitch, lin + r * g.pitch, g.rb) != 0;
            CHECK(!diff, "%s order %u: %zu rows differ after the round trip", c->name, s2, diff);
            nvn_texdesc other = d; other.gob_switch2 = !s2; memset(back, 0, g.lin_size);
            nvn_deswizzle(&other, c->level, c->layer, st, back, g.pitch);
            diff = 0;
            for (size_t r = 0; r < (size_t)g.rows * g.slices; r++) diff += memcmp(back + r * g.pitch, lin + r * g.pitch, g.rb) != 0;
            CHECK(diff, "%s order %u: read in the other order it is the same, so the order is not used", c->name, s2);
            free(lin); free(back); free(st);
        }
}

static id<MTLDevice> device_or_skip(void) {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev) { printf("no Metal device\n"); exit(77); }
    if (nvn_deswz_gpu_init(dev)) { fprintf(stderr, "FAIL: nvn_deswz_gpu_init\n"); exit(1); }
    return dev;
}

/* Storage laid out by the CPU (checked by cpu) in the texture's order, the GPU's linear copy compared with the source. */
static void gpu_untile(id<MTLDevice> dev, int metal4) {
    id<MTLCommandQueue> q3 = metal4 ? nil : [dev newCommandQueue];
    id<MTL4CommandQueue> q4 = nil; id<MTL4CommandAllocator> alloc = nil; id<MTL4ArgumentTable> table = nil;
    id<MTLSharedEvent> event = nil; uint64_t signal = 0;
    if (metal4) {
        NSError *error = nil;
        q4 = [dev newMTL4CommandQueue]; alloc = [dev newCommandAllocator]; event = [dev newSharedEvent];
        MTL4ArgumentTableDescriptor *ad = [[MTL4ArgumentTableDescriptor alloc] init]; ad.maxBufferBindCount = 3;
        table = [dev newArgumentTableWithDescriptor:ad error:&error];
        if (!q4 || !alloc || !table || !event) { fprintf(stderr, "FAIL: Metal 4 queue, allocator, table or event\n"); exit(1); }
    }
    for (size_t k = 0; k < sizeof k_cases / sizeof *k_cases; k++)
        for (unsigned s2 = 0; s2 < 2; s2++) @autoreleasepool {
            const tcase *c = &k_cases[k]; nvn_texdesc d = desc_of(c, s2); geom_t g;
            if (geom_of(&d, c, &g)) { CHECK(0, "%s: no geometry", c->name); continue; }
            uint8_t *lin = malloc(g.lin_size), *st = calloc(1, g.size);
            pattern(lin, g.lin_size, 40 + (unsigned)k + s2);
            nvn_swizzle(&d, c->level, c->layer, lin, g.pitch, st);
            id<MTLBuffer> src = [dev newBufferWithBytes:st length:g.size options:MTLResourceStorageModeShared];
            id<MTLBuffer> dst = [dev newBufferWithLength:g.lin_size options:MTLResourceStorageModeShared];
            memset(dst.contents, 0xa5, g.lin_size);
            int rc;
            if (!metal4) {
                id<MTLCommandBuffer> cb = [q3 commandBuffer]; id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                rc = nvn_deswz_gpu_encode(enc, src, 0, &d, c->level, c->layer, dst, 0, g.pitch);
                [enc endEncoding]; [cb commit]; [cb waitUntilCompleted];
            } else {
                NSError *error = nil;
                id<MTLBuffer> params = [dev newBufferWithLength:64 options:MTLResourceStorageModeShared];
                id<MTLResidencySet> rs = [dev newResidencySetWithDescriptor:[[MTLResidencySetDescriptor alloc] init] error:&error];
                [rs addAllocation:src]; [rs addAllocation:dst]; [rs addAllocation:params]; [rs commit];
                id<MTL4CommandBuffer> cb = [dev newCommandBuffer];
                [cb beginCommandBufferWithAllocator:alloc]; [cb useResidencySet:rs];
                id<MTL4ComputeCommandEncoder> enc = [cb computeCommandEncoder];
                rc = nvn_deswz_gpu_encode_m4(enc, table, params, 0, src, 0, &d, c->level, c->layer, dst, 0, g.pitch);
                [enc endEncoding]; [cb endCommandBuffer];
                [q4 commit:&cb count:1]; [q4 signalEvent:event value:++signal];
                if (![event waitUntilSignaledValue:signal timeoutMS:10000]) { fprintf(stderr, "FAIL: Metal 4 timeout\n"); exit(1); }
                [alloc reset];
            }
            CHECK(rc == 0, "%s order %u: encode", c->name, s2);
            size_t diff = 0;
            for (size_t r = 0; r < (size_t)g.rows * g.slices; r++)
                diff += memcmp((const uint8_t *)dst.contents + r * g.pitch, lin + r * g.pitch, g.rb) != 0;
            CHECK(!diff, "%s order %u (Metal %d): %zu of %zu rows differ from the CPU's", c->name, s2, metal4 ? 4 : 3,
                  diff, (size_t)g.rows * g.slices);
            free(lin); free(st);
        }
}

/* A ReadTexels / WriteTexels region (nvn_texels_gpu_encode) in both orders against the CPU's addresses. */
static void gpu_regions(id<MTLDevice> dev) {
    id<MTLCommandQueue> q = [dev newCommandQueue];
    const tcase c = {"RGBA8 512x256 region", 1, 0x25, 512, 256, 1, 1, 0, 0};
    for (unsigned s2 = 0; s2 < 2; s2++) @autoreleasepool {
        nvn_texdesc d = desc_of(&c, s2); geom_t g; geom_of(&d, &c, &g);
        const uint32_t x = 17 * 4, y = 19, w = 11 * 4, h = 7; const size_t pitch = w + 13, img = pitch * h + 29;
        id<MTLBuffer> pool = [dev newBufferWithLength:g.size options:MTLResourceStorageModeShared];
        id<MTLBuffer> linear = [dev newBufferWithLength:img options:MTLResourceStorageModeShared];
        pattern(pool.contents, g.size, 90 + s2); memset(linear.contents, 0xa7, img);
        id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
        int rc = nvn_texels_gpu_encode(enc, pool, 0, &d, 0, 0, x, y, 0, w, h, 1, linear, 0, pitch, img, 1);
        [enc endEncoding]; [cb commit]; [cb waitUntilCompleted];
        CHECK(rc == 0, "region read order %u: encode", s2);
        const uint8_t *pm = pool.contents, *lm = linear.contents; size_t wrong = 0;
        for (uint32_t j = 0; j < h; j++)
            for (uint32_t i = 0; i < w; i++)
                wrong += lm[j * pitch + i] != pm[g.base + nvn_bl_offset_order(x + i, y + j, 0, g.rb, g.rows, g.th, g.td, s2)];
        CHECK(!wrong, "region read order %u: %zu bytes differ from the CPU's addresses", s2, wrong);
        uint8_t *want = malloc(g.size); memcpy(want, pool.contents, g.size);
        pattern(linear.contents, img, 140 + s2);
        for (uint32_t j = 0; j < h; j++)
            for (uint32_t i = 0; i < w; i++)
                want[g.base + nvn_bl_offset_order(x + i, y + j, 0, g.rb, g.rows, g.th, g.td, s2)] = lm[j * pitch + i];
        cb = [q commandBuffer]; enc = [cb computeCommandEncoder];
        rc = nvn_texels_gpu_encode(enc, pool, 0, &d, 0, 0, x, y, 0, w, h, 1, linear, 0, pitch, img, 0);
        [enc endEncoding]; [cb commit]; [cb waitUntilCompleted];
        CHECK(rc == 0, "region write order %u: encode", s2);
        CHECK(!memcmp(pool.contents, want, g.size), "region write order %u: the storage differs from the CPU's", s2);
        free(want);
    }
}

int main(int argc, char **argv) {
    @autoreleasepool {
        const char *mode = argc > 1 ? argv[1] : "cpu";
        if (!strcmp(mode, "cpu")) cpu_checks();
        else if (!strcmp(mode, "gpu3")) { id<MTLDevice> dev = device_or_skip(); gpu_untile(dev, 0); gpu_regions(dev); }
        else if (!strcmp(mode, "gpu4")) {
            id<MTLDevice> dev = device_or_skip();
            /* The GPU's family, as every Metal 4 probe here asks: a macOS 26 SDK has newMTL4CommandQueue on a virtual GPU
               too (the CI's), whose Metal 4 queue then comes back nil. */
            if (![dev supportsFamily:MTLGPUFamilyMetal4]) { printf("no Metal 4 GPU here\n"); return 77; }
            gpu_untile(dev, 1);
        } else { fprintf(stderr, "mode: cpu | gpu3 | gpu4\n"); return 2; }
        if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
        printf("%s: pass\n", mode);
    }
    return 0;
}
