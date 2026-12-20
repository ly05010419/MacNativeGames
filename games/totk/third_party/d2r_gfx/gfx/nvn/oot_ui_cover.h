/* Ocarina of Time's UI quads on a screen that is not 16:9 (2026-12-12; a 16:10 player saw a black block in the middle of
   the screen at scene changes). nvn_mtl.m (uw_ui_squeeze) puts every draw after the upscaler network into the middle 16:9
   so the HUD keeps its shape. The curtain of a scene change is such a draw as well: squeezed, it left the scene showing
   above and below (16:10) or beside it (21:9). Tears of the Kingdom's checks for a full-screen quad do not know this
   game's quads: 12 vertices (a quad and its soft edge, 24 bytes each) with 30 indices, placed by the vertex shader's
   storage block (floats 0..11: three rows of the pane's matrix, 28 / 29: its size) and projected by its constant buffer
   (four columns). The arithmetic is the translated shaders' own (35514a24 untextured, 3dea3175 textured: the same).
   Nothing here depends on the runtime. Tested in tests/test_oot_ui_cover.c. */
#pragma once
#include <math.h>

enum { OOT_UI_VERTS = 12, OOT_UI_INDICES = 30, OOT_UI_STRIDE = 24, OOT_UI_PANE_FLOATS = 30 };

/* The quad's NDC box (x0, x1, y0, y1). 0: it cannot be told (behind the eye, not a number). */
static inline int oot_ui_quad_box(const float (*v)[4], int n, const float *pane, const float proj[16], float box[4]) {
    box[0] = box[2] = INFINITY; box[1] = box[3] = -INFINITY;
    for (int i = 0; i < n; i++) {
        const float x = v[i][0] * pane[28], y = v[i][1] * pane[29]; float w[3], q[4];
        for (int r = 0; r < 3; r++) w[r] = pane[4 * r] * x + pane[4 * r + 1] * y + pane[4 * r + 2] * v[i][2] + pane[4 * r + 3] * v[i][3];
        for (int c = 0; c < 4; c++) q[c] = proj[c] * w[0] + proj[4 + c] * w[1] + proj[8 + c] * w[2] + proj[12 + c];
        const float nx = q[0] / q[3], ny = q[1] / q[3];
        if (!(q[3] > 1e-6f) || !isfinite(nx) || !isfinite(ny)) return 0;
        box[0] = fminf(box[0], nx); box[1] = fmaxf(box[1], nx); box[2] = fminf(box[2], ny); box[3] = fmaxf(box[3], ny);
    }
    return n > 0;
}
/* 1: an upright quad over the whole 16:9 layout. A turned one's box says nothing about its corners. */
static inline int oot_ui_covers(const float *pane, const float box[4]) {
    const float turn = fabsf(pane[1]) + fabsf(pane[4]), along = fabsf(pane[0]) + fabsf(pane[5]), edge = 0.996f;
    return turn <= 0.001f * along && box[0] <= -edge && box[1] >= edge && box[2] <= -edge && box[3] >= edge;
}
