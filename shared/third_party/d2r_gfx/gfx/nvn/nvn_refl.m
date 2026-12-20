// 着色器反射 json（B：Switch 原版翻译，tools/dmsh_build.py 出）→ 定长 C 数组（nvn_refl.h）
// Shader reflection json (B: produced by translating the original Switch shaders, output of tools/dmsh_build.py) → fixed-length C arrays (nvn_refl.h)
#import "nvn_refl.h"
#import <Metal/Metal.h>
#include <stdio.h>
#include <string.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_EOW)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#include <errno.h>
#include <stdlib.h>
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include <errno.h>
#include <stdlib.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <errno.h>
#include <stdlib.h>
#endif
#endif
#endif
#endif
#endif
#endif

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

#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
/* TOTK 2026-10-16: the json's rw came from the translator's BufferUsageFlags tested with the wrong bit (& 2; Write is
   1 << 0), so every cached reflection says read-only -- while the deferred-lighting quads (dbe0acd9 ...) store per-tile
   feedback into the stats buffer. The loader (nvn_mtl.m refl_mark_stores) sets rw from the MSL's actual stores / atomics;
   here only the json flag and a write-access image type count. (A non-const `device` pointer is not enough: spirv-cross
   emits it for 1,140 fragment variants that never store, and treating them as writers disables argument-block reuse.) */
#else
#if defined(GAME_PSV)
/* (2026-10-16): the json's rw came from the translator's BufferUsageFlags tested with the wrong bit (& 2; Write is
   1 << 0), so every cached reflection says read-only -- while the deferred-lighting quads (dbe0acd9 ...) store per-tile
   feedback into the stats buffer. The loader (nvn_mtl.m refl_mark_stores) sets rw from the MSL's actual stores / atomics;
   here only the json flag and a write-access image type count. (A non-const `device` pointer is not enough: spirv-cross
   emits it for 1,140 fragment variants that never store, and treating them as writers disables argument-block reuse.) */
#else
/* TOTK 2026-10-16: the json's rw came from the translator's BufferUsageFlags tested with the wrong bit (& 2; Write is
   1 << 0), so every cached reflection says read-only -- while the deferred-lighting quads (dbe0acd9 ...) store per-tile
   feedback into the stats buffer. The loader (nvn_mtl.m refl_mark_stores) sets rw from the MSL's actual stores / atomics;
   here only the json flag and a write-access image type count. (A non-const `device` pointer is not enough: spirv-cross
   emits it for 1,140 fragment variants that never store, and treating them as writers disables argument-block reuse.) */
#endif
#endif
static int refl_rw(NSDictionary *b) {
    if ([b[@"rw"] isKindOfClass:[NSNumber class]] && [b[@"rw"] boolValue]) return 1;
    NSString *t = b[@"msl_type"]; if (![t isKindOfClass:[NSString class]]) return 0;
    return [t containsString:@"access::write"] || [t containsString:@"access::read_write"];
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)

/* Super Mario Odyssey: a texture whose combined handle (texture id | sampler id << 20) the shader loads from a user uniform
   block instead of the driver's handle table c[2]. The translator names it <stage>_t..._cb<N>_<HEX> (Service.cs DecodeTex:
   N the constant buffer, the low 14 bits of HEX the word offset, bits 28 and up set for separate handles) and gives it no
   slot (2026-10-22: fragment shader bb08dde5..., fp_t_cb3_0, stopped the game after 30 minutes). It gets texture slot
   NVN_UTEX_SLOT0 + i, which nvn_mtl.m utex_fill fills at each draw; the texture and its sampler (<name>Smplr) share the
   entry. -1: not such a name; -2: such a name this runtime cannot bind (reason in err). */
static int utex_slot(nvn_refl *o, NSString *name, char *err, int errlen) {
    const char *s = [name isKindOfClass:[NSString class]] ? name.UTF8String : NULL, *t = s ? strstr(s, "_t") : NULL, *c;
    if (!t || t == s) return -1;
    for (const char *q = s; q < t; q++) if (*q < 'a' || *q > 'z') return -1;
    unsigned cb; unsigned long h; int n = 0;
    if (!(c = strstr(t, "_cb")) || sscanf(c, "_cb%u_%lx%n", &cb, &h, &n) != 2 || (c[n] && strcmp(c + n, "Smplr"))) return -1;
    if (cb < 3 || cb > 16) { snprintf(err, errlen, "B 绑定 %s：贴图句柄在常量段 c%u，不是用户 uniform | B binding %s: texture handle in constant buffer c%u, not a user uniform block", s, cb, s, cb); return -2; }
    if (h >> 28) { snprintf(err, errlen, "B 绑定 %s：uniform 里是分离的贴图 / 采样器句柄，未实现 | B binding %s: separate texture / sampler handles in a uniform block are not implemented", s, s); return -2; }
    unsigned reg = cb - 3, off = (unsigned)(h & 0x3fff) * 4;
    for (int i = 0; i < o->nutex; i++) if (o->utex[i].reg == reg && o->utex[i].off == off) return NVN_UTEX_SLOT0 + i;
    if (o->nutex >= NVN_UTEX_MAX) { snprintf(err, errlen, "B 绑定 %s：uniform 贴图超过 %d 个 | B binding %s: more than %d uniform textures", s, NVN_UTEX_MAX, s, NVN_UTEX_MAX); return -2; }
    o->utex[o->nutex].reg = (uint8_t)reg; o->utex[o->nutex].off = (uint16_t)off;
    return NVN_UTEX_SLOT0 + o->nutex++;
}
#endif
#endif
int nvn_refl_from_json(NSDictionary *j, nvn_refl *o, char *err, int errlen) {
    memset(o, 0, sizeof *o);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
#if defined(GAME_EOW)
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    #define FAIL(...) do { free(o->c1); o->c1 = NULL; o->c1_len = 0; o->has_c1 = 0; snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#else
    #define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return 1; } while (0)
#endif
#endif
#endif
#endif
#endif
#endif
    if (![j[@"route"] isEqual:@"B"]) FAIL("不是 B 反射（route ≠ B；A 路线 / PC 链反射已退役）");
    {   // Switch 原版翻译：种类与 NVN 槽号已由 dmsh_build.py 从 MSL 成员名解出 | Translated original Switch shaders: kind and NVN slot number are already parsed from the MSL member names by dmsh_build.py
        NSArray *bs = j[@"bindings"];
        if (![bs isKindOfClass:[NSArray class]]) FAIL("缺 bindings");
        if (bs.count > NVN_REFL_MAXB) FAIL("绑定 %lu 个，超上限 %d", (unsigned long)bs.count, NVN_REFL_MAXB);
        o->route_b = 1; o->abi = 0;   // spirv-cross 第 0 组 → [[buffer(0)]] | spirv-cross set 0 → [[buffer(0)]]
        for (NSDictionary *b in bs) {
#if defined(GAME_JAMBOREE)
            if (![b isKindOfClass:[NSDictionary class]] || ![b[@"kind"] isKindOfClass:[NSString class]] ||
                ![b[@"arg_id"] isKindOfClass:[NSNumber class]] || ![b[@"msl_name"] isKindOfClass:[NSString class]] ||
                ![b[@"msl_type"] isKindOfClass:[NSString class]]) FAIL("invalid shader binding");
#endif
            NSString *k = b[@"kind"]; nvn_rbind *r = &o->b[o->nb];
            id rg = b[@"reg"]; int reg = [rg isKindOfClass:[NSNumber class]] ? [rg intValue] : -1, aid = [b[@"arg_id"] intValue];
#if defined(GAME_JAMBOREE)
#include "jamboree_array.inc"
#endif
#if defined(GAME_LM3) || defined(GAME_ORI)
            /* An indexed texture array (Luigi's Mansion 3's shadow cascades): Ryujinx's BindlessToArray turns a handle loaded
               from c[2] at a dynamic offset into array element offset / 8 (fp_t..._cb2_0, base 0). Element e is the combined
               handle at byte 8e, i.e. NVN texture slot e - 4 (combined handles start at c[2] + 0x20); elements 0..3 are driver
               data and stay unbound (reg >= 128 binds the dummy). Each element is its own argument id, as Metal lays out arrays. */
            NSString *mt = b[@"msl_type"], *mn = b[@"msl_name"];
            if (reg < 0 && [mt isKindOfClass:[NSString class]] && [mt hasPrefix:@"array<"] && ([k isEqualToString:@"tex"] || [k isEqualToString:@"samp_tex"])) {
                NSRange comma = [mt rangeOfString:@"," options:NSBackwardsSearch]; int count = comma.location == NSNotFound ? 0 : [[mt substringFromIndex:comma.location + 1] intValue];
                if (![mn containsString:@"_cb2_0"] || count < 1) FAIL("B 绑定 %s：贴图数组 %s 不是 c[2] 基址 0 的索引数组", mn.UTF8String, mt.UTF8String);
                if (o->nb + count > NVN_REFL_MAXB) FAIL("贴图数组 %s 展开后绑定超上限 %d", mn.UTF8String, NVN_REFL_MAXB);
                for (int e = 0; e < count; e++) {
                    r = &o->b[o->nb++]; r->aid = (uint16_t)(aid + e); r->reg = e >= 4 ? (uint16_t)(e - 4) : 0xffff;
                    if ([k isEqualToString:@"tex"]) { r->kind = NVN_RB_TEX; dummy_kind([mt substringFromIndex:6], &r->dtt, &r->dpf); } else r->kind = NVN_RB_SAMPT;
                }
                continue;
            }
#elif defined(GAME_TOMODACHI)
            r->count = 1;
#endif
            r->aid = (uint16_t)aid; r->reg = reg < 0 ? 0 : (uint16_t)reg;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_EOW)
            /* Echoes of Wisdom (compute 6f999f70…): a size query (get_width / get_height only) on texture handle 0x48, which
               is the shader's own image cp_i_cb2_48_ (driver bank 2, offset 0x48). The translator finds no texture slot
               for it (reg null). Such a cp_t_tcb_<h> is bound as that image (same Metal texture), and its sampler as
               sampler 0, which a size query never uses. Any other slotless binding still fails below. */
            if (reg < 0 && [b[@"msl_name"] hasPrefix:@"cp_t_tcb_"] && ([b[@"kind"] isEqual:@"tex"] || [b[@"kind"] isEqual:@"samp_tex"])) {
                NSString *h = [b[@"msl_name"] substringFromIndex:9];
                if ([h hasSuffix:@"Smplr"]) h = [h substringToIndex:h.length - 5];
                NSString *img = [NSString stringWithFormat:@"cp_i_cb2_%@_", h];
                for (NSDictionary *c in bs) if ([c[@"kind"] isEqual:@"img"] && [c[@"msl_name"] isEqual:img] && [c[@"reg"] isKindOfClass:[NSNumber class]]) {
                    if ([b[@"kind"] isEqual:@"tex"]) {
                        r->kind = NVN_RB_IMG; r->reg = (uint16_t)[c[@"reg"] intValue]; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = 0;
                        fprintf(stderr, "[nvn-refl] %s: slotless texture bound as image %s (reg %d), size query\n", [j[@"key"] UTF8String], img.UTF8String, r->reg);
                    } else { r->kind = NVN_RB_SAMPT; r->reg = 0; }
                    o->nb++; goto next_binding;
                }
            }
#endif
#endif
#endif
            if ([k isEqualToString:@"cbuf"]) r->kind = NVN_RB_CBUF;
            else if ([k isEqualToString:@"samp"]) r->kind = NVN_RB_SAMP;
            else if ([k isEqualToString:@"samp_tex"]) r->kind = NVN_RB_SAMPT;
            else if ([k isEqualToString:@"tex"]) { r->kind = NVN_RB_TEX; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
            else if ([k isEqualToString:@"img"]) { r->kind = NVN_RB_IMG; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = refl_rw(b); }
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
            else if ([k isEqualToString:@"img"]) {
                r->kind = NVN_RB_IMG; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = refl_rw(b);
                NSString *mt = b[@"msl_type"];
                if ([mt isKindOfClass:[NSString class]] && [mt hasPrefix:@"device "] && [mt hasSuffix:@"*"]) { r->ptr = 1; r->rw = 1; }
            }
#else
            else if ([k isEqualToString:@"img"]) { r->kind = NVN_RB_IMG; dummy_kind(b[@"msl_type"], &r->dtt, &r->dpf); r->rw = refl_rw(b); }
#endif
#endif
            else if ([k isEqualToString:@"tbuf"]) { r->kind = NVN_RB_TBUF; uint8_t tt; dummy_kind(b[@"msl_type"], &tt, &r->dpf); }
            else if ([k isEqualToString:@"sbuf"]) { r->kind = NVN_RB_SBUFP; r->rw = refl_rw(b); }
            else if ([k isEqualToString:@"ubo_ptr"]) r->kind = NVN_RB_UBOP;
            else if ([k isEqualToString:@"sbuf_ubo"]) { r->kind = NVN_RB_SBUFU; r->rw = refl_rw(b); r->off = (uint16_t)[b[@"off"] intValue]; }
            else if ([k isEqualToString:@"support"]) r->kind = NVN_RB_SUPPORT;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PSV) || defined(GAME_XC3)
            else if ([k isEqualToString:@"tfe"]) { r->kind = NVN_RB_TFE; r->rw = 1; }
            else if ([k isEqualToString:@"vb_info"]) { r->kind = NVN_RB_VBINFO; r->rw = 1; }   /* rw: per-draw resources, never an argument-buffer reuse */
            else if ([k isEqualToString:@"vtx_out"]) { r->kind = NVN_RB_VTXOUT; r->rw = 1; }
            else if ([k isEqualToString:@"gs_vtx_out"]) { r->kind = NVN_RB_GSVOUT; r->rw = 1; }
            else if ([k isEqualToString:@"gs_idx_out"]) { r->kind = NVN_RB_GSIOUT; r->rw = 1; }
            else if ([k isEqualToString:@"ib_tex"]) { r->kind = NVN_RB_IBTEX; r->rw = 1; }
            else if ([k isEqualToString:@"trb_tex"]) { r->kind = NVN_RB_TRBTEX; r->rw = 1; }
            else if ([k isEqualToString:@"vb_tex"]) { r->kind = NVN_RB_VBTEX; r->rw = 1; }
#endif
#endif
            else if ([k isEqualToString:@"c1"]) r->kind = NVN_RB_C1;
            else if ([k isEqualToString:@"drvcb"]) r->kind = [b[@"bank"] intValue] == 2 ? NVN_RB_DRV2 : NVN_RB_DRV0;
            else FAIL("B 绑定种类 %s 未实现（%s）", k.UTF8String, [b[@"msl_name"] UTF8String]);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
            /* Bindless (the translator names it <stage>_t_cb<slot>_<word>): the combined handle is read from a user uniform
               block, not from the texture bind table, so the translator leaves reg empty; decode slot and offset here. */
            if ((r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT) && reg < 0) {
                NSString *n = b[@"msl_name"]; NSRegularExpression *re = [NSRegularExpression regularExpressionWithPattern:@"^[a-z]+_t\\w*?_cb(\\d+)_([0-9A-F]+)(Smplr)?$" options:0 error:nil];
                NSTextCheckingResult *m = [n isKindOfClass:[NSString class]] ? [re firstMatchInString:n options:0 range:NSMakeRange(0, n.length)] : nil;
                if (m) {
                    unsigned long slot = strtoul([[n substringWithRange:[m rangeAtIndex:1]] UTF8String], NULL, 10), h = strtoul([[n substringWithRange:[m rangeAtIndex:2]] UTF8String], NULL, 16);
                    if (h >> 28) FAIL("B 绑定 %s：分开的贴图 / 采样器句柄未实现", n.UTF8String);   // separate texture and sampler handles
                    if ((slot & 0xffff) >= 16 || (slot >> 16) || (h & 0x3fff) * 4 + 4 > 0xffff) FAIL("B 绑定 %s：uniform 槽或偏移越界", n.UTF8String);
                    reg = (int)(slot & 0xffff); r->reg = (uint16_t)reg; r->off = (uint16_t)((h & 0x3fff) * 4);
                    r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                }
            }
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU || r->kind == NVN_RB_TEXU || r->kind == NVN_RB_SAMPU) && reg < 0)
#elif defined(GAME_LM3) || defined(GAME_ORI)
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
#elif defined(GAME_TOMODACHI)
            NSString *type = b[@"msl_type"];
            if ([type hasPrefix:@"array<"]) {
                NSRange comma = [type rangeOfString:@"," options:NSBackwardsSearch];
                if (comma.location == NSNotFound || ![type hasSuffix:@">"]) FAIL("Malformed resource array");
                NSString *length = [type substringWithRange:NSMakeRange(comma.location+1, type.length-comma.location-2)];
                NSScanner *scanner = [NSScanner scannerWithString:length]; int count;
                if (![scanner scanInt:&count] || !scanner.isAtEnd || count < 1 || count > NVN_REFL_MAXS) FAIL("Invalid resource array length");
                r->count = (uint16_t)count;
                type = [type substringWithRange:NSMakeRange(6, comma.location-6)];
                dummy_kind(type, &r->dtt, &r->dpf);
            }
            if (aid < 0 || aid >= NVN_REFL_MAXS || r->count > NVN_REFL_MAXS-aid) FAIL("Argument resource range exceeds capacity");
            for (int previous=0; previous<o->nb; previous++) {
                const nvn_rbind *q=&o->b[previous];
                if (aid < q->aid+q->count && q->aid < aid+r->count) FAIL("Overlapping argument resources");
            }
            if (reg < 0 && (r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT)) {
                const char *name = [b[@"msl_name"] UTF8String];
                const char *cb = name ? strstr(name, "_cb") : NULL;
                unsigned bank, word; int consumed=0;
                if (!cb || sscanf(cb,"_cb%u_%x%n",&bank,&word,&consumed)!=2 ||
                    (cb[consumed] && strcmp(cb+consumed,"Smplr")) || bank<3 || bank>18 || word>16383)
                    FAIL("Unsupported uniform texture name: %s", name ? name : "?");
                r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                r->reg = (uint16_t)(bank-3); r->off = (uint16_t)(word*4);
            } else if (r->count != 1) FAIL("Unsupported resource array source");
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
#else
#if defined(GAME_OT0)
            { NSString *nm = b[@"msl_name"]; if ([nm isKindOfClass:[NSString class]] && [nm containsString:@"_cb0_"] && [nm containsString:@"["]) r->arr = 1; }
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
#elif defined(GAME_PSV) || defined(GAME_XC3)
            { NSString *nm = b[@"msl_name"]; if ([nm isKindOfClass:[NSString class]] && [nm containsString:@"_cb0_"] && [nm containsString:@"["]) r->arr = 1; }
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU || r->kind == NVN_RB_TFE || r->kind == NVN_RB_VBTEX) && reg < 0)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
            if ((r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT) && reg < 0) {   // Super Mario Odyssey: handle from a uniform block
                int u = utex_slot(o, b[@"msl_name"], err, errlen);
                if (u == -2) return 1;
                if (u >= 0) r->reg = (uint16_t)(reg = u);
            }
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
#else
#if defined(GAME_EOW)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
            /* A combined handle in a user constant buffer has no fixed NVN texture register. Maxwell c3..c16
               are NVN user uniform slots 0..13; the name's hexadecimal offset is in 32-bit words. */
            if (reg < 0 && (r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT)) {
                const char *name = [b[@"msl_name"] UTF8String], *at = name ? strstr(name, "_t_cb") : NULL;
                if (at) {
                    char *end; errno = 0;
                    unsigned long bank = strtoul(at + 5, &end, 10);
                    if (errno || end == at + 5 || *end != '_') FAIL("invalid uniform texture binding %s", name);
                    const char *word_start = end + 1; unsigned long word = strtoul(word_start, &end, 16);
                    const char *suffix = r->kind == NVN_RB_SAMPT ? "Smplr" : "";
                    if (errno || end == word_start || strcmp(end, suffix) || bank < 3 || bank > 16 || word > 0x3fff)
                        FAIL("uniform texture binding out of range or unsupported: %s", name);
                    reg = (int)bank - 3; r->reg = (uint16_t)reg; r->off = (uint16_t)(word * 4);
                    r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                }
            }
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
            /* A combined handle in a user constant buffer has no fixed NVN texture register. Maxwell c3..c16
               are NVN user uniform slots 0..13; the name's hexadecimal offset is in 32-bit words. */
            if (reg < 0 && (r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT)) {
                const char *name = [b[@"msl_name"] UTF8String], *at = name ? strstr(name, "_t_cb") : NULL;
                if (at) {
                    char *end; errno = 0;
                    unsigned long bank = strtoul(at + 5, &end, 10);
                    if (errno || end == at + 5 || *end != '_') FAIL("invalid uniform texture binding %s", name);
                    const char *word_start = end + 1; unsigned long word = strtoul(word_start, &end, 16);
                    const char *suffix = r->kind == NVN_RB_SAMPT ? "Smplr" : "";
                    if (errno || end == word_start || strcmp(end, suffix) || bank < 3 || bank > 16 || word > 0x3fff)
                        FAIL("uniform texture binding out of range or unsupported: %s", name);
                    reg = (int)bank - 3; r->reg = (uint16_t)reg; r->off = (uint16_t)(word * 4);
                    r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                }
            }
#else
#if defined(GAME_AOCX) || defined(GAME_P5R)
            /* A combined handle in a user constant buffer has no fixed NVN texture register. Maxwell c3..c16
               are NVN user uniform slots 0..13; the name's hexadecimal offset is in 32-bit words. */
            if (reg < 0 && (r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT)) {
                const char *name = [b[@"msl_name"] UTF8String], *at = name ? strstr(name, "_t_cb") : NULL;
                if (at) {
                    char *end; errno = 0;
                    unsigned long bank = strtoul(at + 5, &end, 10);
                    if (errno || end == at + 5 || *end != '_') FAIL("invalid uniform texture binding %s", name);
                    const char *word_start = end + 1; unsigned long word = strtoul(word_start, &end, 16);
                    const char *suffix = r->kind == NVN_RB_SAMPT ? "Smplr" : "";
                    if (errno || end == word_start || strcmp(end, suffix) || bank < 3 || bank > 16 || word > 0x3fff)
                        FAIL("uniform texture binding out of range or unsupported: %s", name);
                    reg = (int)bank - 3; r->reg = (uint16_t)reg; r->off = (uint16_t)(word * 4);
                    r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                }
            }
#elif defined(GAME_W3)
            /* A combined handle in a user constant buffer has no fixed NVN texture register. Maxwell c3..c16
               are NVN user uniform slots 0..13; the name's hexadecimal offset is in 32-bit words. */
            if (reg < 0 && (r->kind == NVN_RB_TEX || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_SAMP)) {
                const char *name = [b[@"msl_name"] UTF8String], *at = name ? strstr(name, "_t_cb") : NULL;
                /* Tears of the Kingdom's translator (Service.cs DecodeTex) packs both handles' banks into the name:
                   _t_cb<slots>_<handle hex>, slots = texture bank | (sampler bank + 1) << 16, handle = word0 | word1 << 14 |
                   type << 28 (type != 0: word1 is the separate sampler handle's word). A texture or sampler whose handle
                   word sits in a user constant buffer (banks 3..16) is read from that buffer at bind time (TEXU / SAMPU),
                   as the older single-bank names below. The Witcher 3: "fp_t_cb720898_2000405CSmplr" = sampler handle in
                   c10 word 1 (2026-11-23). */
                if (at) {
                    char *e1; errno = 0;
                    unsigned long slots = strtoul(at + 5, &e1, 10);
                    if (!errno && e1 != at + 5 && *e1 == '_' && slots > 0xffff) {
                        char *e2; unsigned long h = strtoul(e1 + 1, &e2, 16);
                        const char *suffix = r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_SAMP ? "Smplr" : "";
                        unsigned long tb = slots & 0xffff, sb = (slots >> 16) - 1, ty = h >> 28;
                        unsigned long word = r->kind == NVN_RB_TEX ? (h & 0x3fff) : ty ? ((h >> 14) & 0x3fff) : (h & 0x3fff);
                        unsigned long bank = r->kind == NVN_RB_TEX ? tb : ty ? sb : tb;
                        if (e2 != e1 + 1 && !strcmp(e2, suffix) && bank >= 3 && bank <= 16 && word <= 0x3fff) {
                            reg = (int)bank - 3; r->reg = (uint16_t)reg; r->off = (uint16_t)(word * 4);
                            r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                            at = NULL;
                        }
                    }
                }
                if (at) {
                    char *end; errno = 0;
                    unsigned long bank = strtoul(at + 5, &end, 10);
                    if (errno || end == at + 5 || *end != '_') FAIL("invalid uniform texture binding %s", name);
                    const char *word_start = end + 1; unsigned long word = strtoul(word_start, &end, 16);
                    const char *suffix = r->kind == NVN_RB_SAMPT ? "Smplr" : "";
                    if (errno || end == word_start || strcmp(end, suffix) || bank < 3 || bank > 16 || word > 0x3fff)
                        FAIL("uniform texture binding out of range or unsupported: %s", name);
                    reg = (int)bank - 3; r->reg = (uint16_t)reg; r->off = (uint16_t)(word * 4);
                    r->kind = r->kind == NVN_RB_TEX ? NVN_RB_TEXU : NVN_RB_SAMPU;
                }
            }
#endif
#endif
#endif
#endif
            if ((r->kind == NVN_RB_CBUF || r->kind == NVN_RB_SAMP || r->kind == NVN_RB_SAMPT || r->kind == NVN_RB_TEX || r->kind == NVN_RB_IMG || r->kind == NVN_RB_TBUF || r->kind == NVN_RB_SBUFP || r->kind == NVN_RB_UBOP || r->kind == NVN_RB_SBUFU) && reg < 0)
#endif
#endif
                FAIL("B 绑定 %s 没解出槽号", [b[@"msl_name"] UTF8String]);
            o->nb++;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_EOW)
            next_binding:;
#endif
#endif
#endif
        }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0)
        o->bindless_slots = [j[@"bindless_slots"] boolValue] ? 1 : 0;
#elif defined(GAME_PSV) || defined(GAME_XC3)
        o->bindless_slots = [j[@"bindless_slots"] boolValue] ? 1 : 0;
        o->in_words = (uint16_t)[j[@"in_words"] intValue]; o->out_words = (uint16_t)[j[@"out_words"] intValue];
#endif
#endif
        NSDictionary *dr = j[@"drv_reads"];
        if ([dr isKindOfClass:[NSDictionary class]]) { o->drv_read[0] = dr[@"0"] != nil; o->drv_read[2] = dr[@"2"] != nil; }
        NSArray *uf = j[@"drv_unfillable"];
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) {
            for (id u in uf) if (![u isKindOfClass:[NSString class]] || [u containsString:@"dynamic"]) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
            o->drv_json_unfillable = 1;
        }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
#else
#if defined(GAME_EOW)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        if ([uf isKindOfClass:[NSArray class]] && uf.count) fprintf(stderr, "[totk] warning: unfillable driver cb words (read as 0): %s\n", [[uf componentsJoinedByString:@" "] UTF8String]);
#else
#if defined(GAME_JAMBOREE)
        /* The shared translator predates the draw base instance in this
           replay path. Accept exactly the vertex word we supply below. */
        if ([uf isKindOfClass:[NSArray class]]) for (id u in uf) {
            if ([j[@"stage"] isEqual:@"vs"] && [u isEqual:@"c0+0x644"]) continue;
            FAIL("unavailable driver constant: %s", [[u description] UTF8String]);
        }
#else
        if ([uf isKindOfClass:[NSArray class]] && uf.count) FAIL("运行时读驱动段的回放层填不了的位置：%s", [[uf componentsJoinedByString:@" "] UTF8String]);
#endif
#endif
#endif
#endif
#endif
        NSString *c1 = j[@"c1"];
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#else
#if defined(GAME_EOW)
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        /* Up to the 64 KiB constant segment the runtime declares (nvn_mtl.m C1_DECL_SIZE; c1_len is 16-bit): Age of Calamity's
           shaders carry c1 segments beyond the 4 KB the array had (4,352 bytes in its first battle). */
        if (c1.length % 2 || c1.length / 2 > 0xffff) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
        if (c1.length && !(o->c1 = malloc(c1.length / 2))) FAIL("c1 的 %lu 字节分配失败", (unsigned long)c1.length / 2);
#else
        if (c1.length % 2 || c1.length / 2 > sizeof o->c1) FAIL("c1 长 %lu 字节，超上限或不成对", (unsigned long)c1.length / 2);
#endif
#endif
#endif
#endif
#endif
#endif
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
