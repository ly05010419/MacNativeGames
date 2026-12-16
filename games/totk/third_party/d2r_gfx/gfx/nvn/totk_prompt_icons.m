/* Renderer-owned copies of the icon font's atlas and the eight HUD button masks.
   CPU game memory, glyph metrics, and non-prompt pixels remain unchanged. The
   replay thread owns Metal objects; the font thread only publishes rectangles. */
#import <Foundation/Foundation.h>
#include <CommonCrypto/CommonDigest.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include "totk_prompt_icons.h"
#include "../tex/nvn_deswizzle.h"
#include "input_prompts.h"   /* the game's own runtime (its build puts runtime/ on the include path): a path relative to
                                 this file named games/totk/runtime only through the symlink, never in a work-folder copy */

/* The game's runtime draws the prompts (games/totk/runtime/input_prompts.m) and its definitions replace these weak ones
   at link time. A game whose runtime has none gets prompts off: the font's glyphs stay the game's. */
__attribute__((weak)) uint64_t runtime_prompt_generation(void) { return 0; }
__attribute__((weak)) uint64_t runtime_prompt_snapshot(PromptBindings *out) { (void)out; return 0; }
__attribute__((weak)) int runtime_prompt_off(void) { return 1; }
__attribute__((weak)) int runtime_prompt_draw(const PromptBindings *b, unsigned cp, uint8_t *px, unsigned w, unsigned h, size_t stride) {
    (void)b; (void)cp; (void)px; (void)w; (void)h; (void)stride; return 0; }

#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#define OOT_PROMPT_LINES 1
enum { MAX_ATLASES = 256, MAX_REGIONS = 32, MAX_TEXTURES = 128 };
#else
#define OOT_PROMPT_LINES 0
enum { MAX_ATLASES = 8, MAX_REGIONS = 512, MAX_TEXTURES = 64 };
#endif
typedef struct {
    const uint8_t *memory;
    unsigned width, height, count;
    size_t stride;
    uint64_t revision;
    TotkPromptRegion regions[MAX_REGIONS];
} PromptAtlas;
static PromptAtlas atlases[MAX_ATLASES];
static _Atomic uintptr_t atlas_memory[MAX_ATLASES];   /* read without the lock: most R8 textures are not an atlas */
static pthread_mutex_t atlas_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t atlas_revision;
static _Atomic int enabled;

static void prompt_lookup_atlas(const tex_t *t, PromptAtlas *out) {
    for (unsigned i = 0; i < MAX_ATLASES; i++) {
        if (atomic_load_explicit(&atlas_memory[i], memory_order_relaxed) != (uintptr_t)t->mem) continue;
        pthread_mutex_lock(&atlas_lock);
        if (atlases[i].memory == t->mem && atlases[i].width == t->d.width && atlases[i].height == t->d.height)
            *out = atlases[i];
        pthread_mutex_unlock(&atlas_lock);
        break;
    }
}

#if OOT_PROMPT_LINES
#include "../tex/nvn_bcdec.h"
#include "oot_prompt_hud.h"
static _Atomic uint64_t lost_uploads;
#endif

void totk_prompt_set_atlas(const uint8_t *memory, unsigned width, unsigned height,
                           size_t stride, const TotkPromptRegion *regions, unsigned count) {
    if (!memory || (count && !regions) || !width || !height || width > 8192 || height > 16384 || stride < width || count > MAX_REGIONS) return;
    atomic_store(&enabled, 1);
    pthread_mutex_lock(&atlas_lock);
    /* Search past holes left by removed pools before reusing a slot. */
    unsigned slot = MAX_ATLASES;
    for (unsigned i = 0; i < MAX_ATLASES; i++) {
        if (atlases[i].memory == memory) { slot = i; break; }
        if (!atlases[i].memory && slot == MAX_ATLASES) slot = i;
    }
    if (slot < MAX_ATLASES) {
        unsigned i = slot;
        PromptAtlas *a = &atlases[i];
        if (OOT_PROMPT_LINES && !count) {
            if (a->memory) {
                memset(a, 0, sizeof *a);
                atomic_store(&atlas_memory[i], 0);
                atomic_fetch_add(&atlas_revision, 1);
            }
            pthread_mutex_unlock(&atlas_lock);
            return;
        }
        /* OoT can replace the words around an unchanged icon in the same page. */
        if (OOT_PROMPT_LINES || a->memory != memory || a->width != width || a->height != height || a->stride != stride ||
            a->count != count || memcmp(a->regions, regions, count * sizeof *regions)) {
            a->memory = memory; a->width = width; a->height = height; a->stride = stride; a->count = count;
            memcpy(a->regions, regions, count * sizeof *regions);
            atomic_store(&atlas_memory[i], (uintptr_t)memory);
            a->revision = atomic_fetch_add(&atlas_revision, 1) + 1;
        }
    }
    pthread_mutex_unlock(&atlas_lock);
}
void totk_prompt_remove_pool(const void *memory, size_t size) {
    uintptr_t begin = (uintptr_t)memory;
    pthread_mutex_lock(&atlas_lock);
    for (unsigned i = 0; i < MAX_ATLASES; i++) {
        uintptr_t address = (uintptr_t)atlases[i].memory;
        if (address >= begin && address - begin < size) {
            memset(&atlases[i], 0, sizeof atlases[i]); atomic_store(&atlas_memory[i], 0); atomic_fetch_add(&atlas_revision, 1);
        }
    }
    pthread_mutex_unlock(&atlas_lock);
}
uint64_t totk_prompt_revision(void) {
    if (!atomic_load(&enabled) || !runtime_prompt_generation) return 0;
    return atomic_load(&atlas_revision) + runtime_prompt_generation();
}

@interface TotkPromptTexture : NSObject
@property(nonatomic) id<MTLTexture> texture;
@property(nonatomic) uintptr_t source;
@property(nonatomic) uint64_t revision, used;
@property(nonatomic) unsigned hud;
@end
@implementation TotkPromptTexture
@end

#if !OOT_PROMPT_LINES
typedef struct { unsigned cp, width, height; unsigned char sha[32]; } HudMask;
static HudMask hud_masks[8];
static unsigned hud_count;
static void load_hud_masks(void) {
    FILE *f = fopen("build/prompt-hud.tsv", "r");
    if (!f) return; /* Older apps can still use the live font prompts. */
    unsigned cp, w, h; char hex[65];
    while (hud_count < 8 && fscanf(f, "%x\t%u\t%u\t%64s", &cp, &w, &h, hex) == 4) {
        if (strlen(hex) != 64 || w > 512 || h > 512 || !w || !h) break;
        PromptBindings b = {.device = PROMPT_KEYBOARD}; PromptIcon icon;
        if (!prompt_resolve(&b, cp, &icon)) break;
        HudMask *mask = &hud_masks[hud_count];
        mask->cp = cp; mask->width = w; mask->height = h;
        int valid = 1;
        for (unsigned i = 0; i < 32; i++) {
            char byte[3] = {hex[2 * i], hex[2 * i + 1], 0}, *end;
            mask->sha[i] = (unsigned char)strtoul(byte, &end, 16); if (*end) valid = 0;
        }
        if (!valid) break;
        hud_count++;
    }
    fclose(f);
}
static unsigned identify_hud(const tex_t *t, const uint8_t *pixels) {
    unsigned char sha[32]; CC_SHA256(pixels, (CC_LONG)(t->d.width * t->d.height), sha);
    for (unsigned i = 0; i < hud_count; i++)
        if (hud_masks[i].width == t->d.width && hud_masks[i].height == t->d.height && !memcmp(sha, hud_masks[i].sha, 32))
            return hud_masks[i].cp;
    return 0;
}

#endif

static uint8_t *(*stage_bytes)(size_t);
static id<MTLTexture> (*stage_upload)(MTLPixelFormat, unsigned, unsigned);
static uint64_t copies_built, copies_ns;
void totk_prompt_set_upload(uint8_t *(*stage)(size_t), id<MTLTexture> (*upload)(MTLPixelFormat, unsigned, unsigned)) {
    stage_bytes = stage; stage_upload = upload;
}
void totk_prompt_stats(uint64_t *copies, uint64_t *nanoseconds) { *copies = copies_built; *nanoseconds = copies_ns; }
void totk_prompt_invalidate(void) {
#if OOT_PROMPT_LINES
    atomic_fetch_add(&lost_uploads, 1);
#endif
    atomic_fetch_add(&atlas_revision, 1);
}

/* The copy with the prompts drawn in, or nil: none of its glyphs is a prompt (remembered by the caller), or with *failed it
   could not be made (tried again at the next lookup). */
static id<MTLTexture> prompt_mask_texture(const tex_t *t, id<MTLTexture> original,
                                           void (*resident)(id<MTLResource>), const PromptAtlas *atlas,
                                           const PromptBindings *b, TotkPromptTexture *entry, int *failed) {
    (void)entry;
    unsigned scale = 1;
#if OOT_PROMPT_LINES
    if (oot_prompt_tab(atlas, b)) scale = 2;
#endif
    size_t width = t->d.width * scale, height = t->d.height * scale;
    /* The copy is built in the renderer's upload staging when it gives one (totk_prompt_set_upload): every byte of it is
       written below. Else in new memory, written into a shared texture with replaceRegion. */
    uint8_t *staged = stage_bytes && stage_upload ? stage_bytes(width * height) : NULL;
    NSMutableData *data = staged ? nil : [NSMutableData dataWithLength:width * height];
    uint8_t *pixels = staged ?: data.mutableBytes;
    int changed = 0;
    if (scale > 1) memset(pixels, 0, width * height);
    else if (atlas->memory && nvn_tex_is_linear(&t->d)) {
        for (size_t y = 0; y < height; y++) memcpy(pixels + y * width, t->mem + y * atlas->stride, width);
    } else if (nvn_deswizzle(&t->d, 0, 0, t->mem, pixels, width)) { if (staged) stage_upload(original.pixelFormat, 0, 0); *failed = 1; return nil; }
    if (atlas->memory) {
        for (unsigned i = 0; i < atlas->count; i++) {
            const TotkPromptRegion *r = &atlas->regions[i];
            if (r->width > atlas->width || r->height > atlas->height ||
                r->x > atlas->width - r->width || r->y > atlas->height - r->height) continue;
            uint8_t *mask = pixels + scale * (r->y * width + r->x);
            if (runtime_prompt_draw(b, r->codepoint, mask, scale * r->width, scale * r->height, width)) {
                /* TotK glyphs are bottom-up. OoT glyphs and HUD masks are top-first. */
                if (!OOT_PROMPT_LINES) for (unsigned y = 0; y < r->height / 2; y++) for (unsigned x = 0; x < r->width; x++) {
                    uint8_t value = mask[y * width + x];
                    mask[y * width + x] = mask[(r->height - 1 - y) * width + x];
                    mask[(r->height - 1 - y) * width + x] = value;
                }
                changed = 1;
            }
        }
    }
#if !OOT_PROMPT_LINES
    else {
        if (entry.source != (uintptr_t)(__bridge void *)original) entry.hud = identify_hud(t, pixels);
        if (entry.hud) changed = runtime_prompt_draw(b, entry.hud, pixels, (unsigned)width, (unsigned)height, width);
    }
#endif
    id<MTLTexture> replacement = nil;
    if (staged) {
        replacement = stage_upload(original.pixelFormat, changed ? (unsigned)width : 0, (unsigned)height);
        if (changed && !replacement) *failed = 1;
    } else if (changed) {
        MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:original.pixelFormat
                                                                                   width:width height:height mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
        replacement = [original.device newTextureWithDescriptor:desc];
        if (!replacement) { *failed = 1; return nil; }
        [replacement replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:pixels bytesPerRow:width];
        resident(replacement);
    }
    return replacement;
}

id<MTLTexture> totk_prompt_texture(const tex_t *t, id<MTLTexture> original,
                                  void (*resident)(id<MTLResource>), void (*retire)(id)) {
    if (!atomic_load(&enabled) || !original || !t->mem || t->d.levels != 1 ||
        !runtime_prompt_snapshot || !runtime_prompt_draw || !runtime_prompt_off || runtime_prompt_off()) return original;
    PromptAtlas atlas = {0};
    unsigned layer = 0;
#if OOT_PROMPT_LINES
    int hud_candidate = oot_prompt_hud_candidate(t);
    if (t->d.format == 0x25) layer = oot_layer_button(t);
#else
    if (t->d.format != NVN_FORMAT_R8) return original;
    int hud_candidate = t->d.width == t->d.height && (t->d.width == 72 || t->d.width == 108);
#endif
    if (t->d.format == NVN_FORMAT_R8) {
#if OOT_PROMPT_LINES
        if (!nvn_tex_is_linear(&t->d) || nvn_tex_linear_stride(&t->d) != t->d.width) return original;
#endif
        prompt_lookup_atlas(t, &atlas);
    }
    if (!atlas.count && !hud_candidate && !layer) return original;
#if !OOT_PROMPT_LINES
    static dispatch_once_t once; dispatch_once(&once, ^{ load_hud_masks(); });
#endif

    /* Only the replay thread enters this function. Each cached replacement is
       retired through the renderer's fence queue, including on eviction. */
    static NSMutableDictionary<NSNumber *, TotkPromptTexture *> *cache;
    static uint64_t tick;
    if (!cache) cache = [NSMutableDictionary dictionary];
    NSNumber *key = @(t->serial);
    TotkPromptTexture *entry = cache[key];
    uint64_t revision = totk_prompt_revision();
#if OOT_PROMPT_LINES
    if (!layer) revision = atlas.revision + runtime_prompt_generation() + atomic_load(&lost_uploads);
#endif
    if (entry) entry.used = ++tick;
    if (entry.source == (uintptr_t)(__bridge void *)original && entry.revision == revision)
        return entry.texture ?: original;

    PromptBindings b; runtime_prompt_snapshot(&b);
    if (OOT_PROMPT_LINES && b.device != PROMPT_XBOX && b.device != PROMPT_PLAYSTATION) return original;
    if (!entry) { entry = [TotkPromptTexture new]; entry.used = ++tick; cache[key] = entry; }
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    id<MTLTexture> replacement = nil;
#if OOT_PROMPT_LINES
    if (layer || hud_candidate) {
        unsigned width = t->d.width, height = t->d.height;
        if (layer) replacement = oot_prompt_layer(original.device, &b, layer, (unsigned)width, (unsigned)height);
        else {
            entry.hud = oot_prompt_hud_id(t);
            if (entry.hud) replacement = oot_prompt_hud(original.device, &b, entry.hud, t);
        }
        if (replacement) resident(replacement);
    } else
#endif
    {
        int failed = 0;
        replacement = prompt_mask_texture(t, original, resident, &atlas, &b, entry, &failed);
        if (failed) return original;
    }
    if (entry.texture) retire(entry.texture);
    entry.texture = replacement; entry.source = (uintptr_t)(__bridge void *)original; entry.revision = revision;
    copies_built++; copies_ns += clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started;
    if (cache.count > MAX_TEXTURES) {
        NSNumber *oldest = nil; uint64_t age = UINT64_MAX;
        for (NSNumber *k in cache) if (cache[k].used < age) { oldest = k; age = cache[k].used; }
        if (oldest && ![oldest isEqual:key]) { if (cache[oldest].texture) retire(cache[oldest].texture); [cache removeObjectForKey:oldest]; }
    }
    return replacement ?: original;
}
