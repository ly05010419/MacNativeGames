#if defined(GAME_MVDK)
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
// Legacy mode values kept for the copied backend ABI. Odyssey maps nonzero requests
// to MFX_HALF (60+60 on a 120 Hz screen); the settings panel selects off/on. Guest logic stays 60 Hz.
#else
#if defined(GAME_ACNH)
// TOTK: MetalFX frame interpolation modes, shared by totk_mfx.m (Objective-C) and the pacing in hle_nvn.c (C).
// Animal Crossing: TOTK_MFX and "flag mfx_interp" pick a mode (diagnostics); the settings panel shows interpolation as not
// available, because its scene / depth / camera / UI hooks do not find this game's passes (runtime/settings_panel.h).
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
// Legacy mode values kept for the copied backend ABI. Odyssey maps nonzero requests
// to MFX_HALF (60+60 on a 120 Hz screen); the settings panel selects off/on. Guest logic stays 60 Hz.
#else
// TOTK: MetalFX frame interpolation modes, shared by totk_mfx.m (Objective-C) and the pacing in hle_nvn.c (C).
// Key 2 cycles off -> 30+30 -> half the refresh rate (50+50 at 100 Hz) -> uncapped -> off (user, 2026-10-16 night).
#endif
#endif
#endif
#elif defined(GAME_WONDER)
// TOTK: MetalFX frame interpolation modes, shared by totk_mfx.m (Objective-C) and the pacing in hle_nvn.c (C).
// The settings panel picks off, 30+30, 40+40, 50+50 or uncapped (user 2026-10-25; before: 30+30, half the refresh rate,
// uncapped). 30+30 / 40+40 / 50+50: the game held at that rate (hle_nvn.c game_hold_fps), MetalFX makes the frame between.
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
// Legacy mode values kept for the copied backend ABI. Odyssey maps nonzero requests
// to MFX_HALF (60+60 on a 120 Hz screen); the settings panel selects off/on. Guest logic stays 60 Hz.
#else
#if defined(GAME_ACNH)
// TOTK: MetalFX frame interpolation modes, shared by totk_mfx.m (Objective-C) and the pacing in hle_nvn.c (C).
// Animal Crossing: TOTK_MFX and "flag mfx_interp" pick a mode (diagnostics); the settings panel shows interpolation as not
// available, because its scene / depth / camera / UI hooks do not find this game's passes (runtime/settings_panel.h).
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
// Legacy mode values kept for the copied backend ABI. Odyssey maps nonzero requests
// to MFX_HALF (60+60 on a 120 Hz screen); the settings panel selects off/on. Guest logic stays 60 Hz.
#else
// TOTK: MetalFX frame interpolation modes, shared by totk_mfx.m (Objective-C) and the pacing in hle_nvn.c (C).
// Key 2 cycles off -> 30+30 -> half the refresh rate (50+50 at 100 Hz) -> uncapped -> off (user, 2026-10-16 night).
#endif
#endif
#endif
#endif
#pragma once
#if defined(GAME_MVDK)
enum { MFX_OFF, MFX_30, MFX_HALF, MFX_MAX, MFX_NMODES };
#elif defined(GAME_WONDER)
enum { MFX_OFF, MFX_30, MFX_40, MFX_50, MFX_MAX, MFX_NMODES };
static inline int mfx_hold_fps(int m) { return m == MFX_30 ? 30 : m == MFX_40 ? 40 : m == MFX_50 ? 50 : 0; }   // the game's rate, 0 = not held
#else
enum { MFX_OFF, MFX_30, MFX_HALF, MFX_MAX, MFX_NMODES };
#endif
int mfx_enabled(void);   // the mode of this game frame (0 = off)
#if defined(GAME_MVDK)
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
int mfx_requested(void); // the panel's request, including when a display cannot generate frames

void mfx_set(int mode); // request; applied at the next game-frame boundary
#else
#if defined(GAME_ACNH)
int mfx_requested(void);   // the mode picked (the settings panel), taken over at the next game frame
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
int mfx_requested(void); // the panel's request, including when a display cannot generate frames

void mfx_set(int mode); // request; applied at the next game-frame boundary
#endif
#endif
#endif
#elif defined(GAME_WONDER)
int mfx_requested(void);   // the mode the player picked (the settings panel), taken over at the next game frame
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
int mfx_requested(void); // the panel's request, including when a display cannot generate frames

void mfx_set(int mode); // request; applied at the next game-frame boundary
#else
#if defined(GAME_ACNH)
int mfx_requested(void);   // the mode picked (the settings panel), taken over at the next game frame
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
int mfx_requested(void); // the panel's request, including when a display cannot generate frames

void mfx_set(int mode); // request; applied at the next game-frame boundary
#endif
#endif
#endif
#endif
