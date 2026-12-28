/* Ocarina of Time's Resolution (the size the 3D is rendered at) and "Upscale to" (the size of the canvas: MetalFX makes
   the 3D that large, then the game draws its UI on it). Plain C, no Cocoa, so tests/test_oot_upscale.py can build it.
   A target is OOT_UP_WINDOW (the picture's own size on the screen, so nothing stretches it afterwards), OOT_UP_OFF (the
   canvas is the render size) or a size packed as w << 16 | h (mfx_target.h). */
#ifndef OOT_UPSCALE_H
#define OOT_UPSCALE_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"

enum { OOT_UP_WINDOW = 0, OOT_UP_OFF = 1, OOT_UP_STOPS = 6 };
/* The render sizes, and each one's own number in graphics-canvas.txt (the list before 2026-12-27: pairs of render size
   and canvas, 0 to 7). 854x480 has no native entry: it is always upscaled. */
static const struct { unsigned w, h; int number; } oot_up_renders[] = {{854,480,0},{1280,720,1},{1920,1080,3},{2560,1440,5},{3840,2160,7}};
enum { OOT_UP_RENDERS = sizeof oot_up_renders / sizeof *oot_up_renders, OOT_UP_480P = 0, OOT_UP_720P = 1, OOT_UP_4K = OOT_UP_RENDERS - 1 };

/* What "Upscale to" offers for a render size: off (not at 480p), the window, then every larger size. 1 at 4K: off alone. */
static inline unsigned oot_up_stops(int render, uint32_t out[OOT_UP_STOPS]) {
    unsigned n = 0;
    if (render != OOT_UP_480P) out[n++] = OOT_UP_OFF;
    if (render != OOT_UP_4K) out[n++] = OOT_UP_WINDOW;
    for (int i = render + 1; i < OOT_UP_RENDERS; i++) out[n++] = mfx_target_pack(oot_up_renders[i].w, oot_up_renders[i].h);
    return n;
}
/* A target the render size does not offer (the render size was raised past it): the window, or off at 4K. */
static inline uint32_t oot_up_valid(int render, uint32_t target) {
    uint32_t s[OOT_UP_STOPS]; unsigned n = oot_up_stops(render, s);
    for (unsigned i = 0; i < n; i++) if (s[i] == target) return target;
    return render == OOT_UP_4K ? OOT_UP_OFF : OOT_UP_WINDOW;
}
/* graphics-canvas.txt's numbers: the pair each one stands for (8 is an old 0; anything else 720p native, the default)... */
static inline void oot_up_from_number(int number, int *render, uint32_t *target) {
    static const struct { int render, canvas; } pairs[] = {{0,1},{1,1},{1,2},{2,2},{2,3},{3,3},{3,4},{4,4},{0,1}};
    if (number < 0 || number >= (int)(sizeof pairs / sizeof *pairs)) number = 1;
    int r = pairs[number].render, c = pairs[number].canvas;
    *render = r; *target = r == c ? (uint32_t)OOT_UP_OFF : mfx_target_pack(oot_up_renders[c].w, oot_up_renders[c].h);
}
/* ...and the number for a pick: its own pair's, else the render size's, which is what an older version then shows. */
static inline int oot_up_number(int render, uint32_t target) {
    for (int i = 0; i < 8; i++) { int r; uint32_t t; oot_up_from_number(i, &r, &t); if (r == render && t == target) return i; }
    return oot_up_renders[render].number;
}
/* graphics-mfx-target.txt: "off", "window" or a size of the list, as Tears of the Kingdom writes it. 0: none of them. */
static inline int oot_up_read(const char *word, uint32_t *target) {
    unsigned w, h; char tail;
    if (!strcmp(word, "off")) { *target = OOT_UP_OFF; return 1; }
    if (!strcmp(word, "window")) { *target = OOT_UP_WINDOW; return 1; }
    if (sscanf(word, "%ux%u%c", &w, &h, &tail) != 2) return 0;
    for (int i = 1; i < OOT_UP_RENDERS; i++) if (oot_up_renders[i].w == w && oot_up_renders[i].h == h) { *target = mfx_target_pack(w, h); return 1; }
    return 0;
}
static inline void oot_up_word(uint32_t target, char *word, size_t size) {
    unsigned w, h; mfx_target_unpack(target, &w, &h);
    if (target == OOT_UP_OFF) snprintf(word, size, "off");
    else if (target == OOT_UP_WINDOW) snprintf(word, size, "window");
    else snprintf(word, size, "%ux%u", w, h);
}
/* The canvas for a pick, 16:9 and even, at most 3840x2160 (the window textures). For the window it is the picture's size
   on a drawable of dw x dh pixels at the aspect ratio picked (present_viewport's), covered both ways: the canvas stays 16:9
   and holds another ratio squeezed (aspect_patch.h). A window no larger than the render, or one not known yet (dw or dh
   0), gives the render size: MetalFX only enlarges. */
static inline void oot_up_canvas(int render, uint32_t target, double dw, double dh, double aspect, unsigned *w, unsigned *h) {
    *w = oot_up_renders[render].w; *h = oot_up_renders[render].h;
    if (target == OOT_UP_OFF) return;
    if (target != OOT_UP_WINDOW) { mfx_target_unpack(target, w, h); return; }
    if (dw >= 1 && dh >= 1) {
        double a = aspect > 0 ? aspect : 16.0 / 9, vw = fmin(dw, dh * a), vh = vw / a, cw = fmin(3840, fmax(vw, vh * 16 / 9));
        unsigned ew = (unsigned)lround(cw / 2) * 2, eh = (unsigned)floor(cw * 9 / 16 / 2 + 1e-6) * 2;
        if (ew >= *w + 32 && eh >= *h + 18) { *w = ew; *h = eh; return; }
    }
    if (render == OOT_UP_480P) { *w = 1280; *h = 720; }   /* 480p: at least its old canvas */
}
#endif
