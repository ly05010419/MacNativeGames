/* The memory Tears of the Kingdom keeps its loaded resources in (models, collision, actor packs), and how much more a player
   with mods gets on the Mac.

   1.4.3 fixes it in code: main+0xca5a08 loads 0x43400000 (1,076 MiB), and at startup the main heap becomes the application
   pool minus it. The heap table does not reach it (VirtualAddressMemory in HeapDef says 1,076 MiB too, but raising it there
   only moved the main heap: measured 2026-12-26). The Nintendo Switch 2 Edition 1.4.3 (GAME_TOTK2) has the same bottleneck:
   Product.Nin_Ounce_NVN2.HeapDef lists VirtualAddressMemory as 2,076 MiB (0x81c00000) and nninitStartup loads w2 = 0x81c00000
   at main+0xca7138, but its callee main+0xca7218 ignores x2/x3/x5 and reads x4 (main+0xca724c: mov x19, x4), which
   main+0xca7140 still loads as 0x43400000 (1,076 MiB). The game keeps 40 MiB of it free by dropping resources nobody uses;
   when less than 10 MiB is free and nothing is left to drop, it starts a blood moon to clear the world. With mods that add
   much to one place this repeats without end: a city of 165 MiB took the use from 901 to 1,068 MiB and the blood moon came
   back every two minutes.

   With mods on, both numbers grow by the same amount - the constant (game_patches_v143.c / tk2_patches.h) and the application
   pool (app_pool, services.c) - so the main heap stays as it was. Without mods nothing changes.
   Not on iOS, nor in the code the iOS export embeds: a phone has no memory to spare. Not with TOTK_APP_POOL, which replaces
   the whole pool: the main heap would pay for it.
   TOTK_RESOURCE_EXTRA_MB=<n> sets another amount (0: the game's own size), mods or not.
   Nothing of the runtime is used: tests/test_resource_memory.c compiles this header alone. */
#ifndef RESOURCE_MEMORY_H
#define RESOURCE_MEMORY_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

/* RESOURCE_MEMORY_MODS_MB is the number to change for another default. The game fills whatever it gets with resources it has
   already shown, down to 40 MiB free, so the app's memory grows by up to that much in a long session (1,024: the user's choice
   for a 16 GB Mac, 2026-12-26). The most is what the instruction can load: 1,076 + 3,008 MiB stays below 4 GiB. */
enum { RESOURCE_MEMORY_MODS_MB = 1024, RESOURCE_MEMORY_MOST_MB = 3008 };
#define RESOURCE_MEMORY_ORIGINAL 0x52a86802u       /* mov w2, #0x43400000 (Switch 1 1.4.3 main+0xca5a08) */
#define RESOURCE_MEMORY_ORIGINAL_TK2 0x52a86804u   /* mov w4, #0x43400000 (NS2 1.4.3 main+0xca7140) */

/* What is added, in bytes: a multiple of 2 MiB (the heap's granularity). */
static inline uint64_t resource_memory_extra(void) {
#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
    return 0;
#else
    const char *export_ios = getenv("TOTK_EXPORT_IOS"), *pool = getenv("TOTK_APP_POOL");
    const char *asked = getenv("TOTK_RESOURCE_EXTRA_MB"), *mods = getenv("TOTK_ROMFS_MODS");
    char manifest[4200];
    if (export_ios || pool) return 0;
    if (asked && *asked) {
        long mb = strtol(asked, NULL, 10);
        if (mb < 0) mb = 0;
        if (mb > RESOURCE_MEMORY_MOST_MB) mb = RESOURCE_MEMORY_MOST_MB;
        return (uint64_t)(mb & ~1L) << 20;
    }
    if (!mods || !*mods || !strcmp(mods, "0")) return 0;
    if (snprintf(manifest, sizeof manifest, "%s/manifest.tsv", mods) >= (int)sizeof manifest) return 0;
    return access(manifest, R_OK) ? 0 : (uint64_t)RESOURCE_MEMORY_MODS_MB << 20;
#endif
}

/* The instruction with that much more: the constant is a 16-bit number shifted by 16 bits. */
static inline uint32_t resource_memory_instruction_for(uint32_t original, uint64_t extra) {
    return original + ((uint32_t)(extra >> 16) << 5);
}
static inline uint32_t resource_memory_instruction(uint64_t extra) {
    return resource_memory_instruction_for(RESOURCE_MEMORY_ORIGINAL, extra);
}
#endif
