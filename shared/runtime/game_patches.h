#pragma once
#include "runtime.h"

#if defined(GAME_PSV)
/* the earlier port version-specific game-code patches, applied to the loaded main module after relocation and before its text is sealed.
   Every site is checked against the original instruction word first; a mismatch stops the boot. */
#elif defined(GAME_TMNT)
/* No game-code patches are known to be safe for this TMNT build. */
#else
#if defined(GAME_XCX)
/* XCX version-specific game-code patches, applied to the loaded main module after relocation and before its text is sealed.
   Every site is checked against the original instruction word first; a mismatch stops the boot. */
#else
/* TOTK version-specific game-code patches, applied to the loaded main module after relocation and before its text is sealed.
   Every site is checked against the original instruction word first; a mismatch stops the boot. */
#endif
#endif
void runtime_game_patches(Module *main_module);
