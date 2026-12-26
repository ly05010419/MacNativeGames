#ifndef NVN_CAPTURE_REGION_H
#define NVN_CAPTURE_REGION_H
#include <stddef.h>
#include <stdint.h>

typedef struct { size_t x, y, w, h; } nvn_capture_region;

/* A crop belongs to its source texture, before presentation/VR transforms. */
static inline int nvn_capture_source_region(size_t width, size_t height, const int crop[4], nvn_capture_region *out) {
    nvn_capture_region r = {0, 0, width, height};
    if (crop) {
        if (crop[0] < 0 || crop[1] < 0 || crop[2] <= 0 || crop[3] <= 0) return 0;
        r = (nvn_capture_region){(size_t)crop[0], (size_t)crop[1], (size_t)crop[2], (size_t)crop[3]};
        if (r.x > width || r.y > height || r.w > width - r.x || r.h > height - r.y) return 0;
    }
    if (!r.w || !r.h || r.w > SIZE_MAX / 4 || r.h > SIZE_MAX / (r.w * 4)) return 0;
    *out = r;
    return 1;
}

/* The game frame's size in the shape the present shows it in. With an aspect ratio in force (runtime_aspect_now: the
   settings panel's 16:10 or 21:9, TOTK_ASPECT, a phone's screen) the canvas holds the view squeezed across and the present
   draws it at that ratio (present_viewport), so the canvas copied pixel for pixel has the wrong proportions. The squeezed
   side grows, so no pixel of the frame is lost: 2560x1440 shown at 16:10 is 2560x1600, at 21:9 3360x1440. 0, and the
   frame's own size, with no ratio in force, within 1% of the frame's own shape (where the present fills as well) or for a
   size no texture has. */
static inline int nvn_capture_shown_size(size_t width, size_t height, double aspect, size_t *out_w, size_t *out_h) {
    *out_w = width; *out_h = height;
    if (!width || !height || !(aspect > 0.1 && aspect < 10)) return 0;   /* not a number is no ratio either */
    double w = (double)width, h = (double)height, off = w / h / aspect - 1;
    if (off > -0.01 && off < 0.01) return 0;
    if (off < 0) w = h * aspect; else h = w / aspect;
    if (w > 16384 || h > 16384) return 0;
    *out_w = (size_t)(w + 0.5); *out_h = (size_t)(h + 0.5);
    return 1;
}

#ifdef __OBJC__
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
/* The frame redrawn in that shape: with another ratio in force the canvas holds the view squeezed across and the present
   restores the proportions. HDR frames (content headroom above 1 and 16-bit or deeper) keep an extended-linear-sRGB FP16
   canvas and the original headroom so highlights are not clipped to SDR. A new picture the caller releases, or NULL when
   it cannot be made. */
static inline CGImageRef nvn_capture_shown_image(CGImageRef frame, size_t w, size_t h) {
    float headroom = 1.0f;
    if (@available(macOS 15.0, iOS 18.0, *)) headroom = CGImageGetContentHeadroom(frame);
    int hdr = headroom > 1.001f && CGImageGetBitsPerComponent(frame) >= 16;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(hdr ? kCGColorSpaceExtendedLinearSRGB : kCGColorSpaceSRGB);
    CGBitmapInfo bi = hdr
        ? ((CGBitmapInfo)kCGImageAlphaPremultipliedLast | (CGBitmapInfo)kCGImageByteOrder16Little | (CGBitmapInfo)kCGImageComponentFloat)
        : (CGBitmapInfo)kCGImageAlphaNoneSkipLast;
    CGContextRef ctx = cs ? CGBitmapContextCreate(NULL, w, h, hdr ? 16 : 8, 0, cs, bi) : NULL;
    CGImageRef shown = NULL;
    if (ctx) {
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), frame);
        CGImageRef raw = CGBitmapContextCreateImage(ctx);
        if (raw && hdr) {
            if (@available(macOS 15.0, iOS 18.0, *)) {
                shown = CGImageCreateCopyWithContentHeadroom(headroom, raw);
                CGImageRelease(raw);
            } else {
                shown = raw;
            }
        } else {
            shown = raw;
        }
    }
    if (ctx) CGContextRelease(ctx);
    if (cs) CGColorSpaceRelease(cs);
    return shown;
}
/* Hands the game frame (NULL: the capture failed) to `give` in the shape it is shown in; `aspect` is the ratio in force when
   it was presented, 0 for the canvas's own. Redrawn off the caller's thread, a command buffer's feedback handler (2560x1440
   to 2560x1600: 15 to 20 ms); the frame itself when that fails. The caller keeps and releases its own reference. */
static inline void nvn_capture_give(CGImageRef frame, double aspect, void (^give)(CGImageRef)) {
    size_t w, h;
    if (!frame || !nvn_capture_shown_size(CGImageGetWidth(frame), CGImageGetHeight(frame), aspect, &w, &h)) { give(frame); return; }
    CGImageRetain(frame);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        CGImageRef shown = nvn_capture_shown_image(frame, w, h);
        give(shown ? shown : frame);
        if (shown) CGImageRelease(shown);
        CGImageRelease(frame);
    });
}
#endif
#endif
