#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* Some Switch-compatible controllers send live 12-bit stick reports while
   GameController leaves the left stick at zero. Use raw input only after a
   sustained discrepancy, and abandon it as soon as native input works. */
#pragma once
#include <math.h>
#include <stdint.h>

typedef struct {
    int x, y, valid, active;
    uint64_t at, zeroSince;
} SwitchLeftFallback;

static inline void switch_left_feed(SwitchLeftFallback *s, int x, int y, uint64_t now) {
    s->valid = x >= 0 && x <= 4095 && y >= 0 && y <= 4095;
    s->x = x; s->y = y; s->at = now;
}

static inline float switch_left_axis(int raw) {
    int delta = raw - 2048;
    return delta / (delta < 0 ? 2048.0f : 2047.0f);
}

static inline int switch_left_get(SwitchLeftFallback *s, float nativeX, float nativeY,
                                  uint64_t now, float *x, float *y) {
    if (!s->valid || now < s->at || now - s->at > 250000000ULL) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    if (fabsf(nativeX) > 0.0001f || fabsf(nativeY) > 0.0001f) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    *x = switch_left_axis(s->x); *y = switch_left_axis(s->y);
    if (fmaxf(fabsf(*x), fabsf(*y)) > 0.5f) {
        if (!s->zeroSince) s->zeroSince = now;
        if (now - s->zeroSince >= 200000000ULL) s->active = 1;
    } else s->zeroSince = 0;
    return s->active;
}
#else
#if defined(GAME_XC3)
/* Some Switch-compatible controllers send live 12-bit stick reports while
   GameController leaves the left stick at zero. Use raw input only after a
   sustained discrepancy, and abandon it as soon as native input works. */
#pragma once
#include <math.h>
#include <stdint.h>

typedef struct {
    int x, y, valid, active;
    uint64_t at, zeroSince;
} SwitchLeftFallback;

static inline void switch_left_feed(SwitchLeftFallback *s, int x, int y, uint64_t now) {
    s->valid = x >= 0 && x <= 4095 && y >= 0 && y <= 4095;
    s->x = x; s->y = y; s->at = now;
}

static inline float switch_left_axis(int raw) {
    int delta = raw - 2048;
    return delta / (delta < 0 ? 2048.0f : 2047.0f);
}

static inline int switch_left_get(SwitchLeftFallback *s, float nativeX, float nativeY,
                                  uint64_t now, float *x, float *y) {
    if (!s->valid || now < s->at || now - s->at > 250000000ULL) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    if (fabsf(nativeX) > 0.0001f || fabsf(nativeY) > 0.0001f) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    *x = switch_left_axis(s->x); *y = switch_left_axis(s->y);
    if (fmaxf(fabsf(*x), fabsf(*y)) > 0.5f) {
        if (!s->zeroSince) s->zeroSince = now;
        if (now - s->zeroSince >= 200000000ULL) s->active = 1;
    } else s->zeroSince = 0;
    return s->active;
}
#else
#if defined(GAME_ALC)
/* Some Switch-compatible controllers send live 12-bit stick reports while
   GameController leaves the left stick at zero. Use raw input only after a
   sustained discrepancy, and abandon it as soon as native input works. */
#pragma once
#include <math.h>
#include <stdint.h>

typedef struct {
    int x, y, valid, active;
    uint64_t at, zeroSince;
} SwitchLeftFallback;

static inline void switch_left_feed(SwitchLeftFallback *s, int x, int y, uint64_t now) {
    s->valid = x >= 0 && x <= 4095 && y >= 0 && y <= 4095;
    s->x = x; s->y = y; s->at = now;
}

static inline float switch_left_axis(int raw) {
    int delta = raw - 2048;
    return delta / (delta < 0 ? 2048.0f : 2047.0f);
}

static inline int switch_left_get(SwitchLeftFallback *s, float nativeX, float nativeY,
                                  uint64_t now, float *x, float *y) {
    if (!s->valid || now < s->at || now - s->at > 250000000ULL) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    if (fabsf(nativeX) > 0.0001f || fabsf(nativeY) > 0.0001f) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    *x = switch_left_axis(s->x); *y = switch_left_axis(s->y);
    if (fmaxf(fabsf(*x), fabsf(*y)) > 0.5f) {
        if (!s->zeroSince) s->zeroSince = now;
        if (now - s->zeroSince >= 200000000ULL) s->active = 1;
    } else s->zeroSince = 0;
    return s->active;
}
#else
/* Some Switch-compatible controllers send live 12-bit stick reports while
   GameController leaves the left stick at zero. Use raw input only after a
   sustained discrepancy, and abandon it as soon as native input works.
   Others get a stick GameController reads wrongly: a Betop Kunpeng 20 Elite in
   Switch mode over USB ("BTP-KP20E NS WIRED", 2026-12-05) sends sticks over the
   whole 0..4095 range, and GameController turns every push into left and down.
   Native axes pointing well away from a deflected raw stick (more than 60
   degrees) count as a discrepancy too; once one has lasted, raw input is kept
   for that controller, since the wrong native reading sometimes points the
   right way and would hand the stick back. Through its receiver ("BTP-KP20E NS
   DONGLE", 2026-12-06) GameController shrinks every push to about 0.01: a
   nonzero native reading under 0.15 while the raw stick is past 0.5 counts as
   wrong in the same way. */
#pragma once
#include <math.h>
#include <stdint.h>

typedef struct {
    int x, y, valid, active;
    int opposed, confirmed;   /* native pointed away during this discrepancy; kept raw from then on */
    uint64_t at, zeroSince;
} SwitchLeftFallback;

static inline void switch_left_feed(SwitchLeftFallback *s, int x, int y, uint64_t now) {
    s->valid = x >= 0 && x <= 4095 && y >= 0 && y <= 4095;
    s->x = x; s->y = y; s->at = now;
}

static inline float switch_left_axis(int raw) {
    int delta = raw - 2048;
    return delta / (delta < 0 ? 2048.0f : 2047.0f);
}

static inline int switch_left_get(SwitchLeftFallback *s, float nativeX, float nativeY,
                                  uint64_t now, float *x, float *y) {
    if (!s->valid || now < s->at || now - s->at > 250000000ULL) {
        s->active = 0; s->zeroSince = 0; return 0;
    }
    *x = switch_left_axis(s->x); *y = switch_left_axis(s->y);
    if (s->confirmed) { s->active = 1; return 1; }
    float rawLen = hypotf(*x, *y), nativeLen = hypotf(nativeX, nativeY);
    int nativeZero = fabsf(nativeX) <= 0.0001f && fabsf(nativeY) <= 0.0001f;
    int opposed = !nativeZero && rawLen >= 0.5f &&
                  (nativeLen < 0.15f ||   /* shrunk to almost nothing */
                   nativeX * *x + nativeY * *y < 0.5f * nativeLen * rawLen);
    if (!nativeZero && !opposed) {
        s->active = 0; s->zeroSince = 0; s->opposed = 0; return 0;
    }
    if (fmaxf(fabsf(*x), fabsf(*y)) > 0.5f) {
        if (!s->zeroSince) s->zeroSince = now;
        if (opposed) s->opposed = 1;
        if (now - s->zeroSince >= 200000000ULL) {
            s->active = 1;
            if (s->opposed) s->confirmed = 1;
        }
    } else { s->zeroSince = 0; s->opposed = 0; }
    return s->active;
}
#endif
#endif
#endif
