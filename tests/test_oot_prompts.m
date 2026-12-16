#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "input_prompts.h"
#include "totk_prompt_icons.h"
#include <assert.h>
#include "gamepad_layout.h"

/* Only the two identity fields read by the production activity hook. */
@interface GCController : NSObject
@property(nonatomic, copy) NSString *productCategory, *vendorName;
@end
@implementation GCController
@end
#include "gamepad_prompts.h"

int runtime_setting_word(const char *n, char *w, size_t s) { (void)n; (void)w; (void)s; return 0; }
void runtime_setting_save(const char *n, const char *w, const char *why) { (void)n; (void)w; (void)why; }
static void resident(id<MTLResource> r) { assert(r); }
static void retire(id object) { assert(object); }
static id<MTLTexture> sample(tex_t *t, id<MTLTexture> original) {
    return totk_prompt_texture(t, original, resident, retire);
}
static PromptDevice active_device(void) {
    PromptBindings b;
    runtime_prompt_snapshot(&b);
    return b.device;
}

static void check_tabs(void) {
    PromptBindings b;
    runtime_prompt_snapshot(&b);
    for (unsigned side = 0; side < 2; side++) {
        uint8_t tab[45*36];
        unsigned w = 44 + side;
        assert(runtime_prompt_draw(&b, 0xe044 + side, tab, w, 36, w));
        /* The cap reaches both ends of the 36-row tab without clipping. */
        assert(tab[2*w+w/2] > 200 && tab[33*w+w/2] > 200);
        assert(tab[0] < 50 && tab[36*w-1] < 50);
    }
}

static void check_tab_texture(id<MTLDevice> device) {
    uint8_t pixels[128 * 38] = {0};
    tex_t tab = {.serial = 12, .mem = pixels,
        .d = {.format = NVN_FORMAT_R8, .flags = 0x44, .width = 128, .height = 38, .stride = 128, .levels = 1}};
    id<MTLTexture> original = [device newTextureWithDescriptor:[MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:128 height:38 mipmapped:NO]];
    for (unsigned side = 0; side < 2; ++side) {
        TotkPromptRegion r = {0xe044 + side, 1, 1, 44 + side, 36};
        totk_prompt_set_atlas(pixels, 128, 38, 128, &r, 1);
        id<MTLTexture> shown = sample(&tab, original);
        if (active_device() == PROMPT_SWITCH || runtime_prompt_off()) {
            double original_vp[] = {0, 0, 1280, 720};
            oot_prompt_tab_viewport(&tab, original_vp);
            assert(shown == original && original_vp[2] == 1280 && original_vp[3] == 720);
            continue;
        }
        assert(shown.width == 256 && shown.height == 76 && sample(&tab, original) == shown);
        double vp[] = {17, 13, 3840, 2160};
        double x = (side ? 970. : 310.) / 1280, y = 28. / 720;
        oot_prompt_tab_viewport(&tab, vp);
        assert(fabs(vp[2] / 3840 - 1.55) < 1e-6 && fabs(vp[3] / 2160 - 1.55) < 1e-6);
        assert(fabs(vp[0] + x*vp[2] - (17 + x*3840)) < 1e-6);
        assert(fabs(vp[1] + y*vp[3] - (13 + y*2160)) < 1e-6);
        uint8_t data[256*76];
        [shown getBytes:data bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,256,76) mipmapLevel:0];
        assert(data[6*256+46] > 220 && data[46] == 0 && data[38*256+100] == 0);
        /* A shoulder embedded in a text line keeps the original geometry. */
        r.x = 30;
        totk_prompt_set_atlas(pixels, 128, 38, 128, &r, 1);
        assert(sample(&tab, original).width == 128);
        double inline_vp[] = {0, 0, 1280, 720};
        oot_prompt_tab_viewport(&tab, inline_vp);
        assert(inline_vp[0] == 0 && inline_vp[1] == 0 && inline_vp[2] == 1280 && inline_vp[3] == 720);
    }
    totk_prompt_set_atlas(pixels, 128, 38, 128, NULL, 0);
    assert(sample(&tab, original) == original);
}

static void check_diagram(void) {
    const unsigned w = 1160, h = 680, gw = 1555, gh = 1511;
    NSMutableData *body = [NSMutableData dataWithLength:w*h*4];
    uint8_t *rgba = body.mutableBytes;
    assert(!runtime_prompt_diagram(PROMPT_SWITCH, OOT_PAD_BODY, rgba, w, h));
    assert(!runtime_prompt_diagram(PROMPT_XBOX, OOT_PAD_BODY, rgba, w/2, h));
    assert(runtime_prompt_diagram(PROMPT_PLAYSTATION, OOT_PAD_BODY, rgba, w, h));
    assert(rgba[3] == 0 && rgba[4*(344*w+449)+3] == 255);
    /* The right stick stays in place. The left moves to the top on Xbox. */
    unsigned stick = rgba[4*(344*w+681)];
    assert(rgba[4*(344*w+449)] == stick && rgba[4*(224*w+354)] != stick);
    assert(runtime_prompt_diagram(PROMPT_XBOX, OOT_PAD_BODY, rgba, w, h));
    assert(rgba[4*(344*w+681)] == stick && rgba[4*(224*w+354)] == stick && rgba[4*(344*w+449)] != stick);
    NSMutableData *guide = [NSMutableData dataWithLength:gw*gh];
    uint8_t *mask = guide.mutableBytes;
    mask[715*gw+522] = mask[715*gw+1100] = 255;
    assert(!runtime_prompt_diagram(PROMPT_XBOX, OOT_PAD_MOVE, mask, gw, gh));
    assert(mask[715*gw+522] == 255);
    assert(runtime_prompt_diagram(PROMPT_PLAYSTATION, OOT_PAD_MOVE, mask, gw, gh));
    assert(mask[715*gw+522] == 0 && mask[850*gw+630] == 255 && mask[715*gw+1100] == 255);
    assert(runtime_prompt_diagram(PROMPT_PLAYSTATION, OOT_PAD_DPAD, mask, gw, gh));
    assert(mask[850*gw+630] == 0 && mask[850*gw+522] == 255 && mask[715*gw+1100] == 255);
    /* A same-sized custom texture must not mark a render target as the
       controls page. This includes short uploads and unrelated UI mods. */
    tex_t image = {.serial = 90, .mem = rgba, .d = {.format = 0x87, .width = w, .height = h, .levels = 1}};
    tex_t page = {.serial = 91, .d = {.format = 0x25, .width = 1706, .height = 906, .levels = 1}};
    assert(!oot_prompt_capture(&image, &page) && !oot_prompt_page(&page));
    image.L.size = 1196032;
    assert(!oot_prompt_capture(&image, &page) && !oot_prompt_page(&page));
}

static void check_xbox_artwork(void) {
    check_tabs();
    PromptBindings b;
    runtime_prompt_snapshot(&b);
    uint8_t faces[4][64*64];
    const unsigned glyphs[] = {0xe041, 0xe040, 0xe043, 0xe042}; /* A, B, X, Y */
    for (unsigned i = 0; i < 4; i++) {
        PromptIcon icon;
        assert(prompt_resolve(&b, glyphs[i], &icon) && icon.input[0] == (int)i);
        assert(runtime_prompt_draw(&b, glyphs[i], faces[i], 64, 64, 64));
        assert(faces[i][4*64 + 32] < 15 && faces[i][8*64 + 32] > 240);
        for (unsigned j = 0; j < i; j++) assert(memcmp(faces[i], faces[j], sizeof faces[i]));
    }
    for (unsigned side = 0; side < 2; side++) {
        uint8_t bumper[49*41], trigger[64*64];
        /* Bumpers fill the wide inventory slot. Only the outer corner curves. */
        assert(runtime_prompt_draw(&b, 0xe044 + side, bumper, 49, 41, 49));
        assert(bumper[20*49 + 3] > 220 && bumper[20*49 + 45] > 220);
        assert(bumper[9*49 + (side ? 43 : 5)] < 15 && bumper[9*49 + (side ? 5 : 43)] > 220);
        /* The LT / RT crowns lean in opposite directions. */
        assert(runtime_prompt_draw(&b, 0xe046 + side, trigger, 64, 64, 64));
        assert(trigger[10*64 + (side ? 43 : 20)] > 220 && trigger[10*64 + (side ? 20 : 43)] < 15);
        assert(trigger[57*64 + 32] > 220);
    }
}

static void check_ps_artwork(void) {
    check_tabs();
    PromptBindings b;
    runtime_prompt_snapshot(&b);
    uint8_t circle[64*64], cross[64*64], label[64*64];
    assert(runtime_prompt_draw(&b, 0xe040, circle, 64, 64, 64));
    assert(runtime_prompt_draw(&b, 0xe041, cross, 64, 64, 64));
    assert(runtime_prompt_label(&b, 0xe041, label, 64));
    /* The cross cuts through the disc. The standalone label uses the
       opposite polarity because the game draws its own background. */
    assert(circle[32*64 + 32] > 240 && cross[32*64 + 32] < 15 && label[32*64 + 32] > 240);
    for (unsigned side = 0; side < 2; side++) {
        uint8_t shoulder[64*64], trigger[64*64];
        assert(runtime_prompt_draw(&b, 0xe044 + side, shoulder, 64, 64, 64));
        assert(runtime_prompt_draw(&b, 0xe046 + side, trigger, 64, 64, 64));
        /* Shoulder keys narrow at the bottom, triggers at the top. */
        assert(shoulder[17*64 + 6] > 220 && shoulder[46*64 + 6] < 15);
        assert(trigger[10*64 + 8] < 15 && trigger[53*64 + 8] > 220);
        assert(shoulder[8*64 + 32] < 15 && trigger[8*64 + 32] > 240);
    }
}

/* Both controllers use premultiplied warm ivory on cached menu layers. */
static void check_ink(id<MTLTexture> layer) {
    uint8_t rgba[42*41*4];
    [layer getBytes:rgba bytesPerRow:42*4 fromRegion:MTLRegionMake2D(0, 0, 42, 41) mipmapLevel:0];
    int solid = 0;
    for (size_t i = 0; i < sizeof rgba; i += 4) {
        assert(rgba[i] == rgba[i+3] && rgba[i] >= rgba[i+1] && rgba[i+1] >= rgba[i+2]);
        if (rgba[i+3] == 255 && rgba[i+1] > rgba[i+2] && rgba[i+2] > 200) solid++;
    }
    assert(solid > 400);
}

int main(void) { @autoreleasepool {
    check_diagram();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return 77;
    uint8_t pixels[128 * 48]; memset(pixels, 27, sizeof pixels);
    tex_t line = {.serial = 1, .mem = pixels,
        .d = {.format = NVN_FORMAT_R8, .flags = 0x44, .width = 128, .height = 48, .stride = 128, .levels = 1}};
    TotkPromptRegion region = {0xe040, 1, 1, 47, 46};
    totk_prompt_set_atlas(pixels, 128, 48, 128, &region, 1);
    id<MTLTexture> original = [device newTextureWithDescriptor:[MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:128 height:48 mipmapped:NO]];
    assert(sample(&line, original) == original);
    GCController *pad = [GCController new], *ps = [GCController new], *sw = [GCController new];
    pad.productCategory = @"Xbox One";
    ps.vendorName = @"DualSense Wireless Controller";
    sw.productCategory = @"Nintendo Switch Pro Controller";
    const float idle[4] = {0}, drift[4] = {.05f}, moved[4] = {.43f};
    gamepad_game_pad_input(pad, 0, idle, GAMEPAD_TYPE_AUTO);
    assert(active_device() == PROMPT_XBOX);
    gamepad_game_pad_input(ps, 0, drift, GAMEPAD_TYPE_AUTO);
    gamepad_game_pad_input(sw, 0, idle, GAMEPAD_TYPE_AUTO);
    assert(active_device() == PROMPT_XBOX);
    gamepad_game_pad_input(pad, 1, idle, GAMEPAD_TYPE_AUTO);
    id<MTLTexture> xbox = sample(&line, original);
    assert(xbox != original && sample(&line, original) == xbox);
    uint8_t result[sizeof pixels], expected[47*46];
    [xbox getBytes:result bytesPerRow:128 fromRegion:MTLRegionMake2D(0, 0, 128, 48) mipmapLevel:0];
    PromptBindings b; runtime_prompt_snapshot(&b);
    assert(runtime_prompt_draw(&b, region.codepoint, expected, 47, 46, 47));
    for (int y = 0; y < 48; y++) for (int x = 0; x < 128; x++) {
        assert(pixels[128*y+x] == 27);
        assert(result[128*y+x] == ((x >= 1 && x <= 47 && y >= 1 && y <= 46) ? expected[47*(y-1)+x-1] : 27));
    }
    /* The game composes the bottom menu button once and reuses it. */
    tex_t layer = {.serial = 2, .mem = pixels, .d = {.format = 0x25, .width = 42, .height = 41, .levels = 1}};
    id<MTLTexture> base = [device newTextureWithDescriptor:[MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:42 height:41 mipmapped:NO]];
    assert(sample(&layer, base) == base);
    assert(oot_prompt_capture(&line, &layer));
    id<MTLTexture> first = sample(&layer, base);
    assert(first != base);
    check_xbox_artwork();
    check_tab_texture(device);
    check_ink(first);
    uint64_t revision = totk_prompt_revision();
    gamepad_game_pad_input(ps, 0, moved, GAMEPAD_TYPE_AUTO);
    gamepad_game_pad_input(pad, 1, idle, GAMEPAD_TYPE_AUTO);
    assert(active_device() == PROMPT_PLAYSTATION);
    assert(totk_prompt_revision() != revision);
    id<MTLTexture> second = sample(&layer, base);
    assert(second != first && second != base);
    check_ps_artwork();
    check_tab_texture(device);
    check_ink(second);
    runtime_prompt_style_set(PROMPT_XBOX);
    gamepad_game_pad_input(sw, 2, idle, GAMEPAD_TYPE_AUTO);
    assert(active_device() == PROMPT_XBOX);
    assert(sample(&layer, base) != base);
    runtime_prompt_style_set(PROMPT_AUTO);
    assert(active_device() == PROMPT_SWITCH);
    check_tab_texture(device);
    assert(sample(&layer, base) == base);
    gamepad_game_pad_input(pad, 4, idle, GAMEPAD_TYPE_AUTO);
    assert(active_device() == PROMPT_XBOX);
    runtime_prompt_style_set(PROMPT_STYLE_OFF);
    check_tab_texture(device);
    assert(sample(&line, original) == original && sample(&layer, base) == base);
    runtime_prompt_style_set(PROMPT_AUTO);
    layer.serial++;
    assert(sample(&layer, base) == base);
    pixels[0] = 76;
    totk_prompt_set_atlas(pixels, 128, 48, 128, &region, 1);
    id<MTLTexture> next = sample(&line, original);
    [next getBytes:result bytesPerRow:128 fromRegion:MTLRegionMake2D(0, 0, 128, 48) mipmapLevel:0];
    assert(result[0] == 76);
    totk_prompt_set_atlas(pixels, 128, 48, 128, NULL, 0);
    assert(sample(&line, original) == original && !oot_prompt_capture(&line, &layer));
    return 0;
} }
