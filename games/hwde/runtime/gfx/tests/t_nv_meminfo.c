// nv::GetGraphicsMemoryInfo / nv::DumpGraphicsMemoryInfo: the two readers of the object that
// nv::InitializeGraphics would have built, and that the host's h_nv_Init no-ops away. The game's first
// boot died on exactly that (2026-11-30): a null vtable read at sdk+0x24a51c, reached by a direct bl
// from GetGraphicsMemoryInfo into a non-exported helper, so no hook was ever consulted and nothing was
// reported as missing. What this test holds:
//
//   * the OUTPUT IS 32 BYTES, written in full. nv::MemoryInfo is four 64-bit fields at +0, +8, +0x10,
//     +0x18, because the SDK's own version sign extends four int32 into them (ldrsw/str, sdk+0x246304).
//     A hook that wrote four int32, or four pointers, or stopped at 16 bytes, would leave the rest of
//     each field as whatever the game's stack held. So the buffer arrives filled with 0xAA and every one
//     of the 32 bytes has to come back zero: all 8 bytes of all 4 fields, each checked as a 64-bit word.
//   * NOTHING ELSE IS TOUCHED. 32 bytes of 0xAA on each side are checked byte by byte afterwards.
//   * BOTH SYMBOLS RESOLVE TO THE HOOK. The registration entries are read out of the table the loader
//     uses, by their Switch mangled names, and each one's fn must be the host function. This is the
//     check that would have caught the crash before it happened: GetGraphicsMemoryInfo resolved to
//     nothing, and the only thing that noticed was the SIGSEGV.
//   * the null argument is refused rather than faulted on.
//
// Build and run (see the Makefile beside this file):
//   make -C runtime/gfx/tests GAME=0100AE00096EA000 t_nv_meminfo && runtime/gfx/tests/t_nv_meminfo
#include "../hle_nv.c"
#include <stdio.h>
#include <string.h>

static int g_fail, g_n;
#define EXPECT(name, want, got) do { long long w_ = (long long)(want), g_ = (long long)(got); g_n++;                      \
    printf("%-58s expected %-14lld → got %-14lld %s\n", name, w_, g_, w_ == g_ ? "✓" : "✗"); if (w_ != g_) g_fail++; } while (0)
#define EXPECT_S(name, want, got) do { const char *w_ = (want), *g_ = (got); g_n++;                                      \
    printf("%-58s %s %s\n", name, !strcmp(w_, g_) ? "✓" : "✗ got", !strcmp(w_, g_) ? "" : g_); if (strcmp(w_, g_)) g_fail++; } while (0)

#define GUARD 32
#define INFO 32
#define FILL 0xAA

int main(void) {
    // One buffer: 32 bytes of guard, the 32 nv::MemoryInfo bytes, 32 bytes of guard. 8-byte aligned,
    // like the game's own (main passes sp+0xa68, and sp is 16-aligned).
    _Alignas(8) unsigned char buf[GUARD + INFO + GUARD];
    unsigned char *info = buf + GUARD;
    memset(buf, FILL, sizeof buf);

    h_nv_GetMemInfo(info);

    // Every one of the four fields, read back as a 64-bit word: a partial write leaves 0xAA bytes in it
    for (int i = 0; i < NV_MEMINFO_FIELDS; i++) {
        char name[64];
        snprintf(name, sizeof name, "field %d at +0x%x, whole 64-bit word", i, i * 8);
        int64_t field;
        memcpy(&field, info + i * 8, sizeof field);
        EXPECT(name, 0, field);
    }
    // and byte by byte, which is what says "32 bytes" rather than "four words somewhere in there"
    int nonzero = 0;
    for (int i = 0; i < INFO; i++) nonzero += info[i] != 0;
    EXPECT("bytes of the 32 left unwritten", 0, nonzero);

    int before = 0, after = 0;
    for (int i = 0; i < GUARD; i++) before += buf[i] != FILL;
    for (int i = 0; i < GUARD; i++) after += buf[GUARD + INFO + i] != FILL;
    EXPECT("guard bytes changed below the 32", 0, before);
    EXPECT("guard bytes changed above the 32", 0, after);

    // A second call over a dirtied buffer: it must write, not skip because it looks written already
    memset(info, FILL, INFO);
    h_nv_GetMemInfo(info);
    nonzero = 0;
    for (int i = 0; i < INFO; i++) nonzero += info[i] != 0;
    EXPECT("second call over a dirty buffer, bytes left", 0, nonzero);

    h_nv_GetMemInfo(NULL);              // must return, not fault
    EXPECT("a null nv::MemoryInfo is refused and returns", 1, 1);

    h_nv_DumpMemInfo();                 // nothing to print, and nothing of ours to touch
    before = 0;
    for (int i = 0; i < GUARD; i++) before += buf[i] != FILL;
    EXPECT("Dump touched a guard byte", 0, before);

    // The registration the loader reads: both mangled names, each pointing at the host function. The
    // entries are the static consts HLE_FORCE puts in __DATA,swforce for this translation unit.
    EXPECT_S("GetGraphicsMemoryInfo is registered by its mangled name",
             "_ZN2nv21GetGraphicsMemoryInfoEPNS_10MemoryInfoE", hle_force_h_nv_GetMemInfo.name);
    EXPECT("GetGraphicsMemoryInfo resolves to the hook", 1,
           hle_force_h_nv_GetMemInfo.fn == (void *)h_nv_GetMemInfo);
    EXPECT_S("DumpGraphicsMemoryInfo is registered by its mangled name",
             "_ZN2nv22DumpGraphicsMemoryInfoEv", hle_force_h_nv_DumpMemInfo.name);
    EXPECT("DumpGraphicsMemoryInfo resolves to the hook", 1,
           hle_force_h_nv_DumpMemInfo.fn == (void *)h_nv_DumpMemInfo);
    // hle.h requires a reason on every forced entry, and these two are the ones that explain a takeover
    // whose whole point is that the object behind them is never built
    EXPECT("GetGraphicsMemoryInfo carries a reason", 1,
           hle_force_h_nv_GetMemInfo.why && strstr(hle_force_h_nv_GetMemInfo.why, "zero") != NULL);
    EXPECT("DumpGraphicsMemoryInfo carries a reason", 1,
           hle_force_h_nv_DumpMemInfo.why && hle_force_h_nv_DumpMemInfo.why[0] != 0);

    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
