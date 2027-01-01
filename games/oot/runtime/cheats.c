#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
#define CHEATS_RUNTIME_HEADER "../../oot/runtime/runtime.h"
#define CHEATS_GAME_DIR "oot"
#define CHEATS_WORDS_PATH "build/game-data/oot/main.rewritten-words"
#include "../../totk/runtime/cheats.c"
#endif
