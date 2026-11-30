// nv:: (the GPU driver glue layer beneath NVN: creates transfer memory, connects to the nvdrv service). NVN has been replaced wholesale with a host null device, so this layer has nothing to do.
// The allocator callbacks are recorded in the host global g_nv_alloc; the graphics layer takes them from here later when it needs to allocate memory with the game's allocator.
#include "../host/hle.h"

typedef void *(*nv_alloc_fn)(unsigned long size, unsigned long align, void *user);
typedef void (*nv_free_fn)(void *p, void *user);
typedef void *(*nv_realloc_fn)(void *p, unsigned long size, void *user);
struct nv_allocator { nv_alloc_fn alloc; nv_free_fn free; nv_realloc_fn realloc; void *user; };
struct nv_allocator g_nv_alloc, g_nv_devtools_alloc;

#define WHY "NVN has been replaced wholesale with a host null device, so the driver glue layer has nothing to do"
HLE_FORCE("_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", WHY "; allocator recorded in g_nv_alloc",
          void, h_nv_SetAlloc, nv_alloc_fn a, nv_free_fn f, nv_realloc_fn r, void *u) { g_nv_alloc = (struct nv_allocator){a, f, r, u}; }
HLE_FORCE("_ZN2nv28SetGraphicsDevtoolsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", WHY "; allocator recorded in g_nv_devtools_alloc",
          void, h_nv_SetDevAlloc, nv_alloc_fn a, nv_free_fn f, nv_realloc_fn r, void *u) { g_nv_devtools_alloc = (struct nv_allocator){a, f, r, u}; }
HLE_FORCE("_ZN2nv18InitializeGraphicsEPvm", WHY, void, h_nv_Init, void *mem, unsigned long size) { (void)mem; (void)size; }
HLE_FORCE("_ZN2nv16FinalizeGraphicsEv", WHY, void, h_nv_Fin, void) {}
// The two READERS of the object nv::InitializeGraphics would have built. They are the reason this game's
// first boot died (2026-11-30): h_nv_Init above is a no-op, so sdk+0x9ec680 stays zero, and these two
// are the only callers left that load its vtable and call slot 0x50 -- GetGraphicsMemoryInfo through a
// non-exported helper at sdk+0x24a500 (hence SIGSEGV on a null read, with nothing reported as missing,
// since no hook was consulted), and DumpGraphicsMemoryInfo through sdk+0x24a590, four bytes later in
// main. Taking over only the first one moves the crash to the second.
//
// nv::MemoryInfo is 32 bytes: the SDK's own version fills a 16-byte scratch with four int32 and sign
// extends each into a 64-bit field at +0, +8, +0x10, +0x18. ALL FOUR ARE SET TO ZERO, and that is a
// statement, not a placeholder: this build has no NV driver to ask (NVN is a host null device), so the
// honest answer is "no figures", not plausible ones derived from the host's heap. The game's own use is
// what makes that safe -- main's function at 0x2abb40 passes the buffer, never stores its address and
// never reads it back, so the numbers reach nothing. If a consumer ever appears, note that each field is
// sign extended from an int32 by the SDK's own code, so whatever is reported has to fit in an int32.
#define NV_MEMINFO_FIELDS 4
HLE_FORCE("_ZN2nv21GetGraphicsMemoryInfoEPNS_10MemoryInfoE",
          WHY "; there is no driver to ask for figures, so all four fields are reported as zero rather "
              "than invented, and the game reads none of them back",
          void, h_nv_GetMemInfo, void *out) {
    if (!out) return;                       // the SDK's own version would fault; refusing is not worse
    int64_t *field = (int64_t *)out;
    for (int i = 0; i < NV_MEMINFO_FIELDS; i++) field[i] = 0;
}
HLE_FORCE("_ZN2nv22DumpGraphicsMemoryInfoEv",
          WHY "; it only logs the same figures through the same null singleton, so there is nothing to "
              "print and nothing to read",
          void, h_nv_DumpMemInfo, void) {}
