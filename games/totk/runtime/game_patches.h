#pragma once
#include "runtime.h"

/* TOTK version-specific game-code patches, applied to the loaded main module after relocation and before its text is sealed.
   Every site is checked against the original instruction word first; a mismatch stops the boot. */
void runtime_game_patches(Module *main_module);
/* cheats.c (Tears of the Kingdom on a Mac): main before and after runtime_game_patches, then the cheats' thread */
void runtime_cheats_snapshot(Module *main_module);
void runtime_cheats_patched(Module *main_module);
void runtime_cheats_start(void);
