#pragma once
#include <stdint.h>
#include <string.h>
#include "nvn_obj.h"

typedef struct {
    const void *vs, *fs; uint32_t cfmt[8], dfmt, sfmt, samples, blend_en, chmask, a2c; blend_st blend[8];
    va_st attr[16]; vs_st stream[16];
    uint8_t lmap[8]; const void *fsfn;
} pso_key;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
// pso_key.a2c: bit 0 alpha-to-coverage; bit 1 (TOTK) layered pass, the vertex function writes the render target array index;
// bits 2-3 (TOTK_MFX) MetalFX copy role of the draw: 1 scene to attachment 6, 2 / 3 UI (blended / opaque) to attachment 7;
// bit 4 (TOTK) the vertex function emulates a sampler border colour Metal lacks (vs_fn_for, border_key).
#elif defined(GAME_TOMODACHI)
// pso_key.a2c: bit 0 alpha-to-coverage; bit 1 (TOTK) layered pass, the vertex function writes the render target array index;
// bits 2-3 (TOTK_MFX) MetalFX copy role of the draw: 1 scene to attachment 6, 2 / 3 UI (blended / opaque) to attachment 7.
#else
#if defined(GAME_PSV)
// pso_key.a2c: bit 0 alpha-to-coverage; bit 1  layered pass, the vertex function writes the render target array index;
// bits 2-3 (PSV_MFX) MetalFX copy role of the draw: 1 scene to attachment 6, 2 / 3 UI (blended / opaque) to attachment 7;
// bit 4  the vertex function emulates a sampler border colour Metal lacks (vs_fn_for, border_key).
#else
// pso_key.a2c: bit 0 alpha-to-coverage; bit 1 (TOTK) layered pass, the vertex function writes the render target array index;
// bits 2-3 (TOTK_MFX) MetalFX copy role of the draw: 1 scene to attachment 6, 2 / 3 UI (blended / opaque) to attachment 7;
// bit 4 (TOTK) the vertex function emulates a sampler border colour Metal lacks (vs_fn_for, border_key).
#endif
#endif
#define PSO_LAYERED 2u
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#define PSO_VBORDER 16u
#elif defined(GAME_TOMODACHI)
#else
#define PSO_VBORDER 16u
#if defined(GAME_XC3)
#define PSO_NORASTER 32u   // bit 5 (Xenoblade Chronicles 3): transform feedback under rasterizer discard, the vertex stage only
#define PSO_LOGIC 64u      // bit 6 (Xenoblade Chronicles 3): a logic operation into unsigned integer targets, the fragment function's logic variant (nvn_mtl.m fs_fn_logic)
#elif defined(GAME_PSV)
#define PSO_NORASTER 32u   // bit 5 (Xenoblade Chronicles 3): transform feedback under rasterizer discard, the vertex stage only
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#else
#if defined(GAME_XCX)
// Bit 5: run vertex work and its storage writes, with rasterization disabled.
#define PSO_RASTER_DISCARD 32u
#endif
#endif
#endif

typedef struct {
    uint8_t kind, fbmask;
    int8_t fx[32];
} pso_fz_desc;

#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
// Runtime-translated TOTK variant keys are up to 79 bytes (SHA-256 plus answer hash and _b).
#else
#if defined(GAME_PSV)
// Runtime-translated the earlier port variant keys are up to 79 bytes (SHA-256 plus answer hash and _b).
#else
// Runtime-translated TOTK variant keys are up to 79 bytes (SHA-256 plus answer hash and _b).
#endif
#endif
// The old 24-byte fields silently truncated them and made recorded render PSOs impossible to warm.
typedef struct { char vs[80], fs[80]; uint8_t vs_stage, fs_stage, merged, fz; pso_fz_desc fz_desc; pso_key k; } pso_skey;

#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* State a pipeline does not use is cleared, so one pipeline has one key: a target's blend factors when it does not blend,
   and (outside a merged pass, whose blend / mask index logical targets through lmap) the write mask and blend bit of a
   colour target the pass does not have. These keep whatever earlier draws left: in a profile's warm list 35% of the
   render pipelines (8,479 of 24,146) differed only so, each compiled again, and every start met "new" ones in the same
   scene (2026-10-22). pso_key_fill makes keys so, pso_skey_parse reads recorded ones so. */
#elif defined(GAME_TOMODACHI)
/* State a pipeline does not use is cleared, so one pipeline has one key, as Tears of the Kingdom's runtime does (its
   nvn_pso_skey.h, 2026-10-22; here 2026-12-10, user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): a target's
   blend factors when it does not blend, and (outside a merged pass, whose blend / mask index logical targets through lmap)
   the write mask and blend bit of a colour target the pass does not have. The pipeline descriptor reads neither (nvn_mtl.m
   skips a target without a format and reads blend factors only under the target's blend bit). These keep whatever earlier
   draws left: Animal Crossing's 987 recorded render pipelines were 546 (915 keys differed only so), each compiled again,
   and the shader list's rows (games/totk/scripts/shader_list.py pipeline_key) and the archive packed from them named keys
   the game never asked for. pso_key_fill makes keys so, pso_skey_parse reads recorded ones so
   (tests/test_pipeline_key_norm.py). */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* State a pipeline does not use is cleared, so one pipeline has one key: a target's blend factors when it does not blend,
   and (outside a merged pass, whose blend / mask index logical targets through lmap) the write mask and blend bit of a
   colour target the pass does not have. These keep whatever earlier draws left: in a profile's warm list 35% of the
   render pipelines (8,479 of 24,146) differed only so, each compiled again, and every start met "new" ones in the same
   scene (2026-10-22). pso_key_fill makes keys so, pso_skey_parse reads recorded ones so. */
#else
/* State a pipeline does not use is cleared, so one pipeline has one key, as Tears of the Kingdom's runtime does (its
   nvn_pso_skey.h, 2026-10-22; here 2026-12-10, user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): a target's
   blend factors when it does not blend, and (outside a merged pass, whose blend / mask index logical targets through lmap)
   the write mask and blend bit of a colour target the pass does not have. The pipeline descriptor reads neither (nvn_mtl.m
   skips a target without a format and reads blend factors only under the target's blend bit). These keep whatever earlier
   draws left: Animal Crossing's 987 recorded render pipelines were 546 (915 keys differed only so), each compiled again,
   and the shader list's rows (games/totk/scripts/shader_list.py pipeline_key) and the archive packed from them named keys
   the game never asked for. pso_key_fill makes keys so, pso_skey_parse reads recorded ones so
   (tests/test_pipeline_key_norm.py). */
#endif
#endif
static inline void pso_key_norm(pso_key *k, int merged) {
    for (int i = 0; i < 8; i++) {
        if (!merged && !k->cfmt[i]) { k->blend_en &= ~(1u << i); k->chmask &= ~(0xfu << (4 * i)); }
        if (!(k->blend_en >> i & 1)) memset(&k->blend[i], 0, sizeof k->blend[i]);
    }
}

static inline void pso_skey_from(const pso_key *k, NvShader *vs, NvShader *fs, int merged, const pso_fz_desc *fz, pso_skey *out) {
    memset(out, 0, sizeof *out);
    memcpy(&out->k, k, sizeof out->k);
    out->k.vs = out->k.fs = out->k.fsfn = NULL;
    if (vs) { memcpy(out->vs, vs->key, sizeof out->vs); out->vs_stage = (uint8_t)vs->stage; }
    if (fs) { memcpy(out->fs, fs->key, sizeof out->fs); out->fs_stage = (uint8_t)fs->stage; }
    out->merged = merged != 0;
    out->fz = k->fsfn != NULL;
    if (fz) memcpy(&out->fz_desc, fz, sizeof out->fz_desc);
}

static inline void pso_skey_hex(const pso_skey *key, char *out) {
    static const char hex[] = "0123456789abcdef";
    const uint8_t *p = (const uint8_t *)key;
    for (size_t i = 0; i < sizeof *key; i++) { out[i * 2] = hex[p[i] >> 4]; out[i * 2 + 1] = hex[p[i] & 15]; }
    out[sizeof *key * 2] = 0;
}

static inline int pso_skey_parse(const char *hex, pso_skey *out) {
    size_t n = sizeof *out * 2;
    if (!hex || strlen(hex) != n) return -1;
    uint8_t *p = (uint8_t *)out;
    for (size_t i = 0; i < n; i += 2) {
        int a = hex[i] >= '0' && hex[i] <= '9' ? hex[i] - '0' : hex[i] >= 'a' && hex[i] <= 'f' ? hex[i] - 'a' + 10 : hex[i] >= 'A' && hex[i] <= 'F' ? hex[i] - 'A' + 10 : -1;
        int b = hex[i + 1] >= '0' && hex[i + 1] <= '9' ? hex[i + 1] - '0' : hex[i + 1] >= 'a' && hex[i + 1] <= 'f' ? hex[i + 1] - 'a' + 10 : hex[i + 1] >= 'A' && hex[i + 1] <= 'F' ? hex[i + 1] - 'A' + 10 : -1;
        if (a < 0 || b < 0) return -1;
        p[i / 2] = (uint8_t)(a << 4 | b);
    }
    pso_key_norm(&out->k, out->merged);   // also rows recorded before keys were made so
    return 0;
}
