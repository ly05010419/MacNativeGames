/* games/totk/third_party/d2r_gfx/gfx/nvn/oot_ui_cover.h without the game: which of Ocarina of Time's UI quads cover the
   whole 16:9 layout (a scene change's curtain keeps the canvas at 16:10 and 21:9) and which do not (the HUD, squeezed). */
#include "../games/totk/third_party/d2r_gfx/gfx/nvn/oot_ui_cover.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* A 1920 x 1080 layout centred on 0, y up, as an orthographic projection in four columns. */
static const float ortho[16] = {2 / 1920.f, 0, 0, 0, 0, 2 / 1080.f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/* 12 vertices: the unit quad's corners three times (the quad and its soft edge share them here). */
static int covers(float w, float h, float x, float y, float turn, const float proj[16], float box[4]) {
    float v[OOT_UI_VERTS][4], pane[OOT_UI_PANE_FLOATS];
    for (int i = 0; i < OOT_UI_VERTS; i++) { v[i][0] = i & 1 ? .5f : -.5f; v[i][1] = i & 2 ? .5f : -.5f; v[i][2] = 0; v[i][3] = 1; }
    memset(pane, 0, sizeof pane);
    pane[0] = cosf(turn); pane[1] = -sinf(turn); pane[3] = x; pane[4] = sinf(turn); pane[5] = cosf(turn); pane[7] = y; pane[10] = 1;
    pane[28] = w; pane[29] = h;
    return oot_ui_quad_box(v, OOT_UI_VERTS, pane, proj, box) && oot_ui_covers(pane, box);
}

int main(void) {
    float b[4];
    CHECK(covers(1920, 1080, 0, 0, 0, ortho, b), "the curtain");
    CHECK(fabsf(b[0] + 1) < 1e-5f && fabsf(b[1] - 1) < 1e-5f && fabsf(b[2] + 1) < 1e-5f && fabsf(b[3] - 1) < 1e-5f, "its box %f %f %f %f", b[0], b[1], b[2], b[3]);
    CHECK(covers(2200, 1300, 10, -5, 0, ortho, b), "a curtain larger than the layout");
    CHECK(!covers(300, 80, -700, 450, 0, ortho, b), "the hearts");
    CHECK(fabsf(b[0] + 850 / 960.f) < 1e-5f && fabsf(b[3] - 490 / 540.f) < 1e-5f, "their box %f %f", b[0], b[3]);
    CHECK(!covers(1920, 200, 0, -440, 0, ortho, b), "a band of the full width");
    CHECK(!covers(400, 1080, -760, 0, 0, ortho, b), "a column of the full height");
    CHECK(!covers(1900, 1060, 0, 0, 0, ortho, b), "a frame just inside the layout");
    CHECK(!covers(1920, 1080, 60, 0, 0, ortho, b), "a curtain still sliding in");
    CHECK(!covers(1500, 1500, 0, 0, 0.7854f, ortho, b), "a turned square whose box covers the layout, not its corners");
    float behind[16]; memcpy(behind, ortho, sizeof behind); behind[15] = -1;
    CHECK(!covers(1920, 1080, 0, 0, 0, behind, b), "behind the eye");
    CHECK(!covers(NAN, 1080, 0, 0, 0, ortho, b), "not a number");
    if (!failures) printf("oot ui cover ok\n");
    return failures != 0;
}
