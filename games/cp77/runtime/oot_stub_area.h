/* Where this runtime puts its own code for Ocarina of Time's main (2026-12-04, user: "做"): the time step, the resolution
   and aspect veneers and the VR hooks all sit at fixed offsets from one start, oot_pad_begin, and must end by oot_pad_end.

   They used to fill the text padding after main's code ([text_end, ro_off): 0x3c461d0-0x3c47000, 3.6 KiB, nearly full
   with the VR hooks). The community's code mods use that same padding as their code cave (OoT Character Select v0.2.2
   writes all 3,296 bytes of it, the co-op mod Squadala too), so a merged code mod and this runtime could not both run. On
   the Mac the runtime's code now goes to the alignment gap the rewriter leaves between the key page and its patch area
   ([key_off + 0x4000, patch_off): 0x4ea4000-0x4eb0000, 48 KiB for update 131072), which nothing else uses: in branch
   range of all of main's text (+-128 MiB: 78.6 MiB from main+0, 19 MiB from text_end), page aligned, zero in the file,
   made read-execute at the seal (runtime/loader.c seal: a gap that holds code). The text padding is left to code mods.

   The iPhone export (TOTK_EXPORT_IOS) and the iPhone itself keep the text padding: the export carries main's text and
   the patch area only (runtime/loader.c export_ios_text), not this gap. A code mod that uses the padding cannot be
   exported for the iPhone yet; the merged ranges' start check (mod_edits_guard.h) stops that export with the address. */
#pragma once
#include "runtime.h"
#include <TargetConditionals.h>
#include <stdint.h>
#include <stdlib.h>

static int oot_pad_in_text(void) {
#if TARGET_OS_IPHONE
    return 1;
#else
    return getenv("TOTK_EXPORT_IOS") != NULL;
#endif
}
static uint64_t oot_pad_begin(const Module *m) {
    return oot_pad_in_text() ? (m->text_end + 15) & ~15ULL : m->key_off + 0x4000;
}
static uint64_t oot_pad_end(const Module *m) {
    if (oot_pad_in_text()) {
        const uint64_t page = (m->text_end + 0x3fff) & ~0x3fffULL;
        return m->ro_off && m->ro_off < page ? m->ro_off : page;
    }
    return m->patch_off > m->key_off + 0x4000 ? m->patch_off : m->key_off + 0x4000;
}
