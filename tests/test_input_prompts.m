#include "input_prompts.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int runtime_setting_word(const char *name, char *word, size_t size) {
    (void)name; (void)word; (void)size; return 0;
}
void runtime_setting_save(const char *name, const char *word, const char *what) {
    (void)name; (void)word; (void)what;
}
static unsigned mask_hash(const PromptBindings *b, unsigned cp) {
    unsigned char pixels[64 * 64]; memset(pixels, 0, sizeof pixels);
    assert(runtime_prompt_draw(b, cp, pixels, 64, 64, 64));
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < sizeof pixels; i++) h = (h ^ pixels[i]) * 16777619u;
    return h;
}

/* Inspect the silhouettes and arrow positions, independent of the system font. */
static void xbox_masks(PromptBindings b) {
    uint8_t p[64][72];
    memset(p, 0x5a, sizeof p);
    assert(runtime_prompt_draw(&b, 0xe044, *p, 64, 64, sizeof *p));  /* LB: low, outer corner on the left */
    assert(!p[6][32] && !p[57][32] && p[48][9] > 200);
    assert(!p[17][7] && p[17][56] > 200);
    for (int y = 0; y < 64; y++)
        for (int x = 64; x < 72; x++) assert(p[y][x] == 0x5a);
    assert(runtime_prompt_draw(&b, 0xe045, *p, 64, 64, sizeof *p));
    assert(p[17][7] > 200 && !p[17][56]);
    assert(runtime_prompt_draw(&b, 0xe046, *p, 64, 64, sizeof *p));  /* LT, RT: tall, mirrored crowns */
    assert(p[9][21] > 200 && !p[9][42] && p[57][32] > 200);
    assert(runtime_prompt_draw(&b, 0xe047, *p, 64, 64, sizeof *p));
    assert(!p[9][21] && p[9][42] > 200 && p[57][32] > 200);
    assert(runtime_prompt_draw(&b, 0xe056, *p, 64, 64, sizeof *p));  /* L click: arrow, gap, cap */
    assert(p[6][32] > 200 && !p[17][32] && p[30][8] > 200);
    assert(runtime_prompt_draw(&b, 0xe05e, *p, 64, 64, sizeof *p));  /* free movement: rim and gap */
    assert(p[4][32] > 200 && !p[8][32] && p[13][32] > 200);
    assert(runtime_prompt_draw(&b, 0xe054, *p, 64, 64, sizeof *p));  /* horizontal axis */
    assert(p[32][6] > 200 && p[32][57] > 200 && !p[6][32] && !p[57][32]);
    assert(runtime_prompt_draw(&b, 0xe05d, *p, 64, 64, sizeof *p));  /* vertical axis */
    assert(!p[32][6] && !p[32][57] && p[6][32] > 200 && p[57][32] > 200);

    assert(runtime_prompt_draw(&b, 0xe04b, *p, 64, 64, sizeof *p));  /* Menu: three short bars */
    assert(!p[22][32] && !p[32][32] && !p[42][32] && p[26][32] > 200 && p[32][13] > 200);
    assert(runtime_prompt_draw(&b, 0xe04c, *p, 64, 64, sizeof *p));  /* View: overlapping outlines */
    assert(!p[21][15] && !p[41][48] && p[32][32] > 200);

    const unsigned cp[] = {0xe062, 0xe060, 0xe063, 0xe061, 0xe064, 0xe065, 0xe049};
    const unsigned arrows[] = {1, 2, 4, 8, 10, 5, 15};  /* left, up, right, down */
    for (unsigned i = 0; i < sizeof cp / sizeof *cp; i++) {
        assert(runtime_prompt_draw(&b, cp[i], *p, 64, 64, sizeof *p));
        assert(!p[14][14] && p[32][32] > 200);
        unsigned marks = (p[32][12] < 128) | ((p[12][32] < 128) << 1) |
                         ((p[32][51] < 128) << 2) | ((p[51][32] < 128) << 3);
        assert(marks == arrows[i]);
    }

    /* Shapes follow the physical input, even for an action normally on a face button. */
    unsigned click = mask_hash(&b, 0xe057);
    b.controller[5] = 1u << KEYMAP_B;
    b.controller[0] = 0;
    assert(mask_hash(&b, 0xe041) == click);
    assert(mask_hash(&b, 0xe05f) != click);
    unsigned trigger = mask_hash(&b, 0xe047);
    b.controller[1] = 0;
    b.controller[9] = 1u << KEYMAP_A;
    assert(mask_hash(&b, 0xe040) == trigger);
    b.controller[12] = 0;
    b.controller[9] = 1u << KEYMAP_DLEFT;
    assert(runtime_prompt_draw(&b, 0xe065, *p, 64, 64, sizeof *p));
    assert(!p[32][32] && p[32][48] > 200);  /* RT and right must remain two separate buttons */
    b.controller[9] = 0;
    assert(runtime_prompt_draw(&b, 0xe065, *p, 64, 64, sizeof *p));
    assert(!p[32][32] && p[32][48] > 200 && p[24][16] > 200 && p[32][16] < 128);  /* dash and right */
}

static void playstation_masks(PromptBindings b) {
    uint8_t pixels[64 * 72]; memset(pixels, 0x5a, sizeof pixels);
    assert(runtime_prompt_draw(&b, 0xe041, pixels, 64, 64, 72));
    assert(pixels[32 * 72 + 32] < 128); /* Cross is cut out, not printed as a text X. */
    assert(pixels[32 * 72 + 7] > 200);
    for (int y = 0; y < 64; y++)
        for (int x = 64; x < 72; x++) assert(pixels[y * 72 + x] == 0x5a);
    unsigned cross = mask_hash(&b, 0xe041);
    assert(mask_hash(&b, 0xe040) != cross); /* Circle, square and triangle are distinct. */
    assert(mask_hash(&b, 0xe042) != cross && mask_hash(&b, 0xe043) != cross);
    unsigned shoulder = mask_hash(&b, 0xe044);
    assert(shoulder != mask_hash(&b, 0xe046)); /* Shoulder vs trigger. */
    assert(mask_hash(&b, 0xe056) != mask_hash(&b, 0xe05e)); /* Click vs movement. */
    assert(runtime_prompt_draw(&b, 0xe049, pixels, 64, 64, 72));
    assert(pixels[32 * 72 + 32] > 200); /* Four directions share one D-pad cross. */
    assert(pixels[32 * 72 + 12] < 128 && pixels[12 * 72 + 32] < 128);
    b.controller[0] = 1u << KEYMAP_A;
    b.controller[1] = 1u << KEYMAP_B;
    assert(mask_hash(&b, 0xe040) == cross); /* The icon follows the physical rebind. */
    b.controller[0] = 0;
    b.controller[6] = 1u << KEYMAP_A;
    assert(mask_hash(&b, 0xe040) == shoulder);
}

int main(void) {
    PromptBindings b;
    uint64_t first = runtime_prompt_snapshot(&b);
    assert(b.device == PROMPT_KEYBOARD);
    unsigned keyboard = mask_hash(&b, 0xe040);
    runtime_prompt_note_input(PROMPT_KEYBOARD);
    assert(runtime_prompt_snapshot(&b) == first);
    runtime_prompt_note_input(PROMPT_PLAYSTATION);
    assert(runtime_prompt_snapshot(&b) > first && b.device == PROMPT_PLAYSTATION);
    unsigned ps = mask_hash(&b, 0xe040); assert(ps != keyboard);
    playstation_masks(b);
    runtime_prompt_note_input(PROMPT_XBOX); runtime_prompt_snapshot(&b);
    xbox_masks(b);
    unsigned xbox = mask_hash(&b, 0xe040); assert(xbox != ps && xbox != keyboard);
    runtime_prompt_style_set(PROMPT_KEYBOARD);
    uint64_t fixed = runtime_prompt_snapshot(&b);
    runtime_prompt_note_input(PROMPT_PLAYSTATION);
    assert(runtime_prompt_snapshot(&b) == fixed && b.device == PROMPT_KEYBOARD);
    KeyMap map; keymap_default(&map); map.slot[KEYMAP_A][0] = 3;
    runtime_prompt_keyboard(&map);
    assert(runtime_prompt_snapshot(&b) > fixed);
    assert(mask_hash(&b, 0xe040) != keyboard);
    unsigned char letter[64 * 64];
    assert(runtime_prompt_draw(&b, 0xe040, letter, 64, 64, 64));
    int top = 0, bottom = 0;
    for (unsigned y = 20; y < 26; y++) for (unsigned x = 16; x < 48; x++) {
        top += letter[y * 64 + x] < 128;
        bottom += letter[(y + 18) * 64 + x] < 128;
    }
    assert(top > bottom); /* F's horizontal bars must not be upside down. */
    runtime_prompt_style_set(PROMPT_AUTO); runtime_prompt_snapshot(&b);
    assert(b.device == PROMPT_PLAYSTATION);
    for (unsigned cp = 0xe040; cp <= 0xe068; cp++) {
        PromptIcon icon;
        if (prompt_resolve(&b, cp, &icon)) (void)mask_hash(&b, cp);
    }
    puts("live prompt state and mask cases passed");
}
