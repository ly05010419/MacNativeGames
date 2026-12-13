/* Dave base v1.0.0.209. Hash-gated by scripts/prepare_runtime.py.
 * Reference game-address tables are never applied for GAME_DAVE. */
#pragma once
#ifndef GAME_DAVE
#error Build this host with GAME_DAVE, never a reference game profile
#endif
#define TOTK_GAME_VERSION "v1.0.0.209"
#define TOTK_GAME_DIR "base"
#define GAME_DAVE 1
#define GAME_TITLE_ID 0x010097f018538000ULL
#define GAME_NAME "DAVE THE DIVER"
#define GAME_ADDR(x) (x)
#define GAME_ACTOR_NAME 0
#define GAME_ACTOR_POS 0
#define GAME_ACTOR_ROT 0
#define GAME_OUTPUT_CALL_WORD 0u
