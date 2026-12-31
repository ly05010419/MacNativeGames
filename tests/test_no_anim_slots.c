/* A model without animation slots (patch_no_anim_slots, games/totk/runtime/game_patches_v143.c): the game's own search by
   name and the reader of the slot it answers with, on a module image that holds the words both rely on, run on this
   Mac's processor. No game file is read.

   argv[1]: shipped (no patch), patched, mismatch-<n> (word n of the site differs) or space (the veneer's bytes are in use):
   the last two must stop the start. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include "game_patches_v143.c"
_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
int vr_link_views(vr_views *out) { (void)out; return 0; }

enum { FILE_SIZE = 0x44f26b4, SEARCH = 0x5bafb0, SITE = 0x5bafc0, NONE = 0x5bb068,
       VENEER = 0x44f4000 - PAD_V143_VR_TOP - PAD_V143_SIZE + PAD_V143_ANIM };
/* The search, up to the first animation file; then its "not found" and its way out (main+0x5bb068 to +0x5bb08c). */
static const uint32_t HEAD[] = {0xa9bc7bfd, 0xa9015ff8, 0xa90257f6, 0xa9034ff4, 0x910003fd, 0x35000681, 0xb980d80a, 0x340004ea};
static const uint32_t TAIL[] = {0x529fffe8, 0x529fffed, 0x14000003, 0x2a1f03ed, 0x0b0e0108, 0xa9434ff4, 0x2a0841a0, 0xa94257f6, 0xa9415ff8, 0xa8c47bfd, 0xd65f03c0};
/* In place of the loop over the files' names: it finds animation 3, as for the battery (w8 the file's first, w14 its number). */
static const uint32_t FOUND[] = {0x2a1f03e8, 0x5280006e, 0x5280000d};   /* mov w8, wzr; mov w14, #3; mov w13, #0 */

static Module m;
static void put_at(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patched";
    unsigned word = 0, failures = 0;
    m.name = "main";
    m.file_size = FILE_SIZE; m.size = ((FILE_SIZE + 0x3fffULL) & ~0x3fffULL) + 0x4000;
    m.text_end = 0x2bb9c00; m.ro_off = 0x2bba000; m.key_off = 0x3c80000; m.patch_off = 0x3c90000;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    for (unsigned i = 0; i < sizeof HEAD / 4; i++) put_at(SEARCH + 4 * i, HEAD[i]);
    for (unsigned i = 0; i < sizeof TAIL / 4; i++) put_at(NONE + 4 * i, TAIL[i]);
    for (unsigned i = 0; i < sizeof FOUND / 4; i++) put_at(SEARCH + sizeof HEAD + 4 * i, FOUND[i]);
    put_at(SEARCH + sizeof HEAD + sizeof FOUND, branch(SEARCH + sizeof HEAD + sizeof FOUND, NONE + 16));   /* to "add w8, w8, w14" */
    /* another type than 0 (cbnz w1, main+0x5bb094): found as well */
    put_at(0x5bb094, branch(0x5bb094, SEARCH + sizeof HEAD));
    if (sscanf(mode, "mismatch-%u", &word) == 1) {
        static const uint64_t at[] = {SITE, SITE + 4, SITE + 8, NONE, NONE + 4};
        if (word >= sizeof at / sizeof *at) return 2;
        put_at(at[word], 0xd503201f);
    }
    if (!strcmp(mode, "space")) m.base[VENEER + 13] = 1;
    if (strcmp(mode, "shipped")) patch_no_anim_slots(&m);
    if (!strcmp(mode, "patched") && word_at(SITE) != branch(SITE, VENEER)) { printf("FAIL: the site is %08x\n", word_at(SITE)); failures++; }
    if (mprotect(m.base, m.size, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    sys_icache_invalidate(m.base + SEARCH, 0x200);
    sys_icache_invalidate(m.base + VENEER, 64);

    unsigned (*search)(void *, unsigned, const char **) = (unsigned (*)(void *, unsigned, const char **))(void *)(m.base + SEARCH);
    static _Alignas(16) uint8_t model[0x200];
    const char *name = "Dm_HighResolutionTex";
    static const uint32_t slots[] = {0, 1, 14}, files[] = {0, 1};
    for (unsigned s = 0; s < 3; s++) for (unsigned f = 0; f < 2; f++) for (unsigned type = 0; type < 6; type++) {
        memcpy(model + 0xa0, &slots[s], 4); memcpy(model + 0xd8, &files[f], 4);
        const unsigned got = search(model, type, &name);
        const int there = (type || files[f]) && (slots[s] || !strcmp(mode, "shipped"));
        const unsigned want = there ? 3u << 16 : 0xffffffffu;
        if (got != want) { printf("FAIL: %u slots, %u files, type %u: %08x, want %08x\n", slots[s], files[f], type, got, want); failures++; }
        if (!slots[s] && got != 0xffffffffu) printf("an answer without a slot\n");   /* what the reader then follows to address 0 */
    }
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
