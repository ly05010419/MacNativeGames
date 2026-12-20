#pragma once
#include "runtime.h"
#include <stdatomic.h>

/* Test-profile-only control, executed on the game's frame-end thread after its GPU fence. */
extern _Atomic int runtime_survey_pending;
#if defined(GAME_MVDK)
extern const int32_t runtime_survey_sync[2];
#elif defined(GAME_TOMODACHI)
#else
extern const int32_t runtime_survey_sync[2];
#endif
void runtime_survey_init(Module *main_module);
int runtime_survey_command(const char *line);
void runtime_survey_tick(uint64_t frame);
void runtime_survey_cancel_user(void);
#if defined(GAME_MVDK)
#if defined(GAME_XC3)
/* Set by the 1.4.3 patches in survey sessions: the benchmark camera block (world_survey.c). */
extern uint8_t *runtime_bench_cam;
#endif
#elif defined(GAME_TOMODACHI)
#elif defined(GAME_WONDER)
/* Set by the 1.4.3 patches in survey sessions: the benchmark camera block (world_survey.c). */
extern uint8_t *runtime_bench_cam;
#else
#if defined(GAME_XC3)
/* Set by the 1.4.3 patches in survey sessions: the benchmark camera block (world_survey.c). */
extern uint8_t *runtime_bench_cam;
#endif
#endif
