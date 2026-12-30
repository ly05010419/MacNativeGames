// 着色器反射 json（B：Switch 原版翻译，tools/dmsh_build.py 出）→ 定长 C 数组（nvn_refl.h）
// Shader reflection json (B: produced by translating the original Switch shaders, output of tools/dmsh_build.py) → fixed-length C arrays (nvn_refl.h)
#import "nvn_refl.h"
#include "nvn_obj.h"
#import <Metal/Metal.h>
#include <stdio.h>
#include <string.h>

// 哑贴图类型：与原 dummy_tex 同一套前缀判定（未绑贴图槽按 D3D 语义读出 0）
// Dummy texture type: same prefix rules as the original dummy_tex (an unbound texture slot reads 0 per D3D semantics)
static void dummy_kind(NSString *t, uint8_t *tt, uint8_t *pf) {
    MTLTextureType y = MTLTextureType2D;
    if ([t hasPrefix:@"texture2d_array"] || [t hasPrefix:@"depth2d_array"]) y = MTLTextureType2DArray;
    else if ([t hasPrefix:@"texturecube_array"] || [t hasPrefix:@"depthcube_array"]) y = MTLTextureTypeCubeArray;
    else if ([t hasPrefix:@"texturecube"] || [t hasPrefix:@"depthcube"]) y = MTLTextureTypeCube;
    else if ([t hasPrefix:@"texture3d"]) y = MTLTextureType3D;
    else if ([t hasPrefix:@"texture1d_array"]) y = MTLTextureType1DArray;
    else if ([t hasPrefix:@"texture1d"]) y = MTLTextureType1D;
    *tt = (uint8_t)y;
    *pf = [t hasPrefix:@"depth"] ? NVN_DPF_DEPTH : [t containsString:@"<uint"] ? NVN_DPF_UINT : [t containsString:@"<int"] ? NVN_DPF_SINT : NVN_DPF_FLOAT;
}

/* TOTK 2026-10-16: the json's rw came from the translator's BufferUsageFlags tested with the wrong bit (& 2; Write is
   1 << 0), so every cached reflection says read-only -- while the deferred-lighting quads (dbe0acd9 ...) store per-tile
   feedback into the stats buffer. The loader (nvn_mtl.m refl_mark_stores) sets rw from the MSL's actual stores / atomics;
   here only the json flag and a write-access image type count. (A non-const `device` pointer is not enough: spirv-cross
   emits it for 1,140 fragment variants that never store, and treating them as writers disables argument-block reuse.) */
static int refl_rw(NSDictionary *b) {
    if ([b[@"rw"] isKindOfClass:[NSNumber class]] && [b[@"rw"] boolValue]) return 1;
    NSString *t = b[@"msl_type"]; if (![t isKindOfClass:[NSString class]]) return 0;
    return [t containsString:@"access::write"] || [t containsString:@"access::read_write"];
}
#ifdef GAME_WONDER2
/* A texture whose combined handle (texture id | sampler id << 20) the shader loads from a user uniform block instead of the
   driver's handle table. The translator names it <stage>_t..._cb<N>_<HEX>[Smplr]: N the constant buffer, HEX the word
   offset. From games/wonder's copy of this file. -1: not such a name; -2: one this runtime cannot bind (reason in err). */
static int utex_slot(nvn_refl *o, NSString *name, char *err, int errlen) {
    const char *s = [name isKindOfClass:[NSString class]] ? name.UTF8String : NULL, *t = s ? strstr(s, "_t") : NULL, *c;
    if (!t || t == s) return -1;
    unsigned cb; unsigned long h; int n = 0;
    if (!(c = strstr(t, "_cb")) || sscanf(c, "_cb%u_%lx%n", &cb, &h, &n) != 2 || (c[n] && strcmp(c + n, "Smplr"))) return -1;
    if (cb < 3 || cb > 16 || (h >> 28)) { snprintf(err, errlen, "binding %s: unsupported uniform texture handle", s); return -2; }
    unsigned reg = cb - 3, off = (unsigned)(h & 0x3fff) * 4;
    for (int i = 0; i < o->nutex; i++) if (o->utex[i].reg == reg && o->utex[i].off == off) return NVN_UTEX_SLOT0 + i;
    if (o->nutex >= NVN_UTEX_MAX) { snprintf(err, errlen, "binding %s: more than %d uniform textures", s, NVN_UTEX_MAX); return -2; }
    o->utex[o->nutex].reg = (uint8_t)reg; o->utex[o->nutex].off = (uint16_t)off;
    return NVN_UTEX_SLOT0 + o->nutex++;
}
#endif
int nvn_refl_from_json(NSDictionary *j, nvn_refl *o, char *err, int errlen) {
    memset(o, 0, sizeof *o);
    #define FAIL(...) do { free(o->c1); o->c1 = NULL; o->c1_len = 0; o->has_c1 = 0; snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
    if (![j[@"route"] isEqual:@"B"]) FAIL("不是 B 反射（route ≠ B；A 路线 / PC 链反射已退役）");
    {   // Switch 原版翻译：种类与 NVN 槽号已由 dmsh_build.py 从 MSL 成员名解出 | Translated original Switch shaders: kind and NVN slot number are already parsed from the MSL member names by dmsh_build.py
        NSArray *bs = j[@"bindings"];
        if (![bs isKindOfClass:[NSArray class]]) FAIL("缺 bindings");
        if (bs.count > NVN_REFL_MAXB) FAIL("绑定 %lu 个，超上限 %d", (unsigned long)bs.count, NVN_REFL_MAXB);
        o->route_b = 1; o->abi = 0;   // spirv-cross 第 0 组 → [[buffer(0)]] | spirv-cross set 0 → [[buffer(0)]]
        for (NSDictionary *b in bs) {
            NSString *k = b[@"kind"]; nvn_rbind *r = &o->b[o->nb];
            id rg = b[@"reg"]; int reg = [rg isKindOfClass:[NSNumber class]] ? [rg intValue] : -1, aid = [b[@"arg_id"] intValue];
            r->aid = (uint16_t)aid; r->reg = reg < 0 ? 0 : (uint16_t)reg;
#if defined(GAME_FEFW)
            {   /* The msl_name's user uniform bank (fp_t2d_cb6_0 → 6, fp_t_tcb_8 → 2): bank ≥ 4 marks a handle the shader
                   fetches from that uniform block — the game's own texture-handle table — instead of a BindTexture slot. */
                NSString *nm = b[@"msl_name"];
                if ([nm isKindOfClass:NSString.class]) {
                    NSRange cb = [nm rangeOfString:@"_cb"];
                    if (cb.location != NSNotFound) {
                        NSUInteger p = cb.location + 3; unsigned v = 0, any = 0;
                        while (p < nm.length && [nm characterAtIndex:p] >= '0' && [nm characterAtIndex:p] <= '9') { v = v * 10 + (unsigned)[nm characterAtIndex:p] - '0'; p++; any = 1; }
                        if (any && v > 2 && v < 32) r->bank = (uint8_t)v;
                    }
                }
            }
#endif
            if ([k isEqualToString:@"cbuf"]) r->kind = NVN_RB_CBUF;
            else if ([k isEqualToString:@"samp"]) r->kind = NVN_RB_SAMP;
            else if ([k isEqualToString:@"samp_tex"]) r->kind = NVN_RB_SAMPT;
#if defined(GAME_FEFW)
            else if ([k isEqualToString:@"tex"]) {
                /* NVN c2 (tcb) maps texture slots 0..31 to tcb_8..tcb_46 (reg 0..31) and image slots 0..7 to tcb_48..tcb_56 (reg 32..39).
                   When a shader queries imageSize() (TXQ) on a bound image, the translator emits a read-only tex binding (e.g. cp_t_tcb_48,
                   reg 32, bank 0) alongside cp_i_tcb_48_ (img, reg 0). Route it to S.img[stage][reg - 32] (read-only) so get_width/get_height
                   sees the real image instead of a 1x1 dummy. */
                NSString *nm = b[@"msl_name"];
                if (!r->bank && reg >= 32 && reg < 64 && [nm isKindOfClass:NSString.class] && [nm containsString:@"_tcb_"]) {
                    r->kind = NVN_RB_IMG; r->reg = (uint16_t)(reg - 32); r->rw = 0; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf);
                } else {
                    r->kind = NVN_RB_TEX; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf);
                }
            }
#else
            else if ([k isEqualToString:@"tex"]) { r->kind = NVN_RB_TEX; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); }
#endif
            else if ([k isEqualToString:@"img"]) { r->kind = NVN_RB_IMG; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = refl_rw(b); }
            else if ([k isEqualToString:@"tbuf"]) { r->kind = NVN_RB_TBUF; uint8_t tt; dummy_kind(b[@"msl_type"], &tt, &r->dpf); }
            else if ([k isEqualToString:@"sbuf"]) { r->kind = NVN_RB_SBUFP; r->rw = refl_rw(b); }
            else if ([k isEqualToString:@"ubo_ptr"]) r->kind = NVN_RB_UBOP;
            else if ([k isEqualToString:@"sbuf_ubo"]) { r->kind = NVN_RB_SBUFU; r->rw = refl_rw(b); r->off = (uint16_t)[b[@"off"] intValue]; }
            else if ([k isEqualToString:@"support"]) r->kind = NVN_RB_SUPPORT;
            else if ([k isEqualToString:@"c1"]) r->kind = NVN_RB_C1;
            else if ([k isEqualToString:@"drvcb"]) {
                int bank = [b[@"bank"] intValue];
                /* NVN2 bank 24 holds pushed constants, not synthesized driver data; only banks 0 and 2 are driver data. */
                if (bank == NVN_PUSH_BANK) { r->kind = NVN_RB_CBUF; r->reg = reg = NVN_PUSH_BANK; }
                else if (bank == 0 || bank == 2) r->kind = bank == 2 ? NVN_RB_DRV2 : NVN_RB_DRV0;
                else { FAIL("unsupported driver bank %d", bank); }
            }
            else if ([k isEqualToString:@"texpool"]) { r->kind = NVN_RB_TEXP; dummy_kind(b[@"elem"], &r->dtt, &r->dpf); }
            else if ([k isEqualToString:@"samppool"]) r->kind = NVN_RB_SAMPP;
            else if ([k isEqualToString:@"gmem_map"]) r->kind = NVN_RB_GMEM;
            else if ([k isEqualToString:@"geometry"]) { r->kind = NVN_RB_GEO; if (reg < 0 || reg > 4) FAIL("geometry helper %s: reg %d", [b[@"msl_name"] UTF8String], reg); }
            else if ([k isEqualToString:@"gmem_log"]) { r->kind = NVN_RB_GMEML; r->rw = 1; }
            else FAIL("B 绑定种类 %s 未实现（%s）", k.UTF8String, [b[@"msl_name"] UTF8String]);
#ifdef GAME_NS2
            /* Global memory at an address the shader loaded from memory (Donkey Kong Bananza's gsys vertex shader c9a56f796ea4a4cd
               resets the terrain's indirect draw records through such pointers; until 2026-11-03 bound to the empty buffer, so the
               stores were dropped and the terrain's floors and walls never drew). */
            /* The translator reserves two storage buffers for global memory at an address the shader loaded from memory (patch 0006
               GlobalToStorage.TryGenerateRawStorageOp, under the sentinel constant buffer slot 0xff): the read-only memory pool table
               and, for shaders that store or do atomics there, the write log. Their reflection names no NVN slot; the read-only one
               is the table, the writable one the log (caches from before the service named them gmem_map / gmem_log). */
            if (r->kind == NVN_RB_SBUFP && reg < 0) { r->kind = r->rw ? NVN_RB_GMEML : NVN_RB_GMEM; r->reg = 0; o->nb++; continue; }
#endif
#ifdef GAME_WONDER2
            if ((r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_SAMP) && reg < 0) {
                int u = utex_slot(o, b[@"msl_name"], err, errlen);
                if (u == -2) { free(o->c1); o->c1 = NULL; return 1; }
                if (u >= 0) r->reg = (uint16_t)(reg = u);
            }
#endif
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
                FAIL("B 绑定 %s 没解出槽号", [b[@"msl_name"] UTF8String]);
            o->nb++;
        }
        NSArray *cmp = j[@"compare_slots"];
        if ([cmp isKindOfClass:[NSArray class]]) for (NSNumber *n in cmp) { int r = [n intValue]; if (r >= 0 && r < 128) o->compare[r >> 6] |= UINT64_C(1) << (r & 63); }
        NSDictionary *dr = j[@"drv_reads"];
#if defined(GAME_FEFW)
        if ([dr isKindOfClass:[NSDictionary class]]) { o->drv_read[0] = dr[@"0"] != nil; o->drv_read[2] = dr[@"2"] != nil; }
#else
        if ([dr isKindOfClass:[NSDictionary class]]) { o->drv_read[0] = dr[@"0"] != nil; o->drv_read[2] = dr[@"2"] != nil;
            /* c0+0x644, the draw's base instance (nvn_refl.h NVN_C0_BASE_INSTANCE): the replay writes it into the vertex
               stage's c0 for the draw being encoded, so a block of such a shader is not reused across base instances */
            NSDictionary *c0 = dr[@"0"];
            if ([c0 isKindOfClass:[NSDictionary class]]) {
                NSArray *words = c0[@"word_offsets"];
                if ([c0[@"dynamic"] isKindOfClass:[NSNumber class]] && [c0[@"dynamic"] boolValue]) o->drv_binst = 1;
                if ([words isKindOfClass:[NSArray class]]) for (id w in words)
                    if ([w isKindOfClass:[NSNumber class]] && [w unsignedIntValue] == NVN_C0_BASE_INSTANCE) o->drv_binst = 1;
            }
        }
#endif
#if defined(GAME_FEFW)
#else
        /* The translator lists the words it found no fill for ("c0+0x4", "c0 dynamic index"), judged by its own copy of the
           replay's table; a listed word the replay fills (nvn_drv_word_filled) is dropped, any other entry still refuses the
           shader. Stage numbers as the warm-up's (vs 0, ps 1, cs 5); another stage keeps the translator's verdict. */
#endif
        NSArray *uf = j[@"drv_unfillable"];
#if defined(GAME_FEFW)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
#else
        if ([uf isKindOfClass:[NSArray class]] && uf.count) {
            NSString *sn = j[@"stage"];
            int st = [sn isEqual:@"vs"] ? 0 : [sn isEqual:@"ps"] ? 1 : [sn isEqual:@"cs"] ? 5 : -1;
            NSMutableArray *left = [NSMutableArray array];
            for (id u in uf) {
                const char *s = [u isKindOfClass:[NSString class]] ? [(NSString *)u UTF8String] : "";
                int bank = -1; unsigned off = 0; char tail = 0;
                if (st < 0 || sscanf(s, "c%d+0x%x%c", &bank, &off, &tail) != 2 || !nvn_drv_word_filled(st, bank, off)) [left addObject:[u description]];
            }
            if (left.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[left componentsJoinedByString:@" "] UTF8String]);
        }
#endif
        NSString *c1 = j[@"c1"];
        if (c1.length % 2 || c1.length / 2 > 4096) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
        if (c1.length && !(o->c1 = malloc(c1.length / 2))) FAIL("c1 的 %lu 字节分配失败", (unsigned long)c1.length / 2);
        if (c1.length) { o->has_c1 = 1; o->c1_len = (uint16_t)(c1.length / 2); for (unsigned i = 0; i < o->c1_len; i++) o->c1[i] = (uint8_t)strtoul([[c1 substringWithRange:NSMakeRange(2 * i, 2)] UTF8String], NULL, 16); }
        for (NSDictionary *v in j[@"vertex_inputs"]) {   // [[attribute(n)]]：n 即 NVN 顶点属性号 | [[attribute(n)]]: n is the NVN vertex attribute number
            int loc = [v[@"location"] intValue]; NSString *t = v[@"msl_type"];
            if (loc < 0 || loc >= NVN_REFL_MAXV || o->nv >= NVN_REFL_MAXV) FAIL("B 顶点输入 %d 越界", loc);
            o->v[o->nv].loc = o->v[o->nv].nvn = (uint8_t)loc;
            o->v[o->nv].ct = [t hasPrefix:@"uint"] ? NVN_CT_UINT : [t hasPrefix:@"int"] ? NVN_CT_INT : NVN_CT_FLOAT;
            o->nv++;
        }
        NSDictionary *ra = j[@"raster"];
        o->pos_attr = -1; o->may_discard = 1; o->writes_smask = 1;
        if ([ra isKindOfClass:[NSDictionary class]]) {
            if (ra[@"pos_attr"]) { int pa = [ra[@"pos_attr"] intValue]; o->pos_attr = (int8_t)(pa >= 0 && pa < 16 ? pa : -1); o->pos_w1 = [ra[@"pos_w"] isEqual:@"one"]; }
            if (ra[@"discard"]) o->may_discard = [ra[@"discard"] intValue] != 0;
            if (ra[@"sample_mask"]) o->writes_smask = [ra[@"sample_mask"] intValue] != 0;
            for (NSNumber *c in ra[@"colors"]) if (c.intValue >= 0 && c.intValue < 8) o->color_mask |= (uint8_t)(1u << c.intValue);
        }
        memset(o->uv_attr, -1, sizeof o->uv_attr); memset(o->uv_aff_attr, -1, sizeof o->uv_aff_attr);
        NSDictionary *ua = [ra isKindOfClass:[NSDictionary class]] ? ra[@"uv_affine"] : nil;
        if ([ua isKindOfClass:[NSDictionary class]]) for (NSString *k in ua) { int l = k.intValue; NSDictionary *e = ua[k]; int a = [e[@"attr"] intValue];
            if (l < 0 || l >= 32 || a < 0 || a >= 16) continue;
            NSArray *refs[4] = {e[@"sx"], e[@"ox"], e[@"sy"], e[@"oy"]}; int ok = 1;
            for (int q = 0; q < 4; q++) { NSArray *r = refs[q]; if (![r isKindOfClass:[NSArray class]] || r.count != 3) { ok = 0; break; }
                int sl = [r[0] intValue], vec = [r[1] intValue], cmp = [r[2] intValue]; if (sl < 0 || sl > 15 || vec < 0 || vec > 63 || cmp < 0 || cmp > 3) { ok = 0; break; }
                o->uv_aff[l][q] = (uint16_t)(sl << 8 | vec << 2 | cmp); }
            if (ok) o->uv_aff_attr[l] = (int8_t)a; }
        NSDictionary *uv = [ra isKindOfClass:[NSDictionary class]] ? ra[@"uv_from_attr"] : nil;
        if ([uv isKindOfClass:[NSDictionary class]]) for (NSString *k in uv) { int l = k.intValue, a = [uv[k] intValue]; if (l >= 0 && l < 32 && a >= 0 && a < 16) o->uv_attr[l] = (int8_t)a; }
        NSDictionary *fe = j[@"fetch"];
        if ([fe isKindOfClass:[NSDictionary class]]) {
            for (NSDictionary *c in fe[@"calls"]) { int i = [c[@"fc"] intValue], r = [c[@"tex_reg"] intValue], l = [c[@"varying_locn"] intValue];
                if (i != o->nfc || i >= 32 || r < 0 || r >= 128 || l < 0 || l >= 32) FAIL("fetch 调用表不连续或越界（第 %d 条）", i);
                o->fc_reg[o->nfc] = (uint8_t)r; o->fc_locn[o->nfc] = (uint8_t)l; o->nfc++; }
            for (NSNumber *r in fe[@"mixed_regs"]) if (r.intValue >= 0 && r.intValue < 128) o->fc_mixed[r.intValue >> 6] |= 1ull << (r.intValue & 63);
            for (NSDictionary *u in fe[@"outputs"]) { if (o->nfo >= 4) FAIL("fetch 输出超过 4 个"); o->fo_color[o->nfo++] = (uint8_t)[u[@"color"] intValue]; }
        }
        NSArray *tg = j[@"threadgroup_size"];
        if ([tg isKindOfClass:[NSArray class]] && tg.count == 3) for (int i = 0; i < 3; i++) o->tg[i] = (uint16_t)[tg[i] intValue];
        return 0;
    }
    #undef FAIL
}
