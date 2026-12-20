/* Mac DualSense, primary contact. The five zones send the same Switch buttons as
   playing by hand. GameController's axes run from -1 to 1, positive Y up.

           □ B4 (Y)  |   △ D5 (X)  |  ○ A4 (A)
               L1 D4 (L)   |   R1 F4 (R)

   The centre (both axes zero) is also how the profile reports finger up. */
#pragma once
#include <math.h>
#include <stdint.h>

/* Row-major, from the USB edge down. The diagram and hit testing share the
   same row boundaries. Only the button bits, never these IDs, reach the game. */
enum { OOT_NO_NOTE, OOT_B4, OOT_D5, OOT_A4, OOT_D4, OOT_F4, OOT_NOTE_COUNT };
static inline int oot_touch_top(int zone) { return zone >= OOT_B4 && zone < OOT_D4; }
static inline int oot_touch_first(int top) { return top ? OOT_B4 : OOT_D4; }
static inline int oot_touch_columns(int top) { return top ? OOT_D4 - OOT_B4 : OOT_NOTE_COUNT - OOT_D4; }
typedef struct { int down, pending, blocked; float x, y; } OotTouchpad;

static inline int oot_touch_zone(float x, float y, int last) {
    if ((!x && !y) || !isfinite(x) || !isfinite(y)) return OOT_NO_NOTE;
    /* Keep the previous zone in a narrow strip along each seam. A new tap
       always uses the actual dividing line, even just after a slide. */
    int top = last && fabsf(y) < .1f ? oot_touch_top(last) : y >= 0;
    int first = oot_touch_first(top), columns = oot_touch_columns(top);
    for (int i = 1; i < columns; i++) {
        float seam = (float)(2*i - columns) / columns;
        int right = first + i;
        if ((last == right - 1 || last == right) && fabsf(x - seam) < .06f) return last;
        if (x < seam) return right - 1;
    }
    return first + columns - 1;
}

/* A tap shorter than a guest read still plays once. Only one note at a time,
   including when a finger crosses several zones between two reads. A finger
   already resting on the pad when play becomes possible must lift first. */
static inline void oot_touch_sample(OotTouchpad *s, float x, float y, int allowed) {
    int zone = oot_touch_zone(x, y, s->down);
    if (!allowed) { s->pending = 0; s->blocked = 1; }
    if (!zone) s->blocked = 0;
    if (zone && zone != s->down && !s->blocked) s->pending = zone;
    s->down = zone;
    s->x = zone ? x : 0;
    s->y = zone ? y : 0;
}

static inline uint64_t oot_touch_read(OotTouchpad *s, int allowed, uint64_t buttons) {
    static const uint64_t bits[OOT_NOTE_COUNT] = {
        [OOT_B4] = 1u << 3, [OOT_D5] = 1u << 2, [OOT_A4] = 1u << 0,
        [OOT_D4] = 1u << 6, [OOT_F4] = 1u << 7,
    };
    /* Physical notes, cancel (B), song list (ZL) and menus take priority.
       D-pad up/down remain available to bend the pitch. */
    const uint64_t busy = 0xf | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 10) | (1u << 11);
    int note = s->down ? s->down : s->pending;
    s->pending = 0;
    if (!allowed || (buttons & busy)) { s->blocked = !!s->down; return 0; }
    return s->blocked ? 0 : bits[note];
}
