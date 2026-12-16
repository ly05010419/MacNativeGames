/* Physical button indices after remapping. Both the standalone HUD and
   the inline prompts use the same geometry, independent of font fallback. */
#pragma once
static void oot_face_mark(CGContextRef ctx, CGRect disc, int input, CGFloat ink) {
    CGFloat unit = fmin(disc.size.width, disc.size.height) / 100;
    if (unit <= 0) return;
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, CGRectGetMidX(disc), CGRectGetMidY(disc));
    CGContextScaleCTM(ctx, unit, unit);
    CGContextSetGrayStrokeColor(ctx, ink, 1);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextSetLineWidth(ctx, 8.5);
    switch (input) {
        case 0: { /* Cross */
            const CGPoint lines[] = {{-20, -20}, {20, 20}, {-20, 20}, {20, -20}};
            CGContextStrokeLineSegments(ctx, lines, 4);
            break;
        }
        case 1: /* Circle */
            CGContextStrokeEllipseInRect(ctx, CGRectMake(-26, -26, 52, 52));
            break;
        case 2: /* Square */
            CGContextStrokeRect(ctx, CGRectMake(-23, -23, 46, 46));
            break;
        case 3: { /* Triangle, raised slightly to balance the base. */
            const CGPoint points[] = {{0, 30}, {-29, -21}, {29, -21}};
            CGContextAddLines(ctx, points, 3);
            CGContextClosePath(ctx);
            CGContextStrokePath(ctx);
            break;
        }
    }
    CGContextRestoreGState(ctx);
}

/* Draw in a normalized box so the silhouette survives the different
   aspect ratios of a menu glyph and a square ocarina note. */
static void oot_shoulder_cap(CGContextRef ctx, CGRect cap, BOOL trigger) {
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, cap.origin.x, cap.origin.y);
    CGContextScaleCTM(ctx, cap.size.width / 100, cap.size.height / 100);
    if (trigger) {
        /* L2 / R2 have a flat base and a tapered, arched top. */
        CGContextMoveToPoint(ctx, 8, 0);
        CGContextAddQuadCurveToPoint(ctx, 1, 0, 3, 8);
        CGContextAddLineToPoint(ctx, 13, 69);
        CGContextAddCurveToPoint(ctx, 20, 110, 80, 110, 87, 69);
        CGContextAddLineToPoint(ctx, 97, 8);
        CGContextAddQuadCurveToPoint(ctx, 99, 0, 92, 0);
    } else {
        /* L1 / R1 curve along the lower edge. */
        CGContextMoveToPoint(ctx, 0, 43);
        CGContextAddCurveToPoint(ctx, 0, -13, 100, -13, 100, 43);
        CGContextAddLineToPoint(ctx, 100, 83);
        CGContextAddQuadCurveToPoint(ctx, 100, 97, 91, 98);
        CGContextAddQuadCurveToPoint(ctx, 50, 102, 9, 98);
        CGContextAddQuadCurveToPoint(ctx, 0, 97, 0, 83);
    }
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);
}

static void oot_playstation_key(CGContextRef ctx, CGRect cell, int input) {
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
