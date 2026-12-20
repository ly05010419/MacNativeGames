/* OoT 131072 Common layout. Identify the HUD labels, ocarina notes and
   basic controls diagram by a SHA-256 prefix of the packaged blocks.
   No match (including a UI mod) means that the original texture wins. */
#pragma once
/* The two tab labels each occupy one padded glyph on an otherwise empty
   texture. Give only these masks extra resolution for the enlarged quads. */
static int oot_prompt_tab(const PromptAtlas *a, const PromptBindings *b) {
    if (b->device != PROMPT_PLAYSTATION && b->device != PROMPT_XBOX) return 0;
    if (a->count != 1 || a->width != 128 || a->height != 38) return 0;
    const TotkPromptRegion *r = a->regions;
    if (r->x != 1 || r->y != 1 || r->height != 36 ||
        !((r->codepoint == 0xe044 && r->width == 44) ||
          (r->codepoint == 0xe045 && r->width == 45))) return 0;
    PromptIcon icon;
    return prompt_resolve(b, r->codepoint, &icon) && icon.count == 1 &&
           (icon.input[0] == 6 || icon.input[0] == 7);
}

void oot_prompt_tab_viewport(const tex_t *t, double vp[4]) {
    if (t->d.format != NVN_FORMAT_R8 || t->d.width != 128 || t->d.height != 38 || !t->mem ||
        !nvn_tex_is_linear(&t->d) || nvn_tex_linear_stride(&t->d) != 128 || runtime_prompt_off()) return;
    PromptAtlas atlas = {0};
    prompt_lookup_atlas(t, &atlas);
    if (!atlas.count) return;
    PromptBindings b;
    runtime_prompt_snapshot(&b);
    if (!oot_prompt_tab(&atlas, &b)) return;
    /* Tab centres in the 1280 x 720 reference layout. Preserve the
       viewport's existing origin so the zoom follows the UI canvas. */
    const double x = atlas.regions[0].codepoint == 0xe044 ? 310 : 970;
    const double zoom = 1.55;
    vp[0] -= (zoom - 1) * vp[2] * x / 1280;
    vp[1] -= (zoom - 1) * vp[3] * 28 / 720;
    vp[2] *= zoom;
    vp[3] *= zoom;
}

static unsigned oot_prompt_hud_id(const tex_t *t) {
    static const struct { unsigned cp, width; uint8_t digest[16]; } labels[] = {
        {0xe040, 64, {0xbe,0xc3,0xe4,0xd1,0x1e,0xba,0x56,0x44,0xc3,0x45,0x65,0x64,0x1f,0x45,0xcb,0xa9}},  /* KeyTexFontA_00 */
        {0xe041, 64, {0x69,0x47,0x1a,0x19,0x65,0x54,0x4c,0xf8,0x47,0x79,0x55,0x88,0x50,0x0e,0x92,0x99}},  /* KeyTexFontB_00 */
        {0xe042, 64, {0x1b,0x7f,0xc3,0x7a,0xb3,0x63,0xfd,0x41,0x01,0xff,0x6d,0x98,0x95,0x09,0x97,0x44}},  /* KeyTexFontX_00 */
        {0xe043, 64, {0xac,0x1d,0x38,0x0e,0x3e,0xb4,0xed,0x34,0xa6,0x4b,0x73,0x3c,0xfa,0x70,0x99,0x8d}},  /* KeyTexFontY_00 */
        {0xe040, 93, {0x8a,0x30,0xb6,0xb9,0xcf,0x17,0x2c,0xe5,0x8d,0xda,0xcb,0x48,0x2e,0x13,0xa9,0x77}},  /* OcarinaButtonA_00 */
        {0xe041, 93, {0x71,0xec,0x18,0xa4,0xb0,0x22,0x06,0x01,0x88,0xe9,0x9a,0xc6,0x34,0x56,0x8c,0xa3}},  /* OcarinaButtonB_00 */
        {0xe044, 93, {0xb1,0x83,0xd4,0xa7,0xf2,0xed,0x0a,0xc4,0x20,0x2e,0x4f,0x22,0xd3,0x52,0xfe,0xa4}},  /* OcarinaButtonL_00 */
        {0xe045, 93, {0x87,0xb1,0xc2,0x1e,0xf5,0xd5,0x7f,0x0c,0x73,0x79,0x7f,0x8e,0xb4,0x18,0xa0,0x23}},  /* OcarinaButtonR_00 */
        {0xe042, 93, {0x79,0x7b,0x51,0x16,0x74,0x85,0xaa,0xc7,0x0d,0xbf,0xe0,0x46,0x4a,0xc3,0xa4,0xb7}},  /* OcarinaButtonX_00 */
        {0xe043, 93, {0x87,0xa2,0xc1,0x2b,0x2c,0x28,0x69,0x63,0x9f,0xc9,0xba,0xa4,0xd1,0xa0,0xce,0xed}},  /* OcarinaButtonY_00 */
        {OOT_PAD_BODY, 1160, {0xc4,0x02,0x37,0xc8,0xe5,0x74,0x90,0xe8,0x94,0xb3,0xa6,0xb1,0x11,0xb5,0x44,0x2f}}, /* Controller_Pro1 */
        {OOT_PAD_MOVE, 1555, {0x79,0x17,0x5c,0x83,0x88,0x0b,0xe4,0x43,0xa5,0x09,0x49,0x0b,0xab,0xbb,0x38,0x57}}, /* ControllerGuide_Pro_00 */
        {OOT_PAD_DPAD, 1555, {0xa9,0x86,0xd6,0xf3,0x56,0x48,0x62,0x57,0x89,0x55,0xe9,0x7e,0x00,0x5e,0x12,0x58}}, /* ControllerGuide_Pro_03 */
    };
    unsigned n;
    switch (t->d.width) {
        case 64: n = 2048; break;
        case 93: n = 9216; break;
        case 1160: n = 1196032; break;
        case 1555: n = 1204224; break;
        default: return 0;
    }
    if (t->L.size < n) return 0;
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(t->mem, n, digest);
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; i++)
        if (labels[i].width == t->d.width && !memcmp(digest, labels[i].digest, sizeof labels[i].digest))
            return labels[i].cp;
    return 0;
}

/* Match the warm off-white of the menu text. The cached layers use
   premultiplied alpha, the standalone note textures use straight alpha. */
static void oot_prompt_ink(uint8_t *rgba, uint8_t coverage, BOOL premultiplied) {
    unsigned value = premultiplied ? coverage : 255;
    rgba[0] = value;
    rgba[1] = (value * 248 + 127) / 255;
    rgba[2] = (value * 222 + 127) / 255;
    rgba[3] = coverage;
}

/* The HUD supplies its own button background. Ocarina notes need the whole
   button with a transparent surround. Both use the current physical label. */
static id<MTLTexture> oot_prompt_hud(id<MTLDevice> device, const PromptBindings *b, unsigned cp, const tex_t *t) {
    unsigned w = t->d.width, h = t->d.height;
    BOOL color = t->d.format == 0x87;
    if (cp >= OOT_PAD_BODY && b->device != PROMPT_PLAYSTATION) return nil;
    size_t stride = color ? 4*w : w;
    NSMutableData *data = [NSMutableData dataWithLength:stride*h];
    uint8_t *pixels = data.mutableBytes;
    if (cp >= OOT_PAD_BODY) {
        /* Preserve unrelated callouts in a private, linear copy. */
        size_t pitch = ((w+3)/4)*8;
        NSMutableData *blocks = [NSMutableData dataWithLength:pitch*((h+3)/4)];
        if (nvn_deswizzle(&t->d, 0, 0, t->mem, blocks.mutableBytes, pitch) ||
            nvn_bc_decode(t->d.format, blocks.bytes, pitch, w, h, pixels, stride)) return nil;
        if (!runtime_prompt_diagram(b->device, cp, pixels, w, h)) return nil;
    } else if (w == 93) {
        uint8_t mask[93 * 93];
        if (!runtime_prompt_draw(b, cp, mask, w, w, w)) return nil;
        for (unsigned i = 0; i < w*w; i++) oot_prompt_ink(pixels + 4*i, mask[i], NO);
    } else if (!runtime_prompt_label(b, cp, pixels, w)) return nil;
    MTLPixelFormat pf = color ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatR8Unorm;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:pf width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
    id<MTLTexture> texture = [device newTextureWithDescriptor:d];
    [texture replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels bytesPerRow:stride];
    return texture;
}

/* A menu can pre-render one button to a small RGBA layer once and then
   sample that layer every frame. Track its serial, never its address alone.
   The replay thread owns this table. Keep the original draw intact so that
   returning to Switch or turning replacements off is lossless. */
static struct { uint64_t serial; unsigned cp; } oot_layers[256];
static uint64_t oot_page_serial, oot_pad_serial;

int oot_prompt_page(const tex_t *t) {
    return t->serial && t->serial == oot_page_serial && t->d.width == 1706 && t->d.height == 906 &&
           atomic_load(&enabled);
}

static unsigned oot_layer_button(const tex_t *t) {
    if (!t->serial) return 0;
    for (unsigned i = 0; i < 256; i++) if (oot_layers[i].serial == t->serial) return oot_layers[i].cp;
    return 0;
}
int oot_prompt_capture(const tex_t *source, const tex_t *target) {
    if (!target || !target->serial || target->d.format != 0x25) return 0;
    /* The layout bakes the whole parchment once. Keep its original art in
       GPU memory even if the player first opens it with a PS or Xbox pad. */
    if (oot_pad_source(source)) {
        if (target->d.width != 1706 || target->d.height != 906 || !source->mem || source->d.levels != 1) return 0;
        if (!source->serial || oot_pad_serial != source->serial) {
            if (oot_prompt_hud_id(source) != OOT_PAD_BODY) return 0;
            oot_pad_serial = source->serial;
        }
        if (oot_page_serial != target->serial) {
            oot_page_serial = target->serial;
            atomic_fetch_add(&atlas_revision, 1);
        }
        return 1;
    }
    if (!target->d.width || !target->d.height || target->d.width > 128 || target->d.height > 128) return 0;
    unsigned cp = 0;
    pthread_mutex_lock(&atlas_lock);
    for (unsigned i = 0; i < MAX_ATLASES; i++) {
        const PromptAtlas *a = &atlases[i];
        if (a->memory != source->mem || !a->memory || a->count != 1 ||
            a->width != source->d.width || a->height != source->d.height) continue;
        const TotkPromptRegion *r = a->regions;
        /* One padded glyph only. Mixed text remains a line. */
        if (r->x == 1 && r->y == 1 && r->height + 2 == a->height &&
            abs((int)target->d.width - (int)r->width) <= 10 &&
            abs((int)target->d.height - (int)r->height) <= 10) cp = r->codepoint;
        break;
    }
    pthread_mutex_unlock(&atlas_lock);
    static unsigned next;
    unsigned slot = 0;
    while (slot < 256 && oot_layers[slot].serial != target->serial) slot++;
    if (slot == 256) {
        if (!cp) return 0;
        slot = next++ % 256;
        oot_layers[slot].serial = target->serial;
        oot_layers[slot].cp = 0;
    }
    if (oot_layers[slot].cp != cp) {
        oot_layers[slot].cp = cp;
        atomic_fetch_add(&atlas_revision, 1);
    }
    return cp != 0;
}

static id<MTLTexture> oot_prompt_layer(id<MTLDevice> device, const PromptBindings *b, unsigned cp, unsigned w, unsigned h) {
    if (!w || !h || w > 128 || h > 128) return nil;
    NSMutableData *data = [NSMutableData dataWithLength:w*h*4];
    uint8_t *pixels = data.mutableBytes;
    if (!runtime_prompt_draw(b, cp, pixels, w, h, w)) return nil;
    for (unsigned i = w*h; i-- > 0;) oot_prompt_ink(pixels + 4*i, pixels[i], YES);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
    id<MTLTexture> texture = [device newTextureWithDescriptor:d];
    [texture replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels bytesPerRow:4*w];
    return texture;
}
