/* A model whose materials ask for what is not there (patch_incomplete_model, games/totk/runtime/game_patches_v143.c): the
   game's own words around the two changes, on a module image, run on this Mac's processor. No game file is read.

   argv[1]: shipped (no patch), patched, mismatch-<n> (word n differs) or space (the veneer's bytes are in use): the last two
   must stop the start. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include "game_patches_v143.c"
_Noreturn void runtime_fail(const char *message) { printf("runtime_fail: %s\n", message); exit(3); }
int vr_link_views(vr_views *out) { (void)out; return 0; }

enum { FILE_SIZE = 0x44f26b4, SETUP = 0x1f3184, SITE = 0x1f3188, TEXTURE = 0x2d2bcc, NEXT = 0x2d24e0, LISTED = 0x2d267c,
       VENEER = 0x44f4000 - PAD_V143_VR_TOP - PAD_V143_SIZE + PAD_V143_SHAPE, ENTER_SHAPE = 0x1000, ENTER_TEXTURE = 0x1100 };
static Module m;
static void put_at(uint64_t off, uint32_t w) { memcpy(m.base + off, &w, 4); }
static uint32_t word_at(uint64_t off) { uint32_t w; memcpy(&w, m.base + off, 4); return w; }
static void put_all(uint64_t off, const uint32_t *w, unsigned n) { for (unsigned i = 0; i < n; i++) put_at(off + 4 * i, w[i]); }
#define PUT(off, ...) do { const uint32_t w_[] = {__VA_ARGS__}; put_all(off, w_, sizeof w_ / 4); } while (0)

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "patched";
    const int shipped = !strcmp(mode, "shipped");
    unsigned word = 0, failures = 0;
    m.name = "main";
    m.file_size = FILE_SIZE; m.size = ((FILE_SIZE + 0x3fffULL) & ~0x3fffULL) + 0x4000;
    m.text_end = 0x2bb9c00; m.ro_off = 0x2bba000; m.key_off = 0x3c80000; m.patch_off = 0x3c90000;
    m.base = mmap(NULL, m.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m.base == MAP_FAILED) return 2;
    /* The setup's words after it has made the programs: w8 = how many, stored at +0x4c; then the size of one (+0x18 of the
       frame), which it goes on with. Entered with the shape in x0 and the frame in x1; answers with w8 as it goes on. */
    PUT(ENTER_SHAPE, 0xa9be7bfd, 0xf9000bf3, 0xaa0003f3, 0xaa0103fd);   /* stp x29,x30,[sp,#-32]!; str x19,[sp,#16]; mov x19,x0; mov x29,x1 */
    put_at(ENTER_SHAPE + 16, branch(ENTER_SHAPE + 16, SETUP));
    PUT(SETUP, 0xb9401fa8, 0x39013268, 0xb9401ba8, 0x2a0803e0, 0xf9400bf3, 0xa8c27bfd, 0xd65f03c0);
    /* The setup's own question at a later time, and the draw's. */
    put_at(0x1f315c, 0x3708140a); put_at(0xbb148, 0x37086868);
    /* The sampler loop: a texture that was not found, then the next sampler (x26 one on) or the listing (its number in w20).
       Entered with nothing; answers 1 for "the next one", the number for "listed". */
    PUT(ENTER_TEXTURE, 0xa9bf53fa, 0xaa1f03fa);   /* stp x26, x20, [sp, #-16]!; mov x26, xzr */
    put_at(ENTER_TEXTURE + 8, branch(ENTER_TEXTURE + 8, TEXTURE));
    PUT(TEXTURE, 0x12800014); put_at(TEXTURE + 4, branch(TEXTURE + 4, LISTED));
    PUT(NEXT, 0x9100075a, 0x2a1a03e0, 0xa8c153fa, 0xd65f03c0);     /* add x26, x26, #1; mov w0, w26; ldp; ret */
    PUT(LISTED, 0x2a1403e0, 0xa8c153fa, 0xd65f03c0);               /* mov w0, w20; ldp; ret */
    if (sscanf(mode, "mismatch-%u", &word) == 1) {
        static const uint64_t at[] = {SITE, SITE + 4, 0x1f315c, 0xbb148, TEXTURE, NEXT};
        if (word >= sizeof at / sizeof *at) return 2;
        put_at(at[word], 0xd503201f);
    }
    if (!strcmp(mode, "space")) m.base[VENEER + 13] = 1;
    if (!shipped) patch_incomplete_model(&m);
    if (!shipped && word_at(SITE) != branch(SITE, VENEER)) { printf("FAIL: the site is %08x\n", word_at(SITE)); failures++; }
    if (mprotect(m.base, m.size, PROT_READ | PROT_EXEC)) { perror("mprotect"); return 2; }
    sys_icache_invalidate(m.base, m.size);

    unsigned (*setup)(void *, void *) = (unsigned (*)(void *, void *))(void *)(m.base + ENTER_SHAPE);
    unsigned (*texture)(void) = (unsigned (*)(void))(void *)(m.base + ENTER_TEXTURE);
    static const unsigned counts[] = {0, 1, 5, 23}, before[] = {0x01, 0x05, 0x81};
    for (unsigned c = 0; c < 4; c++) for (unsigned b = 0; b < 3; b++) {
        _Alignas(16) uint8_t shape[0x80]; uint8_t want[0x80]; _Alignas(16) uint32_t frame[8] = {0};
        memset(shape, 0x5a, sizeof shape); shape[0x48] = (uint8_t)before[b];
        memcpy(want, shape, sizeof want); want[0x4c] = (uint8_t)counts[c];
        if (!counts[c]) want[0x48] |= 2;
        frame[7] = counts[c]; frame[6] = 0x18;
        const unsigned on = setup(shape, frame);
        if (!counts[c] && !(shape[0x48] & 2)) { puts("a shape without a program is drawn"); if (shipped) want[0x48] &= (uint8_t)~2; }
        if (on != 0x18 || memcmp(shape, want, sizeof want)) { printf("FAIL: %u programs, flags %02x -> %02x, goes on with %x\n", counts[c], before[b], shape[0x48], on); failures++; }
    }
    const unsigned got = texture();
    if (got == 0xffffffffu) puts("a texture that is not there is listed");
    if (got != (shipped ? 0xffffffffu : 1u)) { printf("FAIL: the texture search answers %x\n", got); failures++; }
    printf("%u failures; %s\n", failures, mode);
    return failures != 0;
}
