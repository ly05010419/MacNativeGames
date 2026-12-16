/* OoT 131072 shapes a line into its own linear R8 texture. At the end of
   the run, while the page is still mapped, publish only button rectangles.
   The actual image is chosen later, when Metal samples the line. */
#pragma once
#include "oot_stub_area.h"
#include "oot_vr_veneer.h"
#include "../third_party/d2r_gfx/gfx/nvn/totk_prompt_icons.h"
#include <math.h>

static uint32_t oot_prompt_u32(const uint8_t *p) {
    uint32_t v; memcpy(&v, p, sizeof v); return v;
}
static const uint8_t *oot_prompt_ptr(const uint8_t *p) {
    const uint8_t *v; memcpy(&v, p, sizeof v); return v;
}
static void oot_prompt_line(const uint8_t *page, const uint8_t *run) {
    const uint8_t *pixels = oot_prompt_ptr(page + 0xf0);
    unsigned w = oot_prompt_u32(page + 0x140), h = oot_prompt_u32(page + 0x144);
    if (!pixels || !w || !h || w > 8192 || h > 16384) return;
    unsigned n = oot_prompt_u32(run + 0x9c);
    const uint8_t *codes = oot_prompt_ptr(run + 0x20), *glyphs = oot_prompt_ptr(run + 0x28);
    TotkPromptRegion regions[32];
    unsigned count = 0;
    /* The two run layouts store the code point at different offsets.
       Code points and texture coordinates both use 1024-entry blocks. */
    if (!codes || !glyphs || n > 16384) n = 0;
    for (unsigned i = 0; i < n && count < sizeof regions / sizeof *regions; i++) {
        unsigned block = (i >> 10) * sizeof(void *), j = i & 1023;
        const uint8_t *c = oot_prompt_ptr(codes + block), *g = oot_prompt_ptr(glyphs + block);
        if (!c || !g) continue;
        unsigned cp = oot_prompt_u32(c + (run[0xc5] ? j * 0x48 : j * 0xa0 + 8));
        if (!((cp >= 0xe040 && cp <= 0xe047) || cp == 0xe04b || cp == 0xe04c || cp == 0xe056 || cp == 0xe057)) continue;
        float uv[4]; memcpy(uv, g + j * 0xe0 + 0x10, sizeof uv);
        if (!(uv[0] >= 0 && uv[1] >= 0 && uv[2] > 0 && uv[3] > 0 &&
              uv[0] + uv[2] <= 1.001f && uv[1] + uv[3] <= 1.001f)) continue;
        TotkPromptRegion r = {cp, lroundf(uv[0]*w), lroundf(uv[1]*h), lroundf(uv[2]*w), lroundf(uv[3]*h)};
        if (r.width && r.height && r.x + r.width <= w && r.y + r.height <= h) regions[count++] = r;
    }
    totk_prompt_set_atlas(pixels, w, h, w, regions, count);
}
static void oot_prompt_install(Module *m) {
    const char *e = getenv("TOTK_PROMPT_ICONS");
    if (oot_pad_in_text() || (e && !strcmp(e, "0"))) return;
    /* 0x4000 in the runtime gap, before Gohma at 0x5000 and model swap at 0x6000. */
    const uint64_t site = 0x1515e74, finish = 0x150f520, stub = oot_pad_begin(m) + 0x4000;
    const uint32_t bl = 0x80000000u, branch = oot_vr_b(site, stub), tail = oot_vr_b(stub + 20, finish);
    if (!branch || !tail || site + 4 > m->text_end || stub + 32 > oot_pad_end(m) ||
        oot_prompt_u32(m->base + site) != (oot_vr_b(site, finish) | bl)) {
        fprintf(stderr, "[oot] controller prompts: main+%#llx differs from update 131072 (a code mod?); the game's own icons\n",
                (unsigned long long)site);
        return;
    }
    for (unsigned i = 0; i < 32; i++) if (m->base[stub+i]) {
        fprintf(stderr, "[oot] controller prompts: stub area in use; the game's own icons\n");
        return;
    }
    /* Preserve the page and return address, pass the run in x19 to the
       host, then tail-call the original page finalizer on the game stack. */
    uint32_t code[] = {0xa9bf7be0, 0xaa1303e1, 0x58000090, 0xd63f0200, 0xa8c17be0, tail, 0, 0};
    void *host = runtime_hle_wrap_named((void *)oot_prompt_line, "OoT button prompts");
    if (!host) {
        fprintf(stderr, "[oot] controller prompts: no host call left; the game's own icons\n");
        return;
    }
    memcpy(code + 6, &host, sizeof host);
    uint32_t call = branch | bl;
    memcpy(m->base + stub, code, sizeof code);
    memcpy(m->base + site, &call, sizeof call);
    fprintf(stderr, "[oot] controller prompts enabled\n");
}
