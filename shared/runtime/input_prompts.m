/* Live prompt state and platform text drawing. All device selection and binding
   resolution lives in prompt_bindings.h and can be tested without a window/GPU. */
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include "input_prompts.h"
#include "runtime.h"
#include <pthread.h>
#include <string.h>
#include <stdatomic.h>

static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static PromptBindings bindings;
#ifdef GAME_OOT
static PromptDevice active = PROMPT_SWITCH;   // preserve original prompts until a controller is used
#else
static PromptDevice active = PROMPT_KEYBOARD;
#endif
static int style;
static _Atomic int off;
static _Atomic uint64_t generation = 1;
static const char *const style_names[PROMPT_STYLE_OFF + 1] = {"auto", "keyboard", "xbox", "playstation", "switch", "off"};

static void initialize(void) {
    keymap_default(&bindings.keyboard);
    uint8_t modes[CONTROLLER_BUTTONS];
    controller_map_default(bindings.controller, modes);
    char word[32];
    if (runtime_setting_word("prompt-icons.txt", word, sizeof word)) {
        word[strcspn(word, "\r\n")] = 0;
        for (int i = 0; i <= PROMPT_STYLE_OFF; i++)
            if (!strcmp(word, style_names[i])) { style = i; atomic_store(&off, i == PROMPT_STYLE_OFF); break; }
    }
}

void runtime_prompt_keyboard(const KeyMap *map) {
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    if (memcmp(&bindings.keyboard, map, sizeof *map)) { bindings.keyboard = *map; generation++; }
    pthread_mutex_unlock(&lock);
}
void runtime_prompt_controller(const uint16_t *map) {
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    if (memcmp(bindings.controller, map, sizeof bindings.controller)) {
        memcpy(bindings.controller, map, sizeof bindings.controller); generation++;
    }
    pthread_mutex_unlock(&lock);
}
void runtime_prompt_mouse_mode(int enabled) {
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    if (bindings.mouse_enabled != !!enabled) { bindings.mouse_enabled = !!enabled; generation++; }
    pthread_mutex_unlock(&lock);
}
void runtime_prompt_note_input(PromptDevice device) {
    if (device <= PROMPT_AUTO || device >= PROMPT_DEVICE_COUNT) return;
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    if (active != device) { active = device; if (!style) generation++; }
    pthread_mutex_unlock(&lock);
}
int runtime_prompt_style(void) {
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock); int value = style; pthread_mutex_unlock(&lock);
    return value;
}
int runtime_prompt_style_set(int value) {
    if (value < 0 || value > PROMPT_STYLE_OFF) return runtime_prompt_style();
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    if (style != value) { style = value; atomic_store(&off, value == PROMPT_STYLE_OFF); generation++; }
    pthread_mutex_unlock(&lock);
    runtime_setting_save("prompt-icons.txt", style_names[value], "prompt icons");
    return value;
}
int runtime_prompt_off(void) { pthread_once(&once, initialize); return atomic_load_explicit(&off, memory_order_relaxed); }
uint64_t runtime_prompt_snapshot(PromptBindings *out) {
    pthread_once(&once, initialize);
    pthread_mutex_lock(&lock);
    *out = bindings; out->device = style ? (PromptDevice)style : active;
    uint64_t value = generation;
    pthread_mutex_unlock(&lock);
    return value;
}

uint64_t runtime_prompt_generation(void) { return atomic_load(&generation); }

static NSString *key_label(int input) {
    switch (input) {
        case -1: return @"—";
        case 49: return @"␣";
        case 56: case 60: return @"⇧";
        case 59: case 62: return @"⌃";
        case 58: case 61: return @"⌥";
        case 36: return @"↵";
        case 53: return @"Esc";
        case 48: return @"⇥";
        case 51: return @"⌫";
        case 123: return @"←"; case 124: return @"→";
        case 125: return @"↓"; case 126: return @"↑";
        case 128: return @"LMB"; case 129: return @"RMB";
        case 130: return @"MMB"; case 131: return @"M4"; case 132: return @"M5";
        default: {
            const char *label = keymap_input_label(input);
            if (!label) return @"—";
            NSString *s = @(label);
            if ([s hasPrefix:@"Keypad "]) s = [@"K" stringByAppendingString:[s substringFromIndex:7]];
            return s;
        }
    }
}
static NSString *pad_label(PromptDevice device, int input) {
    static NSString *const xbox[] = {@"A", @"B", @"X", @"Y", @"L", @"R", @"LB", @"RB", @"LT", @"RT", @"≡", @"▣", @"←", @"↑", @"→", @"↓", @"Pad"};
    static NSString *const ps[] = {@"×", @"○", @"□", @"△", @"L3", @"R3", @"L1", @"R1", @"L2", @"R2", @"≡", @"▣", @"←", @"↑", @"→", @"↓", @"Pad"};
    static NSString *const sw[] = {@"B", @"A", @"Y", @"X", @"L", @"R", @"L", @"R", @"ZL", @"ZR", @"+", @"−", @"←", @"↑", @"→", @"↓", @"Pad"};
    if (input < 0 || input >= 17) return @"—";
    return device == PROMPT_PLAYSTATION ? ps[input] : device == PROMPT_SWITCH ? sw[input] : xbox[input];
}
static void fill_rounded(CGContextRef ctx, CGRect box, CGFloat radius) {
    CGPathRef path = CGPathCreateWithRoundedRect(box, radius, radius, NULL);
    CGContextAddPath(ctx, path); CGContextFillPath(ctx); CGPathRelease(path);
}

static void draw_label_color(CGContextRef ctx, CGRect box, NSString *label, CGColorRef color) {
    CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica-Bold"), box.size.height * .58, NULL);
    NSDictionary *attrs = @{(__bridge id)kCTFontAttributeName: (__bridge id)font,
                            (__bridge id)kCTForegroundColorAttributeName: (__bridge id)color};
    CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)[[NSAttributedString alloc] initWithString:label attributes:attrs]);
    CGRect ink = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
    CGFloat scale = ink.size.width > 0 && ink.size.height > 0 ?
        fmin(box.size.width * .8 / ink.size.width, box.size.height * .62 / ink.size.height) : 1;
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, CGRectGetMidX(box) - (ink.origin.x + ink.size.width / 2) * scale,
                          CGRectGetMidY(box) - (ink.origin.y + ink.size.height / 2) * scale);
    CGContextScaleCTM(ctx, scale, scale); CGContextSetTextPosition(ctx, 0, 0); CTLineDraw(line, ctx);
    CGContextRestoreGState(ctx); CFRelease(line); CFRelease(font);
}

static void draw_label(CGContextRef ctx, CGRect box, NSString *label) {
    draw_label_color(ctx, box, label, CGColorGetConstantColor(kCGColorBlack));
}

#include "playstation_prompt_style.h"
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
#include "oot_controller_diagram.h"

/* Standalone face-button labels: the game already supplies the button background. */
int runtime_prompt_label(const PromptBindings *b, unsigned cp, uint8_t *pixels, unsigned width) {
    PromptIcon icon;
    if (!pixels || !width || !prompt_resolve(b, cp, &icon) || icon.count != 1) return 0;
    @autoreleasepool {
        CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
        CGContextRef ctx = CGBitmapContextCreate(pixels, width, width, 8, width, gray, (CGBitmapInfo)kCGImageAlphaNone);
        CGColorSpaceRelease(gray);
        if (!ctx) return 0;
        memset(pixels, 0, (size_t)width * width);
        CGRect cell = CGRectMake(0, 0, width, width);
        int input = icon.input[0];
        if (icon.device == PROMPT_PLAYSTATION && input >= 0 && input < 4)
            oot_face_mark(ctx, CGRectInset(cell, width * .09, width * .09), input, 1);
        else
            draw_label_color(ctx, CGRectInset(cell, width * .15, width * .15),
                             pad_label(icon.device, input), CGColorGetConstantColor(kCGColorWhite));
        CGContextRelease(ctx);
    }
    return 1;
}
#endif

/* Physical indices from controller_map.h, after prompt_resolve has applied any remapping. */
enum { XBOX_LS = 4, XBOX_RS, XBOX_LB, XBOX_RB, XBOX_LT, XBOX_RT, XBOX_MENU, XBOX_VIEW,
       XBOX_LEFT, XBOX_UP, XBOX_RIGHT, XBOX_DOWN };

/* A direction pair (or all four directions) shares one cross. A mixed binding
   still needs one cell per button, including the dash for an unbound action. */
static unsigned xbox_directions(const int *inputs, unsigned count) {
    unsigned mask = 0;
    for (unsigned i = 0; i < count; i++) {
        if (inputs[i] < XBOX_LEFT || inputs[i] > XBOX_DOWN) return 0;
        unsigned bit = 1u << (inputs[i] - XBOX_LEFT);
        if (mask & bit) return 0;
        mask |= bit;
    }
    return mask;
}

static void draw_arrows(CGContextRef ctx, unsigned mask, CGFloat tip, CGFloat base, CGFloat halfWidth) {
    CGContextTranslateCTM(ctx, 50, 50);
    const CGPoint arrow[] = {{-tip, 0}, {-base, halfWidth}, {-base, -halfWidth}};
    for (unsigned i = 0; i < 4; i++) {
        if (mask & (1u << i)) {
            CGContextAddLines(ctx, arrow, 3);
            CGContextFillPath(ctx);
        }
        CGContextRotateCTM(ctx, -M_PI_2);   /* left, up, right, down in Core Graphics coordinates */
    }
}

static void draw_xbox_shoulder(CGContextRef ctx, int input) {
    BOOL trigger = input == XBOX_LT || input == XBOX_RT;
    BOOL right = input == XBOX_RB || input == XBOX_RT;
    CGContextSaveGState(ctx);
    if (right) {
        CGContextTranslateCTM(ctx, 100, 0);
        CGContextScaleCTM(ctx, -1, 1);
    }
    if (trigger) {
        /* Tall crown tapering into the inner edge, with room below for LT / RT. */
        CGContextMoveToPoint(ctx, 4, 12);
        CGContextAddLineToPoint(ctx, 6, 62);
        CGContextAddCurveToPoint(ctx, 7, 87, 19, 100, 39, 100);
        CGContextAddCurveToPoint(ctx, 65, 100, 72, 83, 80, 59);
        CGContextAddLineToPoint(ctx, 96, 14);
        CGContextAddQuadCurveToPoint(ctx, 100, 0, 85, 0);
        CGContextAddLineToPoint(ctx, 15, 0);
        CGContextAddQuadCurveToPoint(ctx, 4, 0, 4, 12);
    } else {
        /* Low bumper with a curved outer shoulder and a short, upright inner end. */
        CGContextMoveToPoint(ctx, 0, 31);
        CGContextAddCurveToPoint(ctx, 0, 67, 19, 82, 57, 82);
        CGContextAddLineToPoint(ctx, 90, 82);
        CGContextAddQuadCurveToPoint(ctx, 100, 82, 100, 72);
        CGContextAddLineToPoint(ctx, 100, 28);
        CGContextAddQuadCurveToPoint(ctx, 100, 18, 90, 18);
        CGContextAddLineToPoint(ctx, 12, 18);
        CGContextAddQuadCurveToPoint(ctx, 0, 18, 0, 31);
    }
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);   /* mirror only the silhouette, never the label */
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
    /* Keep the letters clear of the tapered inside edge and lift them off the base. */
    CGRect label = trigger ? CGRectMake(4, 7, 77, 66) : CGRectMake(8, 18, 89, 62);
#else
    CGRect label = trigger ? CGRectMake(6, 4, 78, 60) : CGRectMake(6, 18, 92, 60);
#endif
    if (right) label.origin.x = 100 - CGRectGetMaxX(label);
    draw_label(ctx, label, pad_label(PROMPT_XBOX, input));
}

static void draw_xbox_stick(CGContextRef ctx, NSString *label, unsigned directions) {
    if (!directions) {  /* A down arrow points into the thumbstick for a click. */
        const CGPoint press[] = {{30, 99}, {70, 99}, {50, 78}};
        CGContextAddLines(ctx, press, 3);
        CGContextFillPath(ctx);
        fill_rounded(ctx, CGRectMake(21, 1, 58, 43), 14);
        fill_rounded(ctx, CGRectMake(1, 22, 98, 49), 22);
        draw_label(ctx, CGRectMake(19, 5, 62, 65), label);
        return;
    }
    /* Free movement has a rim. Axis prompts leave that space for arrowheads. */
    if (directions == PROMPT_ALL) {
        CGContextSetGrayStrokeColor(ctx, 1, 1);
        CGContextSetLineWidth(ctx, 7);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(3.5, 3.5, 93, 93));
    }
    CGFloat inset = directions == PROMPT_ALL ? 13 : 17;
    CGRect cap = CGRectInset(CGRectMake(0, 0, 100, 100), inset, inset);
    CGContextFillEllipseInRect(ctx, cap);
    draw_label(ctx, cap, label);
    if (directions != PROMPT_ALL) draw_arrows(ctx, directions, 50, 36, 17);
}

/* Use a square design space even for a non-square font slot. All marks are
   cut out of a single-channel mask, so they inherit the game's text color. */
static void draw_xbox(CGContextRef ctx, CGRect cell, PromptDevice device, int input, unsigned directions, unsigned stick) {
    CGFloat size = fmin(cell.size.width, cell.size.height);
    if (size <= 0) return;
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
    /* Match the visual weight of OoT's other controller prompts. Bumpers
       occupy only the middle 64% of the square, so use the full wide slot. */
    if (input == XBOX_LB || input == XBOX_RB) size = fmin(cell.size.width, 1.3 * size);
    else if (input == XBOX_LT || input == XBOX_RT) size *= .93;
    else if (!directions && input != XBOX_LS && input != XBOX_RS) size *= .90;
#endif
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, CGRectGetMidX(cell) - size / 2, CGRectGetMidY(cell) - size / 2);
    CGContextScaleCTM(ctx, size / 100, size / 100);
    CGContextSetGrayFillColor(ctx, 1, 1);
    if (directions) {
        fill_rounded(ctx, CGRectMake(0, 30, 100, 40), 6);
        fill_rounded(ctx, CGRectMake(30, 0, 40, 100), 6);
        CGContextSetGrayFillColor(ctx, 0, 1);
        draw_arrows(ctx, directions, 45, 24, 14);
    } else if (input >= XBOX_LB && input <= XBOX_RT) {
        draw_xbox_shoulder(ctx, input);
    } else if (input == XBOX_LS || input == XBOX_RS) {
        draw_xbox_stick(ctx, pad_label(device, input), stick);
    } else {
        CGContextFillEllipseInRect(ctx, CGRectMake(0, 0, 100, 100));
        CGContextSetGrayFillColor(ctx, 0, 1);
        if (input == XBOX_MENU) {
            for (int y = 29; y <= 63; y += 17) fill_rounded(ctx, CGRectMake(22, y, 56, 8), 3);
        } else if (input == XBOX_VIEW) {
            CGContextSetGrayStrokeColor(ctx, 0, 1);
            CGContextSetLineWidth(ctx, 7);
            CGContextStrokeRect(ctx, CGRectMake(22, 43, 37, 31));
            CGRect front = CGRectMake(41, 26, 37, 31);
            CGContextSetGrayFillColor(ctx, 1, 1);
            CGContextFillRect(ctx, front);
            CGContextStrokeRect(ctx, front);
        } else {
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
            draw_label(ctx, CGRectMake(7, 7, 86, 86), pad_label(PROMPT_XBOX, input));
#else
            draw_label(ctx, CGRectMake(3, 3, 94, 94), pad_label(PROMPT_XBOX, input));
#endif
        }
    }
    CGContextRestoreGState(ctx);
}

int runtime_prompt_draw(const PromptBindings *b, unsigned cp, uint8_t *pixels,
                        unsigned width, unsigned height, size_t stride) {
    PromptIcon icon;
    if (!pixels || !width || !height || stride < width || !prompt_resolve(b, cp, &icon)) return 0;
    @autoreleasepool {
        CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
        CGContextRef ctx = CGBitmapContextCreate(pixels, width, height, 8, stride, gray, (CGBitmapInfo)kCGImageAlphaNone);
        CGColorSpaceRelease(gray);
        if (!ctx) return 0;
        CGContextSetGrayFillColor(ctx, 0, 1); CGContextFillRect(ctx, CGRectMake(0, 0, width, height));
        CGFloat margin = fmax(1, fmin(width, height) * .04);
#if defined(GAME_OOT) && !TARGET_OS_IPHONE
        /* The single-glyph tab masks also render at 2x for the enlarged quad. */
        if ((icon.device == PROMPT_XBOX || icon.device == PROMPT_PLAYSTATION) &&
            (cp == 0xe044 || cp == 0xe045) &&
            ((height == 36 && (width == 44 || width == 45)) || (height == 72 && (width == 88 || width == 90))) &&
            (icon.input[0] == XBOX_LB || icon.input[0] == XBOX_RB)) {
            margin = height / 72.;
            CGContextTranslateCTM(ctx, 0, height * -.12);
            CGContextScaleCTM(ctx, 1, 1.24);
        }
#endif
        CGRect box = CGRectInset(CGRectMake(0, 0, width, height), margin, margin);
        unsigned directions = (icon.device == PROMPT_XBOX || icon.device == PROMPT_PLAYSTATION) ?
            xbox_directions(icon.input, icon.count) : 0;
        unsigned count = directions ? 1 : icon.count;
        for (unsigned i = 0; i < count; i++) {
            CGRect cell = box;
            if (count == 2) { cell.size.width = box.size.width * .47; cell.origin.x += i * box.size.width * .53; }
            if (count == 4) {
                CGFloat w = box.size.width / 3, h = box.size.height / 2;
                cell = CGRectMake(box.origin.x + (i ? i - 1 : 1) * w,
                                  box.origin.y + (i ? 0 : h), w * .92, h * .92);
            }
            if (icon.device == PROMPT_XBOX) {
                unsigned arrows = count == 1 ? directions : xbox_directions(&icon.input[i], 1);
                draw_xbox(ctx, cell, icon.device, icon.input[i], arrows, icon.stick_directions);
                continue;
            }
            if (icon.device == PROMPT_PLAYSTATION) {
                unsigned arrows = count == 1 ? directions : xbox_directions(&icon.input[i], 1);
                if (arrows || icon.input[i] == XBOX_LS || icon.input[i] == XBOX_RS)
                    draw_xbox(ctx, cell, icon.device, icon.input[i], arrows, icon.stick_directions);
                else
                    draw_playstation_key(ctx, cell, icon.input[i]);
                continue;
            }
            BOOL keyboard = icon.device == PROMPT_KEYBOARD;
            CGContextSetGrayFillColor(ctx, 1, 1);
            fill_rounded(ctx, cell, cell.size.height * (keyboard ? .13 : .5));
            draw_label(ctx, cell, keyboard ? key_label(icon.input[i]) : pad_label(icon.device, icon.input[i]));
        }
        CGContextRelease(ctx);
    }
    return 1;
}
