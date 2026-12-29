// 着色器反射 json（B：Switch 原版翻译，tools/dmsh_build.py 出）→ 定长 C 数组（nvn_refl.h）
// Shader reflection json (B: produced by translating the original Switch shaders, output of tools/dmsh_build.py) → fixed-length C arrays (nvn_refl.h)
#import "nvn_refl.h"
#include "nvn_obj.h"
#import <Metal/Metal.h>
#include <ctype.h>
#include <limits.h>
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
#if !defined(GAME_FEFW)
/* Strict parser for an NSNumber vec4 byte offset: rejects booleans, floats/doubles,
   negatives, and values > UINT_MAX - 12 before narrowing to unsigned. */
static int parse_ns_vec4_off(id vo, unsigned *out) {
    if (![vo isKindOfClass:[NSNumber class]] || CFGetTypeID((__bridge CFTypeRef)vo) == CFBooleanGetTypeID()) return 0;
    NSNumber *n = (NSNumber *)vo;
    const char *t = n.objCType;
    if (!t || t[0] == 'f' || t[0] == 'd' || t[0] == 'D') return 0;
    if (t[0] == 'c' || t[0] == 's' || t[0] == 'i' || t[0] == 'l' || t[0] == 'q') {
        long long sv = n.longLongValue;
        if (sv < 0 || (uint64_t)sv > (uint64_t)(UINT_MAX - 12u)) return 0;
        *out = (unsigned)sv;
        return 1;
    }
    unsigned long long uv = n.unsignedLongLongValue;
    if (uv > (uint64_t)(UINT_MAX - 12u)) return 0;
    *out = (unsigned)uv;
    return 1;
}
/* Strict parser for "c<bank>+0x<hex>" driver-segment entries: rejects signs, leading-zero banks,
   >32-bit hex truncation, and trailing junk. */
static int parse_drv_word(const char *s, int *bank_out, unsigned *off_out) {
    if (!s || s[0] != 'c') return 0;
    const char *p = s + 1;
    if (*p < '0' || *p > '9') return 0;
    if (*p == '0' && p[1] >= '0' && p[1] <= '9') return 0;
    uint64_t bank = 0;
    while (*p >= '0' && *p <= '9') {
        bank = bank * 10u + (uint64_t)(*p++ - '0');
        if (bank > INT_MAX) return 0;
    }
    if (p[0] != '+' || p[1] != '0' || p[2] != 'x') return 0;
    p += 3;
    if (!isxdigit((unsigned char)*p)) return 0;
    uint64_t off = 0;
    while (isxdigit((unsigned char)*p)) {
        unsigned d = *p <= '9' ? (unsigned)(*p - '0') : (unsigned)(tolower((unsigned char)*p) - 'a' + 10);
        off = (off << 4) | d;
        if (off > UINT_MAX) return 0;
        p++;
    }
    if (*p != '\0') return 0;
    *bank_out = (int)bank;
    *off_out = (unsigned)off;
    return 1;
}
/* Legacy reflection JSON without drv_reads[bank].word_offsets (e.g. the 2026-11-09 iOS device translator
   prebuilt/ios-arm64/libtotk_xlate.a) reports 16-byte vec4 base offsets in drv_unfillable ("c0+0x0" for a compute
   shader reading only cp_c0._m0[0].y at c0+0x4, or "c0+0x640" for vp_c0._m0[100].y at c0+0x644). Verify every word
   of that vec4 actually read in MSL code (skipping comments and string/char literals) against nvn_drv_word_filled
   using strict SPIRV-Cross direct-dereference syntax (*<ident>.<stage>_c<bank>)._m0[<canonical-dec>]. */
static int is_ident_c(unsigned char c) { return isalnum(c) || c == '_'; }
static int is_ident_start(unsigned char c) { return isalpha(c) || c == '_'; }
/* Match "(*<ident>.<tok>)._m0[" at p, returning a pointer just past '[' or NULL. */
static const char *match_direct_deref(const char *p, const char *tok, int tlen) {
    if (p[0] != '(' || p[1] != '*') return NULL;
    const char *q = p + 2;
    if (!is_ident_start((unsigned char)*q)) return NULL;
    while (is_ident_c((unsigned char)*q)) q++;
    if (*q != '.') return NULL;
    q++;
    if (strncmp(q, tok, (size_t)tlen) != 0) return NULL;
    q += tlen;
    if (strncmp(q, ")._m0[", 6) != 0) return NULL;
    return q + 6;
}
/* Verify EVERY read of <stage>_c<bank> in MSL code (skipping comments and literals) against nvn_drv_word_filled,
   requiring strict SPIRV-Cross direct-dereference syntax (*<ident>.<tok>)._m0[<canonical-dec>] preceded by an
   allowlisted expression-start token (never a callee like helper, helper<T>, (helper), or fn[0]). When require_off
   is non-zero, also confirm vec4_off itself is referenced in the MSL. Checking all reads in every legacy bank
   prevents unflagged vec4s whose base word happens to be filled (same-bank or cross-bank, e.g. c2+0x960 reading
   unfilled .z at 0x968) from slipping past. */
static int is_expr_prefix_punct(char c) {
    return c == '=' || c == '(' || c == '[' || c == '{' || c == ',' || c == ';' || c == '?' || c == ':' ||
           c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '&' || c == '|' || c == '^' ||
           c == '!' || c == '~' || c == '<';
}
static int msl_drv_bank_filled(int st, int bank, int require_off, unsigned vec4_off, NSString *msl, int *saw_binst) {
    if (!msl || (require_off && (vec4_off & 15u))) return 0;
    const char *pfx = st == 0 ? "vp" : st == 1 ? "fp" : st == 5 ? "cp" : NULL;
    if (!pfx || (bank != 0 && bank != 2)) return 0;
    const char *s = msl.UTF8String; if (!s) return 0;
    char tok[16]; int tlen = snprintf(tok, sizeof tok, "%s_c%d", pfx, bank);
    int found = 0, any_read = 0, prev_expr_ok = 1, prev_ptr_or_ref = 0;
    for (const char *p = s; *p; ) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f' || *p == '\v') { p++; continue; }
        if (p[0] == '/' && p[1] == '/') {
            p += 2; while (*p && *p != '\n') p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            p += 2; while (*p && !(p[0] == '*' && p[1] == '/')) p++;
            if (*p) p += 2;
            continue;
        }
        if (*p == '"' || *p == '\'') {
            char qch = *p++;
            while (*p && *p != qch) { if (*p == '\\' && p[1]) p += 2; else p++; }
            if (*p) p++;
            prev_expr_ok = 0; prev_ptr_or_ref = 0;
            continue;
        }
        if (*p == '(') {
            const char *q = match_direct_deref(p, tok, tlen);
            if (q) {
                if (!prev_expr_ok) return 0;   /* reject helper(...), helper<T>(...), (helper)(...), fn[0](...) */
                if (*q < '0' || *q > '9') return 0;              /* dynamic or non-numeric index */
                if (*q == '0' && q[1] >= '0' && q[1] <= '9') return 0;  /* reject octal/leading-zero */
                uint64_t idx = 0;
                while (*q >= '0' && *q <= '9') {
                    idx = idx * 10u + (uint64_t)(*q++ - '0');
                    if (idx > (UINT_MAX / 16u)) return 0;
                }
                if (*q == 'u') q++;
                if (*q != ']') return 0;
                p = q + 1;
                unsigned base_off = (unsigned)(idx * 16u);
                any_read = 1;
                if (require_off && base_off == vec4_off) found = 1;
                if (*p == '.') {
                    const char *r = p + 1, *sw = r;
                    while (*r == 'x' || *r == 'y' || *r == 'z' || *r == 'w') r++;
                    if (r > sw && !is_ident_c((unsigned char)*r)) {
                        for (const char *c = sw; c < r; c++) {
                            unsigned comp = *c == 'x' ? 0u : *c == 'y' ? 1u : *c == 'z' ? 2u : 3u;
                            unsigned woff = base_off + comp * 4u;
                            if (!nvn_drv_word_filled(st, bank, woff)) return 0;
                            if (saw_binst && st == 0 && bank == 0 && woff == NVN_C0_BASE_INSTANCE) *saw_binst = 1;
                        }
                        p = r;
                        prev_expr_ok = 0; prev_ptr_or_ref = 0;
                        continue;
                    }
                }
                /* No .xyzw swizzle: whole vec4 read -> all four words must be filled */
                for (unsigned w = 0; w < 16u; w += 4u) {
                    if (!nvn_drv_word_filled(st, bank, base_off + w)) return 0;
                    if (saw_binst && st == 0 && bank == 0 && base_off + w == NVN_C0_BASE_INSTANCE) *saw_binst = 1;
                }
                prev_expr_ok = 0; prev_ptr_or_ref = 0;
                continue;
            }
            prev_expr_ok = 1; prev_ptr_or_ref = 0; p++;
            continue;
        }
        if (is_ident_start((unsigned char)*p)) {
            const char *end = p + 1;
            while (is_ident_c((unsigned char)*end)) end++;
            size_t len = (size_t)(end - p);
            if (len == (size_t)tlen && !memcmp(p, tok, len)) {
                if (prev_ptr_or_ref && !strncmp(end, " [[id(", 6)) {
                    p = end + 6; prev_expr_ok = 0; prev_ptr_or_ref = 0;
                    continue;
                }
                return 0;   /* conservative: bare alias, helper argument, or non-standard access */
            }
            prev_expr_ok = (len == 6 && !memcmp(p, "return", 6));
            prev_ptr_or_ref = 0;
            p = end;
            continue;
        }
        prev_ptr_or_ref = (*p == '*' || *p == '&');
        prev_expr_ok = is_expr_prefix_punct(*p);
        p++;
    }
    return require_off ? found : any_read;
}
#endif

int nvn_refl_from_json(NSDictionary *j, nvn_refl *o, char *err, int errlen) {
    return nvn_refl_from_json_msl(j, nil, o, err, errlen);
}

int nvn_refl_from_json_msl(NSDictionary *j, NSString *msl, nvn_refl *o, char *err, int errlen) {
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
            int used_legacy = 0;
            for (id u in uf) {
                const char *s = [u isKindOfClass:[NSString class]] ? [(NSString *)u UTF8String] : "";
                int bank = -1; unsigned off = 0;
                int ok = st >= 0 && parse_drv_word(s, &bank, &off);
                NSDictionary *bd = (ok && [dr isKindOfClass:[NSDictionary class]]) ? dr[[NSString stringWithFormat:@"%d", bank]] : nil;
                int legacy = [bd isKindOfClass:[NSDictionary class]] && bd[@"word_offsets"] == nil;
                if (ok && legacy) {
                    used_legacy = 1;
                    if ([bd[@"dynamic"] isKindOfClass:[NSNumber class]] && [bd[@"dynamic"] boolValue]) {
                        [left addObject:[u description]];
                        continue;
                    }
                    int saw_binst = 0;
                    if (msl) {
                        if (msl_drv_bank_filled(st, bank, 1, off, msl, &saw_binst)) {
                            if (saw_binst) o->drv_binst = 1;
                            continue;
                        }
                    } else if (!(off & 15u) && off <= UINT_MAX - 12u &&
                               nvn_drv_word_filled(st, bank, off) &&
                               nvn_drv_word_filled(st, bank, off + 4u) &&
                               nvn_drv_word_filled(st, bank, off + 8u) &&
                               nvn_drv_word_filled(st, bank, off + 12u)) {
                        if (st == 0 && bank == 0 && off == (NVN_C0_BASE_INSTANCE & ~15u)) o->drv_binst = 1;
                        continue;
                    }
                } else if (ok && nvn_drv_word_filled(st, bank, off)) {
                    continue;
                }
                [left addObject:[u description]];
            }
            /* Cross-bank legacy check: if legacy fallback cleared any entry, also verify every other
               legacy bank in drv_reads (e.g. an unflagged c2+0x960 whose .z at 0x968 is unfilled). */
            if (used_legacy && !left.count && st >= 0 && [dr isKindOfClass:[NSDictionary class]]) {
                for (id bk in dr) {
                    NSDictionary *bd = dr[bk];
                    if (![bd isKindOfClass:[NSDictionary class]] || bd[@"word_offsets"] != nil) continue;
                    int b = [bk isKindOfClass:[NSString class]] ? ([bk isEqual:@"0"] ? 0 : [bk isEqual:@"2"] ? 2 : -1) : -1;
                    if (b < 0 || ([bd[@"dynamic"] isKindOfClass:[NSNumber class]] && [bd[@"dynamic"] boolValue])) {
                        [left addObject:[NSString stringWithFormat:@"c%@", bk]];
                        continue;
                    }
                    int saw_binst = 0;
                    if (msl) {
                        if (!msl_drv_bank_filled(st, b, 0, 0, msl, &saw_binst)) {
                            [left addObject:[NSString stringWithFormat:@"c%d", b]];
                            continue;
                        }
                        if (saw_binst) o->drv_binst = 1;
                    } else {
                        NSArray *vos = bd[@"vec4_offsets"];
                        if (![vos isKindOfClass:[NSArray class]]) { [left addObject:[NSString stringWithFormat:@"c%d", b]]; continue; }
                        for (id vo in vos) {
                            unsigned v = 0;
                            if (!parse_ns_vec4_off(vo, &v) || (v & 15u) ||
                                !nvn_drv_word_filled(st, b, v) || !nvn_drv_word_filled(st, b, v + 4u) ||
                                !nvn_drv_word_filled(st, b, v + 8u) || !nvn_drv_word_filled(st, b, v + 12u)) {
                                [left addObject:[NSString stringWithFormat:@"c%d+%@", b, vo]];
                                break;
                            }
                        }
                    }
                }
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
