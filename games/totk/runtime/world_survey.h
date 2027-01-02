#pragma once
#include "runtime.h"
#include <TargetConditionals.h>
#include <stdatomic.h>

/* Test-profile-only control, executed on the game's frame-end thread after its GPU fence. */
extern _Atomic int runtime_survey_pending;
extern const int32_t runtime_survey_sync[2];
void runtime_survey_init(Module *main_module);
int runtime_survey_command(const char *line);
void runtime_survey_tick(uint64_t frame);
void runtime_survey_cancel_user(void);
/* VR first person (zeldaVR): the player's position field for the camera hook; 0 until the player is in the scene. */
void runtime_player_init(Module *main_module);
uintptr_t runtime_player_pos_address(void);
/* Set by the 1.4.3 / NS2 patches in survey sessions: the benchmark camera block (world_survey.c). */
extern uint8_t *runtime_bench_cam;
#if defined(GAME_TOTK2) || (defined(GAME_BOTW2) && !TARGET_OS_IPHONE)
/* Static fallback for the frame-end NVNsync* (world_survey.c, hle_nvn.c). */
uintptr_t runtime_survey_sync_address(void);
#endif
