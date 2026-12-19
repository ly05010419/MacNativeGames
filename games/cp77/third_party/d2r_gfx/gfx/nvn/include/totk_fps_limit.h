/* Mac frame-lock choices shared by the panel, saved-setting validation and NVN. */
#pragma once
#include <stddef.h>
/* 45: user 2026-12-02 "添加 45帧 支持" (two refreshes on a 90 Hz display; its own clock on 60 / 100 / 120 Hz) */
static const int totk_fps_limits[] = {0, 30, 40, 45, 60, 72, 90, 120};
#define TOTK_FPS_LIMIT_COUNT (sizeof totk_fps_limits / sizeof *totk_fps_limits)
#ifdef GAME_CP77
#define TOTK_FPS_LIMIT_MIN 10
#define TOTK_FPS_LIMIT_MAX 240
static inline int totk_fps_limit_valid(int fps) {
    return fps == 0 || (fps >= TOTK_FPS_LIMIT_MIN && fps <= TOTK_FPS_LIMIT_MAX);
}
#else
static inline int totk_fps_limit_valid(int fps) {
    for (size_t i = 0; i < TOTK_FPS_LIMIT_COUNT; i++) if (totk_fps_limits[i] == fps) return 1;
    return 0;
}
#endif
