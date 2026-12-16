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
#endif
