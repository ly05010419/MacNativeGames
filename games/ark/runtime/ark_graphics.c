/* ARK: Survival Evolved (v1114112 / 2.0.15): live dynamic UE4 CVar presets and MetalFX spatial upscaling.
   Calls UE4's IConsoleManager::FindConsoleVariable (vtable +0xb0) and IConsoleVariable::Set (vtable +0x88)
   on the UE4 GameThread (from runtime/input.c pad_states, outside inputLock), so every change in the
   settings panel (key 1) takes effect immediately with no restart and persists across launches. */
#include "ark_graphics.h"
#include "runtime.h"
#include "../third_party/d2r_gfx/gfx/nvn/mfx_target.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef GAME_ARK

#define ARK_CONSOLE_MGR_OFF 0x732e800ULL
#define ARK_ECVF_SET_BY_CONSOLE 0x0A000000u

static _Atomic int g_ark_fps      = 60;
static _Atomic int g_ark_quality  = ARK_QUALITY_HIGH;
static _Atomic int g_ark_scale    = 100;
static _Atomic int g_ark_bloom    = 1;
static _Atomic int g_ark_mfx_up   = 0;
static _Atomic uint32_t g_ark_mfx_target = 0;
static _Atomic int g_ark_shadow   = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_view_dist = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_foliage  = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_aa       = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_ao       = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_ssr      = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_aniso    = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_mblur    = 0;
static _Atomic int g_ark_fog      = ARK_FOLLOW_PRESET;
static _Atomic int g_ark_tex_pool = ARK_FOLLOW_PRESET;
static _Atomic uint32_t g_ark_gen = 1;
static _Atomic uint32_t g_ark_applied_gen = 0;
static _Atomic int g_ark_loaded = 0;
static _Atomic int g_ark_reapply_frames = 0;

extern void dm_gfx_set_flag(const char *name, int value) __attribute__((weak_import));

static void ark_mfx_apply(void) {
    if (!dm_gfx_set_flag) return;
    int on = atomic_load(&g_ark_mfx_up);
    uint32_t target = atomic_load(&g_ark_mfx_target);
    if (on) {
        dm_gfx_set_flag("mfx_upscale", 1);
        dm_gfx_set_flag("mfx_output", 1);
        dm_gfx_set_flag("mfx_target", (int)target);
    } else {
        dm_gfx_set_flag("mfx_target", 0);
        dm_gfx_set_flag("mfx_output", 0);
        dm_gfx_set_flag("mfx_upscale", 0);
    }
}

static void ark_save_int(const char *file, int v, const char *what) {
    char buf[32];
    snprintf(buf, sizeof buf, "%d", v);
    runtime_setting_save(file, buf, what);
}

static int ark_read_int(const char *file, int fallback) {
    char word[32] = {0};
    if (!runtime_setting_word(file, word, sizeof word)) return fallback;
    char *end = NULL;
    long v = strtol(word, &end, 10);
    return (end && end != word) ? (int)v : fallback;
}

void ark_graphics_load(void) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_ark_loaded, &expected, 1)) return;
    int fps = ark_read_int("ark-fps.txt", 60);
    if (fps != 0 && fps != 30 && fps != 60 && fps != 90 && fps != 120) fps = 60;
    int q = ark_read_int("ark-quality.txt", ARK_QUALITY_HIGH);
    if (q < 0 || q > ARK_QUALITY_EPIC) q = ARK_QUALITY_HIGH;
    int sc = ark_read_int("ark-scale.txt", 100);
    if (sc != 0 && sc != 75 && sc != 100 && sc != 125 && sc != 150) sc = 100;
    int bl = ark_read_int("ark-bloom.txt", 1) ? 1 : 0;
    int mfx = ark_read_int("ark-mfx-up.txt", 0) ? 1 : 0;
    uint32_t tgt = 0;
    char word[32] = {0};
    if (runtime_setting_word("graphics-mfx-target.txt", word, sizeof word)) {
        unsigned tw = 0, th = 0;
        if (sscanf(word, "%ux%u", &tw, &th) == 2 && tw >= 1920 && th >= 1080) tgt = mfx_target_pack(tw, th);
    }
    atomic_store(&g_ark_fps, fps);
    atomic_store(&g_ark_quality, q);
    atomic_store(&g_ark_scale, sc);
    atomic_store(&g_ark_bloom, bl);
    atomic_store(&g_ark_mfx_up, mfx);
    atomic_store(&g_ark_mfx_target, tgt);
    atomic_store(&g_ark_shadow, ark_read_int("ark-shadow.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_view_dist, ark_read_int("ark-view-dist.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_foliage, ark_read_int("ark-foliage.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_aa, ark_read_int("ark-aa.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_ao, ark_read_int("ark-ao.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_ssr, ark_read_int("ark-ssr.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_aniso, ark_read_int("ark-aniso.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_mblur, ark_read_int("ark-mblur.txt", 0));
    atomic_store(&g_ark_fog, ark_read_int("ark-fog.txt", ARK_FOLLOW_PRESET));
    atomic_store(&g_ark_tex_pool, ark_read_int("ark-tex-pool.txt", ARK_FOLLOW_PRESET));
    atomic_fetch_add(&g_ark_gen, 1);
    ark_mfx_apply();
}

#define ARK_INT_SETTING(fn, var, file, label) \
    int ark_##fn##_get(void) { ark_graphics_load(); return atomic_load(&var); } \
    void ark_##fn##_set(int v) { \
        ark_graphics_load(); atomic_store(&var, v); \
        ark_save_int(file, v, label); atomic_fetch_add(&g_ark_gen, 1); \
    }

ARK_INT_SETTING(shadow, g_ark_shadow, "ark-shadow.txt", "ARK shadow quality")
ARK_INT_SETTING(view_dist, g_ark_view_dist, "ark-view-dist.txt", "ARK view distance")
ARK_INT_SETTING(foliage, g_ark_foliage, "ark-foliage.txt", "ARK foliage density")
ARK_INT_SETTING(aa, g_ark_aa, "ark-aa.txt", "ARK anti-aliasing")
ARK_INT_SETTING(ao, g_ark_ao, "ark-ao.txt", "ARK ambient occlusion")
ARK_INT_SETTING(ssr, g_ark_ssr, "ark-ssr.txt", "ARK screen-space reflections")
ARK_INT_SETTING(aniso, g_ark_aniso, "ark-aniso.txt", "ARK anisotropy")
ARK_INT_SETTING(motion_blur, g_ark_mblur, "ark-mblur.txt", "ARK motion blur")
ARK_INT_SETTING(fog, g_ark_fog, "ark-fog.txt", "ARK fog and light shafts")
ARK_INT_SETTING(tex_pool, g_ark_tex_pool, "ark-tex-pool.txt", "ARK texture pool size")

void ark_graphics_reset_effects(void) {
    ark_graphics_load();
    atomic_store(&g_ark_quality, ARK_QUALITY_HIGH);
    atomic_store(&g_ark_scale, 100);
    atomic_store(&g_ark_bloom, 1);
    atomic_store(&g_ark_shadow, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_view_dist, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_foliage, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_aa, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_ao, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_ssr, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_aniso, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_mblur, 0);
    atomic_store(&g_ark_fog, ARK_FOLLOW_PRESET);
    atomic_store(&g_ark_tex_pool, ARK_FOLLOW_PRESET);
    static const char *const files[] = {
        "ark-quality.txt", "ark-scale.txt", "ark-bloom.txt",
        "ark-shadow.txt", "ark-view-dist.txt", "ark-foliage.txt",
        "ark-aa.txt", "ark-ao.txt", "ark-ssr.txt",
        "ark-aniso.txt", "ark-mblur.txt", "ark-fog.txt", "ark-tex-pool.txt",
    };
    for (unsigned i = 0; i < sizeof files / sizeof *files; i++) runtime_setting_remove(files[i]);
    atomic_fetch_add(&g_ark_gen, 1);
}

int ark_fps_get(void) { ark_graphics_load(); return atomic_load(&g_ark_fps); }
void ark_fps_set(int fps) {
    ark_graphics_load();
    atomic_store(&g_ark_fps, fps);
    ark_save_int("ark-fps.txt", fps, "ARK FPS limit");
    atomic_fetch_add(&g_ark_gen, 1);
}

int ark_quality_get(void) { ark_graphics_load(); return atomic_load(&g_ark_quality); }
void ark_quality_set(int q) {
    ark_graphics_load();
    if (q < 0 || q > ARK_QUALITY_EPIC) q = ARK_QUALITY_HIGH;
    atomic_store(&g_ark_quality, q);
    ark_save_int("ark-quality.txt", q, "ARK graphics quality");
    atomic_fetch_add(&g_ark_gen, 1);
}

int ark_scale_get(void) { ark_graphics_load(); return atomic_load(&g_ark_scale); }
void ark_scale_set(int sc) {
    ark_graphics_load();
    atomic_store(&g_ark_scale, sc);
    ark_save_int("ark-scale.txt", sc, "ARK render scale");
    atomic_fetch_add(&g_ark_gen, 1);
}

int ark_bloom_get(void) { ark_graphics_load(); return atomic_load(&g_ark_bloom); }
void ark_bloom_set(int on) {
    ark_graphics_load();
    on = !!on;
    atomic_store(&g_ark_bloom, on);
    ark_save_int("ark-bloom.txt", on, "ARK reduce bloom");
    atomic_fetch_add(&g_ark_gen, 1);
}

int ark_mfx_up_get(void) { ark_graphics_load(); return atomic_load(&g_ark_mfx_up); }
void ark_mfx_up_set(int on) {
    ark_graphics_load();
    on = !!on;
    atomic_store(&g_ark_mfx_up, on);
    ark_save_int("ark-mfx-up.txt", on, "MetalFX spatial upscale");
    ark_mfx_apply();
}

uint32_t ark_mfx_target_get(void) { ark_graphics_load(); return atomic_load(&g_ark_mfx_target); }
void ark_mfx_target_set(uint32_t packed) {
    ark_graphics_load();
    atomic_store(&g_ark_mfx_target, packed);
    if (packed) {
        unsigned tw = 0, th = 0; mfx_target_unpack(packed, &tw, &th);
        char buf[32]; snprintf(buf, sizeof buf, "%ux%u", tw, th);
        runtime_setting_save("graphics-mfx-target.txt", buf, "MetalFX target");
    } else {
        runtime_setting_save("graphics-mfx-target.txt", "window", "MetalFX target");
    }
    ark_mfx_apply();
}

static void *ark_find_cvar(void *mgr, const char *name) {
    if (!mgr || !name) return NULL;
    uint16_t uname[128];
    size_t i = 0;
    for (; name[i] && i + 1 < 128; i++) uname[i] = (uint16_t)(unsigned char)name[i];
    uname[i] = 0;
    void **mgr_vt = *(void ***)mgr;
    if (!mgr_vt) return NULL;
    typedef void *(*FindFn)(void *, const uint16_t *, int);
    FindFn find_fn = (FindFn)mgr_vt[0xb0 / sizeof(void *)];
    return find_fn ? find_fn(mgr, uname, 0) : NULL;
}

static float ark_get_cvar_float(void *mgr, const char *name) {
    void *cvar = ark_find_cvar(mgr, name);
    if (!cvar) return -9999.f;
    void **cv_vt = *(void ***)cvar;
    typedef float (*GetFloatFn)(void *);
    GetFloatFn get_fn = cv_vt ? (GetFloatFn)cv_vt[0xa0 / sizeof(void *)] : NULL;
    return get_fn ? get_fn(cvar) : -9999.f;
}

static int g_diag_log_apply = 0;

static void ark_set_cvar(void *mgr, const char *name, const char *val) {
    if (!mgr || !name || !val) return;
    uint16_t uval[64];
    size_t i = 0;
    for (; val[i] && i + 1 < 64; i++) uval[i] = (uint16_t)(unsigned char)val[i];
    uval[i] = 0;

    void *cvar = ark_find_cvar(mgr, name);
    if (!cvar) {
        fprintf(stderr, "[ark-gfx] CVar not found: %s\n", name);
        return;
    }

    float before = 0.f;
    if (g_diag_log_apply) {
        void **cv_vt0 = *(void ***)cvar;
        typedef float (*GetFloatFn)(void *);
        GetFloatFn get_fn = cv_vt0 ? (GetFloatFn)cv_vt0[0xa0 / sizeof(void *)] : NULL;
        before = get_fn ? get_fn(cvar) : -9999.f;
    }

    void **cv_vt = *(void ***)cvar;
    if (!cv_vt) return;
    typedef void (*SetFn)(void *, const uint16_t *, uint32_t);
    SetFn set_fn = (SetFn)cv_vt[0x88 / sizeof(void *)];
    if (!set_fn) return;
    set_fn(cvar, uval, ARK_ECVF_SET_BY_CONSOLE);

    if (g_diag_log_apply) {
        typedef float (*GetFloatFn)(void *);
        GetFloatFn get_fn = (GetFloatFn)cv_vt[0xa0 / sizeof(void *)];
        float after = get_fn ? get_fn(cvar) : -9999.f;
        uint32_t flags = *(const uint32_t *)((const uint8_t *)cvar + 0x18);
        uint8_t *base = runtime_module_base("main");
        float gt = -9999.f, rt = -9999.f;
        if (base && *(const uintptr_t *)cvar == (uintptr_t)(base + 0x6771260ULL)) {
            gt = *(const float *)((const uint8_t *)cvar + 0x44);
            rt = *(const float *)((const uint8_t *)cvar + 0x48);
        } else if (base && *(const uintptr_t *)cvar == (uintptr_t)(base + 0x6771190ULL)) {
            gt = (float)*(const int32_t *)((const uint8_t *)cvar + 0x44);
            rt = (float)*(const int32_t *)((const uint8_t *)cvar + 0x48);
        }
        if (before != after || (rt != -9999.f && gt != rt)) {
            fprintf(stderr, "[ark-gfx-apply-chg] %s: %.4f -> %s -> %.4f flags=%#x (gt=%.3f rt=%.3f)\n",
                    name, before, val, after, flags, gt, rt);
        }
    }
}

static int ark_physics_fix_enabled(void) {
    const char *v = getenv("ARK_PHYSICS_FIX");
    return !v || strcmp(v, "0") != 0;
}

/* The Landscape LOD lift (bias 0, LOD0 distribution scales, no interpolation) must stay ON by default: turning it off
   (2026-12-16 morning) brought back the terrain-vs-collision mismatch and the character sinking into the ground — the
   cache fix did not make the stock LOD correct. `ARK_LANDSCAPE_FIX=0` only for an A/B test; default on again. */
static int ark_landscape_fix_enabled(void) {
    const char *v = getenv("ARK_LANDSCAPE_FIX");
    return !v || strcmp(v, "0") != 0;
}

/* The texture streamer's decision task leaves the lowest-priority pool (see ark_apply_all_cvars). `ARK_STREAM_FIX=0` only
   for an A/B test; default on. */
static int ark_stream_fix_enabled(void) {
    const char *v = getenv("ARK_STREAM_FIX");
    return !v || strcmp(v, "0") != 0;
}

static void ark_apply_physics_and_streaming(void *mgr, int q) {
    if (!ark_physics_fix_enabled()) return;
    /* Tighten PhysX penetration recovery & streaming budget. */
    ark_set_cvar(mgr, "p.PenetrationPullbackDistance", "0.25");
    ark_set_cvar(mgr, "p.PenetrationOverlapCheckInflation", "0.2");

    /* Give UE4 WorldComposition & AsyncLoadingThread enough budget on Apple Silicon so
       sublevel Landscape/rock PhysX collision registers before the player walks onto it. */
    ark_set_cvar(mgr, "s.AsyncLoadingTimeLimit", "20.0");
    ark_set_cvar(mgr, "s.PriorityAsyncLoadingExtraTime", "30.0");
    ark_set_cvar(mgr, "s.LevelStreamingActorsUpdateTimeLimit", "15.0");
    ark_set_cvar(mgr, "s.LevelStreamingComponentsRegistrationGranularity", "50");

    if (ark_landscape_fix_enabled()) {
    /* Keep visual landscape mesh aligned with highest-detail PhysX heightfield collision. */
    static int diag = -1;
    if (diag < 0) diag = getenv("ARK_LANDSCAPE_DIAG") != NULL;
    if (diag) {
        fprintf(stderr, "[ark-gfx-land-pre] Bias=%.3f Dist=%.3f LOD0Dist=%.3f LOD0Scr=%.3f StaticDist=%.3f\n",
                ark_get_cvar_float(mgr, "r.LandscapeLODBias"),
                ark_get_cvar_float(mgr, "r.LandscapeLODDistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLOD0DistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLOD0ScreenSizeScale"),
                ark_get_cvar_float(mgr, "r.StaticMeshLODDistanceScale"));
    }
    ark_set_cvar(mgr, "r.LandscapeLODBias", "0");
    if (q == ARK_QUALITY_SWITCH) {
        ark_set_cvar(mgr, "r.LandscapeLOD0DistributionScale", "1.5");
        ark_set_cvar(mgr, "r.LandscapeLODDistributionScale", "1.5");
        ark_set_cvar(mgr, "r.LandscapeDontInterpLod0", "0");
    } else if (q == ARK_QUALITY_MEDIUM) {
        ark_set_cvar(mgr, "r.LandscapeLOD0DistributionScale", "2.0");
        ark_set_cvar(mgr, "r.LandscapeLODDistributionScale", "2.0");
        ark_set_cvar(mgr, "r.LandscapeDontInterpLod0", "1");
    } else {
        ark_set_cvar(mgr, "r.LandscapeLOD0DistributionScale", "3.0");
        ark_set_cvar(mgr, "r.LandscapeLODDistributionScale", "3.0");
        ark_set_cvar(mgr, "r.LandscapeDontInterpLod0", "1");
    }
    const char *scr_env = getenv("ARK_LAND_SCREEN_SCALE");
    if (scr_env && *scr_env) ark_set_cvar(mgr, "r.LandscapeLOD0ScreenSizeScale", scr_env);
    if (diag) {
        fprintf(stderr, "[ark-gfx-land-post] Bias=%.3f Dist=%.3f LOD0Dist=%.3f LOD0Scr=%.3f StaticDist=%.3f\n",
                ark_get_cvar_float(mgr, "r.LandscapeLODBias"),
                ark_get_cvar_float(mgr, "r.LandscapeLODDistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLOD0DistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLOD0ScreenSizeScale"),
                ark_get_cvar_float(mgr, "r.StaticMeshLODDistanceScale"));
    }
    }
}

static void ark_apply_all_cvars(void *mgr) {
    int fps = atomic_load(&g_ark_fps);
    int q   = atomic_load(&g_ark_quality);
    int sc  = atomic_load(&g_ark_scale);
    int bl  = atomic_load(&g_ark_bloom);

    char buf[32];
    snprintf(buf, sizeof buf, "%d", fps);
    ark_set_cvar(mgr, "t.MaxFPS", buf);
    ark_set_cvar(mgr, "r.VSync", fps == 30 ? "1" : "0");
    ark_set_cvar(mgr, "r.DynamicRes.FrameTimeBudget",
                 fps == 30 ? "33.3" : fps == 60 ? "16.6" : fps == 90 ? "11.1" : "8.3");

    if (sc == 0) {
        ark_set_cvar(mgr, "r.DynamicRes.OperationMode", "2");
        ark_set_cvar(mgr, "r.DynamicRes.MaxScreenPercentage", "70");
        ark_set_cvar(mgr, "r.ScreenPercentage", "66.66");
        ark_set_cvar(mgr, "r.Upscale.Quality", "1");
    } else {
        snprintf(buf, sizeof buf, "%d", sc);
        ark_set_cvar(mgr, "r.DynamicRes.OperationMode", "0");
        ark_set_cvar(mgr, "r.ScreenPercentage", buf);
        ark_set_cvar(mgr, "r.Upscale.Quality", "3");
    }

    if (q == ARK_QUALITY_SWITCH) {
        ark_set_cvar(mgr, "sg.AntiAliasingQuality", "2");
        ark_set_cvar(mgr, "sg.ShadowQuality", "1");
        ark_set_cvar(mgr, "sg.PostProcessQuality", "1");
        ark_set_cvar(mgr, "sg.TextureQuality", "1");
        ark_set_cvar(mgr, "sg.EffectsQuality", "1");
        ark_set_cvar(mgr, "sg.FoliageQuality", "1");
        ark_set_cvar(mgr, "sg.ShadingQuality", "1");
        ark_set_cvar(mgr, "sg.ViewDistanceQuality", "3");
        ark_set_cvar(mgr, "r.MaxAnisotropy", "1");
        ark_set_cvar(mgr, "r.Streaming.PoolSize", "700");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "1024");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "1024");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "2");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "0");
        ark_set_cvar(mgr, "r.ViewDistanceScale", "0.5");
        ark_set_cvar(mgr, "foliage.LODDistanceScale", "0.5");
        ark_set_cvar(mgr, "foliage.DensityScale", "0.5");
        ark_set_cvar(mgr, "grass.DensityScale", "0.55");
        ark_set_cvar(mgr, "grass.CullDistanceScale", "0.9");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "1");
        ark_set_cvar(mgr, "r.StaticMeshLODDistanceScale", "2.0");
        ark_set_cvar(mgr, "r.AmbientOcclusionLevels", "1");
        ark_set_cvar(mgr, "r.AmbientOcclusionMaxQuality", "10");
        ark_set_cvar(mgr, "r.SSR.Quality", "0");
    } else if (q == ARK_QUALITY_MEDIUM) {
        ark_set_cvar(mgr, "sg.AntiAliasingQuality", "2");
        ark_set_cvar(mgr, "sg.ShadowQuality", "2");
        ark_set_cvar(mgr, "sg.PostProcessQuality", "2");
        ark_set_cvar(mgr, "sg.TextureQuality", "2");
        ark_set_cvar(mgr, "sg.EffectsQuality", "2");
        ark_set_cvar(mgr, "sg.FoliageQuality", "2");
        ark_set_cvar(mgr, "sg.ShadingQuality", "2");
        ark_set_cvar(mgr, "sg.ViewDistanceQuality", "3");
        ark_set_cvar(mgr, "r.MaxAnisotropy", "8");
        ark_set_cvar(mgr, "r.Streaming.PoolSize", "1536");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "1536");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "1536");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "3");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "r.ViewDistanceScale", "1.0");
        ark_set_cvar(mgr, "foliage.LODDistanceScale", "1.0");
        ark_set_cvar(mgr, "foliage.DensityScale", "0.8");
        ark_set_cvar(mgr, "grass.DensityScale", "0.8");
        ark_set_cvar(mgr, "grass.CullDistanceScale", "1.2");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "1");
        ark_set_cvar(mgr, "r.StaticMeshLODDistanceScale", "1.0");
        ark_set_cvar(mgr, "r.AmbientOcclusionLevels", "2");
        ark_set_cvar(mgr, "r.AmbientOcclusionMaxQuality", "50");
        ark_set_cvar(mgr, "r.SSR.Quality", "1");
    } else if (q == ARK_QUALITY_HIGH) {
        ark_set_cvar(mgr, "sg.AntiAliasingQuality", "3");
        ark_set_cvar(mgr, "sg.ShadowQuality", "3");
        ark_set_cvar(mgr, "sg.PostProcessQuality", "3");
        ark_set_cvar(mgr, "sg.TextureQuality", "3");
        ark_set_cvar(mgr, "sg.EffectsQuality", "3");
        ark_set_cvar(mgr, "sg.FoliageQuality", "3");
        ark_set_cvar(mgr, "sg.ShadingQuality", "3");
        ark_set_cvar(mgr, "sg.ViewDistanceQuality", "3");
        ark_set_cvar(mgr, "r.MaxAnisotropy", "16");
        ark_set_cvar(mgr, "r.Streaming.PoolSize", "2048");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "2048");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "2048");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "4");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "r.ViewDistanceScale", "1.5");
        ark_set_cvar(mgr, "foliage.LODDistanceScale", "1.5");
        ark_set_cvar(mgr, "foliage.DensityScale", "1.0");
        ark_set_cvar(mgr, "grass.DensityScale", "1.0");
        ark_set_cvar(mgr, "grass.CullDistanceScale", "1.5");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "0");
        ark_set_cvar(mgr, "r.StaticMeshLODDistanceScale", "0.75");
        ark_set_cvar(mgr, "r.AmbientOcclusionLevels", "3");
        ark_set_cvar(mgr, "r.AmbientOcclusionMaxQuality", "100");
        ark_set_cvar(mgr, "r.SSR.Quality", "2");
    } else {
        ark_set_cvar(mgr, "sg.AntiAliasingQuality", "3");
        ark_set_cvar(mgr, "sg.ShadowQuality", "3");
        ark_set_cvar(mgr, "sg.PostProcessQuality", "3");
        ark_set_cvar(mgr, "sg.TextureQuality", "3");
        ark_set_cvar(mgr, "sg.EffectsQuality", "3");
        ark_set_cvar(mgr, "sg.FoliageQuality", "3");
        ark_set_cvar(mgr, "sg.ShadingQuality", "3");
        ark_set_cvar(mgr, "sg.ViewDistanceQuality", "3");
        ark_set_cvar(mgr, "r.MaxAnisotropy", "16");
        ark_set_cvar(mgr, "r.Streaming.PoolSize", "3072");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "4096");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "3072");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "4");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "r.ViewDistanceScale", "2.0");
        ark_set_cvar(mgr, "foliage.LODDistanceScale", "2.0");
        ark_set_cvar(mgr, "foliage.DensityScale", "1.0");
        ark_set_cvar(mgr, "grass.DensityScale", "1.2");
        ark_set_cvar(mgr, "grass.CullDistanceScale", "2.0");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "0");
        ark_set_cvar(mgr, "r.StaticMeshLODDistanceScale", "0.5");
        ark_set_cvar(mgr, "r.AmbientOcclusionLevels", "3");
        ark_set_cvar(mgr, "r.AmbientOcclusionMaxQuality", "100");
        ark_set_cvar(mgr, "r.SSR.Quality", "3");
    }

    ark_set_cvar(mgr, "r.BloomQuality", bl ? "1" : "3");
    ark_set_cvar(mgr, "r.LightShaftQuality", bl ? "0" : "1");
    ark_apply_physics_and_streaming(mgr, q);
    if (ark_stream_fix_enabled()) {
    /* The streamer's per-cycle decision task (wanted and budgeted mips, then the load requests) runs on
       GBackgroundPriorityThreadPool, created at TPri_Lowest, and the game thread issues no stream-in until the task
       returns. The host's virtual-core scheduler (three cores, handed by Horizon priority) runs a lowest-priority
       thread only while a better one sleeps: at 30 fps t.MaxFPS makes the game thread release its core every frame,
       at 60 fps it does not, so after the loading flushes no stream-in is decided and the landscape heightmaps stay
       at 7 of 10 mips. The landscape vertex shader reads mip (SectionLOD - SectionLODBias) with SectionLODBias =
       NumMips - NumResidentMips, so the near ground keeps coarse heights: flat facets, the surface drawn below the
       collision heightfield (the character sinking). GThreadPool (TPri_SlightlyBelowNormal) keeps running. */
    ark_set_cvar(mgr, "r.Streaming.UseBackgroundThreadPool", "0");
    }
    ark_set_cvar(mgr, "r.Fog", "1");

    /* Fine-grained per-feature overrides (-1 = follow preset). */
    int sh = atomic_load(&g_ark_shadow);
    if (sh == 0) {
        ark_set_cvar(mgr, "sg.ShadowQuality", "0");
        ark_set_cvar(mgr, "r.ShadowQuality", "0");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "0");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "1");
    } else if (sh == 1) {
        ark_set_cvar(mgr, "sg.ShadowQuality", "1");
        ark_set_cvar(mgr, "r.ShadowQuality", "2");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "1024");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "1024");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "2");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "0");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "1");
    } else if (sh == 2) {
        ark_set_cvar(mgr, "sg.ShadowQuality", "2");
        ark_set_cvar(mgr, "r.ShadowQuality", "3");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "1536");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "1536");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "3");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "1");
    } else if (sh == 3) {
        ark_set_cvar(mgr, "sg.ShadowQuality", "3");
        ark_set_cvar(mgr, "r.ShadowQuality", "4");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "2048");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "2048");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "4");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "0");
    } else if (sh >= 4) {
        ark_set_cvar(mgr, "sg.ShadowQuality", "3");
        ark_set_cvar(mgr, "r.ShadowQuality", "5");
        ark_set_cvar(mgr, "r.Shadow.MaxResolution", "4096");
        ark_set_cvar(mgr, "r.Shadow.MaxCSMResolution", "3072");
        ark_set_cvar(mgr, "r.Shadow.CSM.MaxCascades", "4");
        ark_set_cvar(mgr, "r.AllowLandscapeShadows", "1");
        ark_set_cvar(mgr, "grass.DisableDynamicShadows", "0");
    }

    int vd = atomic_load(&g_ark_view_dist);
    if (vd > 0) {
        snprintf(buf, sizeof buf, "%.2f", vd / 100.0);
        ark_set_cvar(mgr, "r.ViewDistanceScale", buf);
        ark_set_cvar(mgr, "foliage.LODDistanceScale", buf);
        snprintf(buf, sizeof buf, "%.2f", vd >= 200 ? 0.5 : vd >= 150 ? 0.75 : vd >= 100 ? 1.0 : 2.0);
        ark_set_cvar(mgr, "r.StaticMeshLODDistanceScale", buf);
    }

    int fol = atomic_load(&g_ark_foliage);
    if (fol >= 0) {
        snprintf(buf, sizeof buf, "%.2f", fol / 100.0);
        ark_set_cvar(mgr, "foliage.DensityScale", buf);
        ark_set_cvar(mgr, "grass.DensityScale", buf);
        snprintf(buf, sizeof buf, "%.2f", fol == 0 ? 0.0 : fol >= 120 ? 2.0 : fol >= 100 ? 1.5 : 1.0);
        ark_set_cvar(mgr, "grass.CullDistanceScale", buf);
    }

    int aa = atomic_load(&g_ark_aa);
    if (aa >= 0) {
        snprintf(buf, sizeof buf, "%d", aa);
        ark_set_cvar(mgr, "sg.AntiAliasingQuality", buf);
        ark_set_cvar(mgr, "r.PostProcessAAQuality", aa == 0 ? "0" : aa == 1 ? "2" : aa == 2 ? "4" : "6");
    }

    int ao = atomic_load(&g_ark_ao);
    if (ao >= 0) {
        ark_set_cvar(mgr, "r.AmbientOcclusionLevels", ao == 0 ? "0" : ao == 1 ? "2" : "3");
        ark_set_cvar(mgr, "r.AmbientOcclusionMaxQuality", ao == 0 ? "0" : ao == 1 ? "50" : "100");
    }

    int ssr = atomic_load(&g_ark_ssr);
    if (ssr >= 0) {
        snprintf(buf, sizeof buf, "%d", ssr);
        ark_set_cvar(mgr, "r.SSR.Quality", buf);
    }

    int aniso = atomic_load(&g_ark_aniso);
    if (aniso > 0) {
        snprintf(buf, sizeof buf, "%d", aniso);
        ark_set_cvar(mgr, "r.MaxAnisotropy", buf);
    }

    int mb = atomic_load(&g_ark_mblur);
    snprintf(buf, sizeof buf, "%d", mb > 0 ? mb : 0);
    ark_set_cvar(mgr, "r.MotionBlurQuality", buf);

    int fog = atomic_load(&g_ark_fog);
    if (fog == 0) {
        ark_set_cvar(mgr, "r.Fog", "0");
        ark_set_cvar(mgr, "r.LightShaftQuality", "0");
    } else if (fog == 1) {
        ark_set_cvar(mgr, "r.Fog", "1");
        ark_set_cvar(mgr, "r.LightShaftQuality", "0");
    } else if (fog >= 2) {
        ark_set_cvar(mgr, "r.Fog", "1");
        ark_set_cvar(mgr, "r.LightShaftQuality", "1");
    }

    int pool = atomic_load(&g_ark_tex_pool);
    if (pool > 0) {
        snprintf(buf, sizeof buf, "%d", pool);
        ark_set_cvar(mgr, "r.Streaming.PoolSize", buf);
    }

    fprintf(stderr, "[ark-gfx] applied live CVars: fps=%d quality=%d scale=%d%% bloom=%d sh=%d vd=%d fol=%d aa=%d ao=%d ssr=%d aniso=%d mb=%d fog=%d pool=%d mfx_up=%d phys_fix=%d land_fix=%d stream_fix=%d\n",
            fps, q, sc, bl, sh, vd, fol, aa, ao, ssr, aniso, mb, fog, pool, atomic_load(&g_ark_mfx_up), ark_physics_fix_enabled(), ark_landscape_fix_enabled(), ark_stream_fix_enabled());
}

#include <pthread.h>

static void ark_diag_read_static_rt(float *out_gt, float *out_rt, float *out_last) {
    *out_gt = -9999.f; *out_rt = -9999.f; *out_last = -9999.f;
    uint8_t *base = runtime_module_base("main");
    if (!base) return;
    void *cvar = *(void **)(base + 0x6d6fb98ULL);
    if (cvar) {
        const float *sd = *(const float **)((const uint8_t *)cvar + 0x10);
        if (sd) { *out_gt = sd[0]; *out_rt = sd[1]; }
    }
    *out_last = *(const float *)(base + 0x6d82884ULL);
}

/* nn::hid::GetNpadStates (input.c pad_states) is called by both UE4's GameThread (GGameThreadId) and a secondary
   HID/worker thread. UE4's FConsoleVariable::Set only propagates ECVF_RenderThreadSafe ShadowedValue[1] (RT) and
   fires render-thread sinks when GetCurrentThreadId() == GGameThreadId; calling Set off the GameThread writes
   ShadowedValue[0] (GT) only and leaves RT stuck at Switch boot defaults (e.g. r.StaticMeshLODDistanceScale=2.0,
   r.ViewDistanceScale=0.5, shadow/scalability CVars). `ARK_GT_ONLY=0` disables this guard for A/B reproduction. */
static int ark_is_game_thread(uint8_t *base) {
    const char *gt_only = getenv("ARK_GT_ONLY");
    if (gt_only && !strcmp(gt_only, "0")) return 1;
    if (!base) return 0;
    uint32_t gtid = *(const uint32_t *)(base + 0x73642b8ULL);
    if (!gtid) return 0;
    typedef void *(*GetCurThreadFn)(void);
    typedef uint32_t (*GetTidFn)(void *);
    GetCurThreadFn get_cur = *(GetCurThreadFn *)(base + 0x6d7a078ULL);
    GetTidFn get_tid = *(GetTidFn *)(base + 0x6d7a080ULL);
    if (!get_cur || !get_tid) return 1;
    void *cur = get_cur();
    uint32_t ctid = cur ? get_tid(cur) : 0;
    if (ctid != gtid) {
        if (getenv("ARK_LANDSCAPE_DIAG")) {
            static _Atomic int logged_skip = 0;
            if (!atomic_exchange(&logged_skip, 1)) {
                fprintf(stderr, "[ark-gfx-diag] skipped off-GameThread call: cur_tid=%#x GGameThreadId=%#x (pthread=%p)\n",
                        ctid, gtid, (void *)pthread_self());
            }
        }
        return 0;
    }
    return 1;
}

static void ark_diag_check_thread(const char *tag) {
    if (!getenv("ARK_LANDSCAPE_DIAG")) return;
    uint8_t *base = runtime_module_base("main");
    if (base) {
        static uint32_t last_gtid = 0;
        static uint8_t last_tr = 255;
        uint32_t gtid = *(const uint32_t *)(base + 0x73642b8ULL);
        uint8_t tr = *(const uint8_t *)(base + 0x73642c8ULL);
        if (gtid != last_gtid || tr != last_tr) {
            last_gtid = gtid; last_tr = tr;
            fprintf(stderr, "[ark-gfx-diag] %s tid=%p GGameThreadId=%#x GIsThreadedRendering=%u\n",
                    tag, (void *)pthread_self(), gtid, tr);
        }
    }
}

static void ark_keep_fps_and_scale(void *mgr) {
    int fps = atomic_load(&g_ark_fps);
    int sc  = atomic_load(&g_ark_scale);
    char buf[32];
    snprintf(buf, sizeof buf, "%d", fps);
    ark_set_cvar(mgr, "t.MaxFPS", buf);
    ark_set_cvar(mgr, "r.VSync", fps == 30 ? "1" : "0");
    if (sc != 0) {
        snprintf(buf, sizeof buf, "%d", sc);
        ark_set_cvar(mgr, "r.DynamicRes.OperationMode", "0");
        ark_set_cvar(mgr, "r.ScreenPercentage", buf);
    }
    if (ark_physics_fix_enabled()) {
        ark_set_cvar(mgr, "s.AsyncLoadingTimeLimit", "20.0");
        if (ark_landscape_fix_enabled()) {
        ark_set_cvar(mgr, "r.LandscapeLODBias", "0");
        ark_set_cvar(mgr, "r.LandscapeDontInterpLod0", "1");
        const char *scr_env = getenv("ARK_LAND_SCREEN_SCALE");
        if (scr_env && *scr_env) ark_set_cvar(mgr, "r.LandscapeLOD0ScreenSizeScale", scr_env);
        if (getenv("ARK_LANDSCAPE_DIAG")) {
            static int ticks = 0;
            if (ticks++ < 30) {
                fprintf(stderr, "[ark-gfx-land-tick#%d] Bias=%.3f Dist=%.3f LOD0Dist=%.3f LOD0Scr=%.3f DontInterp=%.1f StaticDist=%.3f ViewDist=%.3f\n",
                        ticks,
                        ark_get_cvar_float(mgr, "r.LandscapeLODBias"),
                        ark_get_cvar_float(mgr, "r.LandscapeLODDistributionScale"),
                        ark_get_cvar_float(mgr, "r.LandscapeLOD0DistributionScale"),
                        ark_get_cvar_float(mgr, "r.LandscapeLOD0ScreenSizeScale"),
                        ark_get_cvar_float(mgr, "r.LandscapeDontInterpLod0"),
                        ark_get_cvar_float(mgr, "r.StaticMeshLODDistanceScale"),
                        ark_get_cvar_float(mgr, "r.ViewDistanceScale"));
            }
            /* Whenever one of the landscape LOD or FPS/DynRes inputs changes, say so. */
            static float seen[12]; static int have_seen = 0;
            float sgt, srt, slast;
            ark_diag_read_static_rt(&sgt, &srt, &slast);
            float now[12] = {
                ark_get_cvar_float(mgr, "r.StaticMeshLODDistanceScale"),
                srt,
                slast,
                ark_get_cvar_float(mgr, "r.ViewDistanceScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLODDistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLOD0DistributionScale"),
                ark_get_cvar_float(mgr, "r.LandscapeLODBias"),
                ark_get_cvar_float(mgr, "r.LandscapeDontInterpLod0"),
                ark_get_cvar_float(mgr, "r.DynamicRes.FrameTimeBudget"),
                ark_get_cvar_float(mgr, "r.DynamicRes.OperationMode"),
                ark_get_cvar_float(mgr, "r.ScreenPercentage"),
                ark_get_cvar_float(mgr, "r.VSync"),
            };
            int changed = !have_seen;
            for (int i = 0; i < 12; i++) if (now[i] != seen[i]) changed = 1;
            if (changed) {
                have_seen = 1;
                memcpy(seen, now, sizeof seen);
                uint8_t *base = runtime_module_base("main");
                float cache_vd = base ? *(const float *)(base + 0x7af9484ULL + 0x18) : -1.f;
                float cache_sm = base ? *(const float *)(base + 0x7af9484ULL + 0x24) : -1.f;
                uint8_t cache_init = base ? *(const uint8_t *)(base + 0x7af9484ULL) : 0;
                fprintf(stderr, "[ark-gfx-land-chg] StaticDist=%.3f StaticRT=%.3f LastStatic=%.3f ViewDist=%.3f LODDist=%.3f LOD0Dist=%.3f Bias=%.3f DontInterp=%.1f DynB=%.1f DynM=%.0f Scr=%.1f VSync=%.0f MaxFPS=%.0f Cache=(%u,vd=%.3f,sm=%.3f)\n",
                        now[0], now[1], now[2], now[3], now[4], now[5], now[6], now[7], now[8], now[9], now[10], now[11],
                        ark_get_cvar_float(mgr, "t.MaxFPS"), cache_init, cache_vd, cache_sm);
            }
        }
        }
    }
}

/* Diagnostics only (TOTK_INPUT_FILE "cvar <name> <value>"): queue a single CVar write from the input-file pthread so
   it runs on the UE4 GameThread inside ark_graphics_tick() with proper guest TLS. */
static char g_diag_cvar_name[80];
static char g_diag_cvar_val[64];
static _Atomic int g_diag_cvar_pending = 0;

void ark_diag_cvar_set(const char *name, const char *value) {
    if (!name || !value) return;
    while (atomic_load(&g_diag_cvar_pending) != 0) {
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    snprintf(g_diag_cvar_name, sizeof g_diag_cvar_name, "%s", name);
    snprintf(g_diag_cvar_val, sizeof g_diag_cvar_val, "%s", value);
    atomic_store_explicit(&g_diag_cvar_pending, 1, memory_order_release);
}

static void ark_diag_cvar_flush(void *mgr) {
    if (atomic_load_explicit(&g_diag_cvar_pending, memory_order_acquire) == 0) return;
    float before = ark_get_cvar_float(mgr, g_diag_cvar_name);
    ark_set_cvar(mgr, g_diag_cvar_name, g_diag_cvar_val);
    float sgt, srt, slast;
    ark_diag_read_static_rt(&sgt, &srt, &slast);
    fprintf(stderr, "[ark-gfx-diag] cvar %s: %.4f -> %s -> %.4f (StaticGT=%.3f RT=%.3f Last=%.3f)\n",
            g_diag_cvar_name, before, g_diag_cvar_val, ark_get_cvar_float(mgr, g_diag_cvar_name), sgt, srt, slast);
    atomic_store_explicit(&g_diag_cvar_pending, 0, memory_order_release);
}

void ark_graphics_tick(void) {
    ark_graphics_load();
    uint8_t *base = runtime_module_base("main");
    if (!ark_is_game_thread(base)) return;
    void *mgr = base ? *(void **)(base + ARK_CONSOLE_MGR_OFF) : NULL;
    if (!mgr) return;
    static _Atomic uint32_t poll_cnt = 0;
    uint32_t gen = atomic_load(&g_ark_gen);
    uint32_t done = atomic_load(&g_ark_applied_gen);
    int reapply = atomic_load(&g_ark_reapply_frames);
    uint32_t n = atomic_fetch_add(&poll_cnt, 1);
    if (gen == done) {
        if (reapply > 0 && atomic_fetch_sub(&g_ark_reapply_frames, 1) == 1) {
            atomic_fetch_add(&g_ark_gen, 1);
            return;
        }
        ark_diag_check_thread("poll");
        ark_diag_cvar_flush(mgr);
        /* Every ~120 polls (~2s), guard t.MaxFPS / r.VSync / ScreenPercentage against map-load resets. */
        if ((n % 120u) == 0) ark_keep_fps_and_scale(mgr);
        return;
    }
    ark_diag_check_thread("tick");
    if (done == 0) atomic_store(&g_ark_reapply_frames, 120);
    g_diag_log_apply = getenv("ARK_LANDSCAPE_DIAG") != NULL;
    ark_apply_all_cvars(mgr);
    g_diag_log_apply = 0;
    ark_diag_cvar_flush(mgr);
    atomic_store(&g_ark_applied_gen, gen);
}

#endif /* GAME_ARK */
