#pragma once
#include "playstation_pad_shapes.h"

static void draw_playstation_key(CGContextRef ctx, CGRect cell, int input) {
    CGFloat cx = CGRectGetMidX(cell), cy = CGRectGetMidY(cell);
    CGFloat side = fmin(cell.size.width, cell.size.height);
    if (side <= 0) return;
    CGContextSetGrayFillColor(ctx, 1, 1);
    if (input >= 6 && input <= 9) { /* L1 / R1 and the taller L2 / R2 triggers */
        BOOL trigger = input >= 8;
        CGFloat width = fmin(cell.size.width, 1.3 * side);
        CGFloat height = trigger ? side * .93 : width * .63;
        CGRect cap = CGRectMake(cx - width / 2, cy - height / 2, width, height);
        oot_shoulder_cap(ctx, cap, trigger);
        CGRect label = CGRectInset(cap, width * (trigger ? .085 : .05), height * (trigger ? .08 : .005));
        label.origin.y += height * (trigger ? -.065 : .03);
        draw_label(ctx, label, pad_label(PROMPT_PLAYSTATION, input));
        return;
    }
    CGFloat diameter = side * .90;
    CGRect disc = CGRectMake(cx - diameter / 2, cy - diameter / 2, diameter, diameter);
    CGContextFillEllipseInRect(ctx, disc);
    if (input >= 0 && input < 4) oot_face_mark(ctx, disc, input, 0);
    else draw_label(ctx, CGRectInset(disc, diameter * .09, diameter * .09), pad_label(PROMPT_PLAYSTATION, input));
}
