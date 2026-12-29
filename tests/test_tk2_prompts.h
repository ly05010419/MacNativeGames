/* The button prompts' hook on the NS2 Edition (runtime/prompt_cache.h through tk2_patches.h): the font cache's two flush
   calls, main+0xce8ee0 and main+0xcd9e64, are bl main+0xcd9e80 in the verified main; the hook points both at its 16-byte
   veneer at +1408 in the block (ldr x16, #8; br x16; the wrapped hook's address). Included by test_tk2_patches.c. */
#include "../games/totk/third_party/d2r_gfx/gfx/nvn/totk_prompt_icons.h"
static int prompt_wrapped, auto_attach_wrapped;
void *runtime_hle_wrap_named(void *fn, const char *name) {
    if (!strcmp(name, "TOTK NS2 arrow repeat decision") || !strcmp(name, "TOTK NS2 manual arrow material")) {
        auto_attach_wrapped++;
        return (void *)0x1234567890ULL;
    }
    if (!strcmp(name, "prompt cache update")) { prompt_wrapped++; return (void *)0x1234567890ULL; }
    return fn;
}
void totk_prompt_set_atlas(const uint8_t *memory, unsigned width, unsigned height, size_t stride,
                           const TotkPromptRegion *regions, unsigned count) {
    (void)memory; (void)width; (void)height; (void)stride; (void)regions; (void)count;
}
enum { PROMPT_FLUSH = 0xcd9e80, PROMPT_VENEER = BLOCK + 1408, PROMPT_VENEER_END = BLOCK + 1424 };
static const uint64_t PROMPT_CALLS[2] = {0xce8ee0, 0xcd9e64};
static const uint32_t PROMPT_WORDS[2] = {0x97ffc3e8, 0x94000007};   /* the rewritten main's words (main.patched.bin) */
static void place_prompt_words(void) { for (unsigned i = 0; i < 2; i++) memcpy(m.base + PROMPT_CALLS[i], &PROMPT_WORDS[i], 4); }
static int64_t bl_target(uint64_t off) {
    uint32_t w = word_at(off);
    if ((w & 0xfc000000u) != 0x94000000u) return -1;
    int64_t imm = (int64_t)(w & 0x03ffffffu); if (imm & 0x02000000) imm -= 0x04000000;
    return (int64_t)off + imm * 4;
}
static void check_prompts(void) {
    for (unsigned i = 0; i < 2; i++) {
        CHECK(PROMPT_WORDS[i] == (0x94000000u | (uint32_t)(((int64_t)PROMPT_FLUSH - (int64_t)PROMPT_CALLS[i]) / 4) & 0x03ffffffu),
              "prompt call %u: the verified word is not bl main+%#x", i, PROMPT_FLUSH);
        CHECK(bl_target(PROMPT_CALLS[i]) == (int64_t)PROMPT_VENEER, "prompt call main+%#llx: %#x is not a bl to the veneer",
              (unsigned long long)PROMPT_CALLS[i], word_at(PROMPT_CALLS[i]));
    }
    uint64_t hook; memcpy(&hook, m.base + PROMPT_VENEER + 8, 8);
    CHECK(word_at(PROMPT_VENEER) == 0x58000050u && word_at(PROMPT_VENEER + 4) == 0xd61f0200u && hook == 0x1234567890ULL && prompt_wrapped == 1,
          "prompt veneer: %#x %#x %#llx (wrapped %d)", word_at(PROMPT_VENEER), word_at(PROMPT_VENEER + 4), (unsigned long long)hook, prompt_wrapped);
}
