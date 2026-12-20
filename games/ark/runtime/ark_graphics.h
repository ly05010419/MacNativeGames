/* ARK: Survival Evolved (v1114112 / 2.0.15): live dynamic UE4 CVar presets, fine-grained graphics overrides, and MetalFX spatial upscaling. */
#ifndef ARK_GRAPHICS_H
#define ARK_GRAPHICS_H
#include <stdint.h>

enum {
    ARK_QUALITY_SWITCH = 0,
    ARK_QUALITY_MEDIUM = 1,
    ARK_QUALITY_HIGH   = 2,
    ARK_QUALITY_EPIC   = 3,
};

/* Fine-grained override value: -1 means "follow quality preset". */
#define ARK_FOLLOW_PRESET (-1)

void ark_graphics_load(void);
void ark_graphics_tick(void);
void ark_graphics_reset_effects(void);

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

/* Fine-grained live Effects overrides (-1 = follow preset unless noted). */
int ark_shadow_get(void);       /* -1, 0=off, 1=low, 2=med, 3=high, 4=epic */
void ark_shadow_set(int v);

int ark_view_dist_get(void);    /* -1, 50/100/150/200/300 (percent) */
void ark_view_dist_set(int v);

int ark_foliage_get(void);      /* -1, 0=off, 50/80/100/140 (percent) */
void ark_foliage_set(int v);

int ark_aa_get(void);           /* -1, 0=off, 1=low, 2=med, 3=high */
void ark_aa_set(int v);

int ark_ao_get(void);           /* -1, 0=off, 1=med, 2=high */
void ark_ao_set(int v);

int ark_ssr_get(void);          /* -1, 0=off, 1=low, 2=med, 3=high */
void ark_ssr_set(int v);

int ark_aniso_get(void);        /* -1, 1, 4, 8, 16 */
void ark_aniso_set(int v);

int ark_motion_blur_get(void);  /* 0=off (default), 2=low, 4=high */
void ark_motion_blur_set(int v);

int ark_fog_get(void);          /* -1=follow, 0=no fog/shafts, 1=fog only, 2=fog+shafts */
void ark_fog_set(int v);

int ark_tex_pool_get(void);     /* -1, 700/1536/2048/3072/4096 (MB) */
void ark_tex_pool_set(int v);

#endif /* ARK_GRAPHICS_H */
