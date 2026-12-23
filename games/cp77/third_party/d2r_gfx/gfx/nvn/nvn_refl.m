// 着色器反射 json（B：Switch 原版翻译，tools/dmsh_build.py 出）→ 定长 C 数组（nvn_refl.h）
// Shader reflection json (B: produced by translating the original Switch shaders, output of tools/dmsh_build.py) → fixed-length C arrays (nvn_refl.h)
#import "nvn_refl.h"

/* CP77：TOTK_DRV_C0FLAT 谓词。定义放在这里（不是 nvn_mtl.m），因为 tools/pool_sources_list.m 这条
   构建期链路只编 nvn_refl.m + nvn_pool_sources.m，拿不到宿主对象的符号。 */
int nvn_refl_drv_c0_flat_on(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_DRV_C0FLAT"); v = !(e && *e && strcmp(e, "0")); }
    return v;
}

#include "nvn_obj.h"
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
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
    else if ([t hasPrefix:@"texture_buffer"]) y = MTLTextureTypeTextureBuffer;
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
            if ([k isEqualToString:@"cbuf"]) r->kind = NVN_RB_CBUF;
            else if ([k isEqualToString:@"samp"]) r->kind = NVN_RB_SAMP;
            else if ([k isEqualToString:@"samp_tex"]) r->kind = NVN_RB_SAMPT;
            else if ([k isEqualToString:@"tex"]) { r->kind = NVN_RB_TEX; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); }
            else if ([k isEqualToString:@"img"]) { r->kind = NVN_RB_IMG; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = refl_rw(b); }
            else if ([k isEqualToString:@"tbuf"]) { r->kind = NVN_RB_TBUF; uint8_t tt; dummy_kind(b[@"msl_type"], &tt, &r->dpf); }
            else if ([k isEqualToString:@"sbuf"]) { r->kind = NVN_RB_SBUFP; r->rw = refl_rw(b); }
            else if ([k isEqualToString:@"ubo_ptr"]) r->kind = NVN_RB_UBOP;
            else if ([k isEqualToString:@"sbuf_ubo"]) { r->kind = NVN_RB_SBUFU; r->rw = refl_rw(b); r->off = (uint16_t)[b[@"off"] intValue]; }
            else if ([k isEqualToString:@"sbuf_push"]) { r->kind = NVN_RB_SBUFQ; r->rw = refl_rw(b); r->off = (uint16_t)[b[@"off"] intValue]; }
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
            else if ([k isEqualToString:@"img_pool"]) {   // 句柄解不出槽号的图像，按句柄图像号索引的运行时表（nvn_mtl.m img_pool_gpu；nxnative dmsh_abi KIND_IMG_POOL）
                NSString *el = b[@"elem"]; r->kind = NVN_RB_IMGP; dummy_kind(el, &r->dtt, &r->dpf);
                r->rw = [el isKindOfClass:[NSString class]] && ([el containsString:@"access::write"] || [el containsString:@"access::read_write"]);
                r->atom = [b[@"atomic"] boolValue] ? 1 : 0;
            }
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
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0 && r->kind != NVN_RB_IMGP)
                FAIL("B 绑定 %s 没解出槽号", [b[@"msl_name"] UTF8String]);
            o->nb++;
        }
        NSArray *cmp = j[@"compare_slots"];
        if ([cmp isKindOfClass:[NSArray class]]) for (NSNumber *n in cmp) { int r = [n intValue]; if (r >= 0 && r < 128) o->compare[r >> 6] |= UINT64_C(1) << (r & 63); }
        NSDictionary *dr = j[@"drv_reads"];
        if ([dr isKindOfClass:[NSDictionary class]]) { o->drv_read[0] = dr[@"0"] != nil; o->drv_read[2] = dr[@"2"] != nil; }
        NSArray *uf = j[@"drv_unfillable"];
        if ([uf isKindOfClass:[NSArray class]] && uf.count) {
            /* 移植中途的开关（TOTK_DRV_UNFILLABLE_WARN=1）：着色器读了驱动段里回放层填不了的位置时，照旧按运行时 drv_scan 的做法
               登记成红字、读到 0（drv_scan 会打印【红】着色器 <key>（阶段 N）读驱动段的这些位置回放层不填，读到 0：c0+dynamic），
               但不再让整个着色器加载失败。默认仍是构建期拒绝，已验证的移植（oot / totk / dkb）行为不变。
               驱动段在帧竞技场里按 0xA00 分配，越界读落在同一块竞技场缓冲内，不会访问未映射内存。
               cp77 的顶点拉取着色器 c288f381 读 c0+0x10040（字节偏移 gl_VertexIndex*8+65600），在 NS2 驱动段那段的真实内容弄清之前先放行。 */
            /* CP77（2026-12-13）：`c0 dynamic index` 里有相当一部分其实不是驱动段表——Ampere 的常量地址是
               `库号<<16 | 库内偏移`，翻译器的 patch 0038 放宽了地址模式位守卫，把 `c[bank=1][R+0x40]` 这种
               「跨库 LDC」当成普通 c0 动态下标塞进下标里（现场：c288f381…-cf7f66b934a8_b.metal:51
               `int _48 = _46 + 65600;` = 0x10040 = 库 1 的 +0x40，值是 UV 表，不是句柄）。
               宿主改用「平坦常量窗口」满足它（nvn_mtl.m 的 drv_c0_win_make）：登记标记、不再当加载失败。
               只认这一条原因；其它原因照旧。TOTK_DRV_C0FLAT=0 时退回旧行为（放行开关仍可绕过）。 */
            BOOL flat_ok = [uf count] == 1 && [uf[0] isEqualToString:@"c0 dynamic index"] && nvn_refl_drv_c0_flat_on();
            if (flat_ok) o->drv_c0_flat = 1;
#ifdef GAME_CP77
            /* CP77 fragment shaders read NVN's 1x MSAA sample-position table at c0+0x620 after PIXLD (0x925);
               zero-initialized cb0+0x620 XOR 0x88 yields (8,8)/16 = (0.5,0.5) pixel center. */
            if (!flat_ok) {
                BOOL sample_ok = YES;
                for (NSString *u in uf) {
                    if ([u isEqualToString:@"c0 dynamic index"] && nvn_refl_drv_c0_flat_on()) { o->drv_c0_flat = 1; continue; }
                    if ([u isEqualToString:@"c0+0x620"] || [u isEqualToString:@"c0+0x630"] || [u isEqualToString:@"c0+0x640"] || [u isEqualToString:@"c0+0x650"]) continue;
                    sample_ok = NO; break;
                }
                if (sample_ok) flat_ok = YES;
            }
#endif
            static int warn_only = -1;
            if (warn_only < 0) { const char *e = getenv("TOTK_DRV_UNFILLABLE_WARN"); warn_only = (e && *e && strcmp(e, "0")) ? 1 : 0; }
            if (!flat_ok && !warn_only) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
        }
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
