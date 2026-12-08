/* probe-gpu-shader-upload: the reproduction of CHANGELOG section 10. Hyrule Warriors: Definitive Edition uploads each
 * shader with nvnCommandBufferCopyBufferToBuffer from a CPU-written staging pool into a pool whose flags are
 * CPU_NO_ACCESS | GPU_CACHED | SHADER_CODE, and calls nvnProgramSetShaders right after; the host's execution of that
 * copy (mtl_sub_copy) logs the write and encodes a Metal blit, so the destination's own memory does not hold the
 * program yet. This probe does exactly that, with a known program in staging, and then reads it the way the draw path
 * reads it before translation -- the program header sph_keeps_memory inspects, every byte, and the shader key -- while
 * the copy is still only a logged write and an encoded blit. Nothing waits for the GPU before those reads.
 *
 * It must pass with the snapshot reader (shader_code_snapshot) and fail without it: TOTK_PROBE_NEGATIVE=1 puts the
 * direct dereference back, which is what the draw path did when a boot handed the translator 512 zero bytes.
 * After the reads it commits and waits, and checks the GPU copy landed as well: the fix adds a reader, not a writer. */
#include <CommonCrypto/CommonDigest.h>
int mtl_probe_shader_upload(void) {
    mtl_init(); int checked = 0;
    enum { SZ = 0x1000, LEN = 0x200, SPH = 0x30 };
    const char *ne = getenv("TOTK_PROBE_NEGATIVE"); g_shader_snap_off = ne && atoi(ne) == 1;

    /* A program whose bytes cannot be mistaken for zeros, and whose header makes sph_keeps_memory answer 1: word 0 of
       the Maxwell program header (code + 0x30) carries DoesGlobalStore in bit 16. Zeros would answer 0. */
    uint8_t *want = malloc(LEN); if (!want) MDIE("shader upload probe program");
    memset(want, 0, LEN);
    uint32_t magic = 0x12345678, sph0 = 1u << 16;
    memcpy(want, &magic, 4); memcpy(want + SPH, &sph0, 4);
    for (uint32_t i = SPH + 4; i < LEN; i++) want[i] = (uint8_t)(i * 31 + 7);

    void *stage = NULL, *dest = NULL;
    if (posix_memalign(&stage, 16384, SZ) || !stage) MDIE("shader upload probe staging memory");
    if (posix_memalign(&dest, 16384, SZ) || !dest) MDIE("shader upload probe shader-code memory");
    memcpy(stage, want, LEN);
    memset(dest, 0, SZ);                 /* the destination before the upload: the game never writes it with the CPU */
    mtl_pool_add(stage, SZ); nvn_dirty_add_range(stage, SZ);
    mtl_pool_add(dest, SZ);  nvn_dirty_add_range(dest, SZ);

    /* A control section like the game's: the length at +0x704, the graphics skip at +0x708, stage 0 at +0x714. */
    uint8_t *control = calloc(1, 0xa28); if (!control) MDIE("shader upload probe control section");
    uint32_t cmagic = 0x98761234, len = LEN, skip = SPH, size = 0xa28, stage_vs = 0;
    memcpy(control, &cmagic, 4); memcpy(control + 0x20, &size, 4); memcpy(control + 0x700, &len, 4);
    memcpy(control + 0x704, &len, 4); memcpy(control + 0x708, &skip, 4); memcpy(control + 0x714, &stage_vs, 4);

    for (int round = 0; round < 4; round++) {
        memset(dest, 0, SZ);
        mtl_sub_begin();
        mtl_sub_copy((uint64_t)(uintptr_t)stage, (uint64_t)(uintptr_t)dest, LEN);   // the game's upload, as #11973 runs it

        /* The draw path's readers, in their order, with the copy still pending. */
        const uint8_t *code = shader_code_snapshot((uint64_t)(uintptr_t)dest, LEN);
        if (!code) MDIE("shader upload probe: no code");
        if (sph_keeps_memory(code, 0) != 1)
            MDIE("shader upload probe round %d: the program header reads as %d, so this reader saw zeros, not the program",
                 round, sph_keeps_memory(code, 0));
        checked++;
        for (uint32_t i = 0; i < LEN; i++) {
            if (code[i] != want[i])
                MDIE("shader upload probe round %d: code byte %u is %u, the program says %u (the upload is still a pending write)",
                     round, i, code[i], want[i]);
            checked++;
        }
        uint8_t got[32], expect[32];
        CC_SHA256_CTX ctx; CC_SHA256_Init(&ctx); CC_SHA256_Update(&ctx, control, ctl_key_len(control));
        CC_SHA256_Update(&ctx, code, LEN); CC_SHA256_Final(got, &ctx);
        CC_SHA256_CTX cx2; CC_SHA256_Init(&cx2); CC_SHA256_Update(&cx2, control, ctl_key_len(control));
        CC_SHA256_Update(&cx2, want, LEN); CC_SHA256_Final(expect, &cx2);
        if (memcmp(got, expect, 32)) MDIE("shader upload probe round %d: the shader key is not the program's", round);
        checked++;

        mtl_sub_commit(); mtl_finish();
        if (memcmp(dest, want, LEN)) MDIE("shader upload probe round %d: the GPU copy did not land", round);
        checked++;
    }

    nvn_dirty_remove_range(stage); nvn_dirty_remove_range(dest);
    mtl_pool_del(stage); mtl_pool_del(dest);
    g_shader_snap_off = 0;
    free(control); free(want); free(stage); free(dest);
    return checked;
}
