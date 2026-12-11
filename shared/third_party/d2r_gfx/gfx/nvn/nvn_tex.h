// NVN 贴图存储布局（Tegra X1 块线性），见 nvn_tex.c。
// NVN texture storage layout (Tegra X1 block-linear), see nvn_tex.c.
#pragma once
#include <stdint.h>

typedef struct {
    int target, format, flags, samples;   // NVNtextureTarget / NVNformat / NVNtextureFlags / 采样数（0 或 1 = 单采样） | NVNtextureTarget / NVNformat / NVNtextureFlags / sample count (0 or 1 = single-sampled)
    uint32_t width, height, depth, levels, stride;
    signed int pkg_block_h:8; unsigned int swizzle_r:3,swizzle_g:3,swizzle_b:3,swizzle_a:3,swizzle_pad:11;                      // 预排布贴图布局参数第 0 字节 + 1（低半字节块高 log2，高半字节块深 log2）；0 = 按自动算法 | Byte 0 of the packaged texture layout parameters + 1 (low nibble log2 block height, high nibble log2 block depth); 0 = use the automatic algorithm
    /* The order of a GOB's 16-byte pieces (nvn_deswizzle.c): 0 the Tegra X1's, 1 the Switch 2's. 0 for every Switch game.
       An NVN2 game's textures take their device's (hle_nvn.c TextureInitialize, nvn_gob_switch2_of_device below). */
    unsigned int gob_switch2:1;
} nvn_texdesc;

/* NVN2 device-builder flag 0x10000 asks for the Tegra X1's order inside a GOB; without it an NVN2 device's textures use the
   Switch 2's. Found by seedds/nxnative (a3e5ec1e3, MIT) in the NVN2 drivers of Bananza (SDK 20.5.19) and Fire Emblem (SDK
   22.2.0): the device keeps the builder's flags, texture registration writes device bit 16 into descriptor word 2 bit 24,
   and the driver's CPU copies follow it. Xenoblade Chronicles 2 and Tears of the Kingdom, Nintendo Switch 2 Edition, set
   it (their textures are the Switch 1 games' files): 0x10400 and 0x10000. */
#define NVN2_DEVICE_FLAG_X1_GOB 0x10000u
static inline unsigned nvn_gob_switch2_of_device(uint32_t device_flags) { return (device_flags & NVN2_DEVICE_FLAG_X1_GOB) == 0; }

typedef struct {
    uint64_t size, layer_size;            // 总存储字节、每层字节 | Total storage bytes, bytes per layer
    uint32_t align, layers, bpb;          // 对齐、层数、每块字节 | Alignment, layer count, bytes per block
    unsigned tileH, tileD;                // 块高 / 块深（log2 GOB 数） | Block height / block depth (log2 of the GOB count)
} nvn_texlayout;

void nvn_tex_layout(const nvn_texdesc *d, nvn_texlayout *o);
uint64_t nvn_tex_level_offset(const nvn_texdesc *d, unsigned level);
int nvn_fmt_bpb(int format, int *bw, int *bh);   // 每块字节（0 = 未知格式），块宽高 | Bytes per block (0 = unknown format), block width and height
// 第 level 级实际使用的块高 / 块深（log2 GOB 数）：贴图级块高按该级行数（块行）收缩，解排布逐级用它
// Block height / block depth actually used by level `level` (log2 of the GOB count): the per-level block height shrinks with that level's row count (block rows), and deswizzling uses it level by level
void nvn_tex_level_tiles(const nvn_texdesc *d, unsigned level, unsigned *tileH, unsigned *tileD);

/* LINEAR_RENDER_TARGET (0x40) uses pitch storage even without LINEAR (0x10).
   TOTK's CPU-loaded water height/mask textures use that flag alone. */
static inline int nvn_tex_is_linear(const nvn_texdesc *d) { return (d->flags & 0x50) != 0; }
static inline uint32_t nvn_tex_linear_stride(const nvn_texdesc *d) {
    if (d->stride) return d->stride;
    int bw, bh; int bpb = nvn_fmt_bpb(d->format, &bw, &bh);
    uint32_t align = (d->flags & 0x40) ? 128 : 32;
    return (((d->width + bw - 1) / bw) * bpb + align - 1) & ~(align - 1);
}
