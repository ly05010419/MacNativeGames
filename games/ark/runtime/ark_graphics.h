/* ARK: Survival Evolved (v1114112 / 2.0.15): live dynamic UE4 CVar presets and MetalFX spatial upscaling. */
#ifndef ARK_GRAPHICS_H
#define ARK_GRAPHICS_H
#include <stdint.h>

enum {
    ARK_QUALITY_SWITCH = 0,
    ARK_QUALITY_MEDIUM = 1,
    ARK_QUALITY_HIGH   = 2,
    ARK_QUALITY_EPIC   = 3,
};

void ark_graphics_load(void);
void ark_graphics_tick(void);

int ark_fps_get(void);
void ark_fps_set(int fps);

int ark_quality_get(void);
void ark_quality_set(int q);

int ark_scale_get(void);
void ark_scale_set(int sc);

int ark_bloom_get(void);
void ark_bloom_set(int on);

int ark_mfx_up_get(void);
void ark_mfx_up_set(int on);

uint32_t ark_mfx_target_get(void);
void ark_mfx_target_set(uint32_t packed);

#endif /* ARK_GRAPHICS_H */
