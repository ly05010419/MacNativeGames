/* Basic controls, Common layout 131072. The controller and its callouts
   have separate coordinate spaces, both measured from the upper left. */
#pragma once

static void oot_pad_fill(CGContextRef c, unsigned rgb) {
    CGContextSetRGBFillColor(c, (rgb >> 16) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255., 1);
}

static void oot_pad_disc(CGContextRef c, CGFloat x, CGFloat y, CGFloat r, unsigned rgb) {
    oot_pad_fill(c, rgb);
    CGContextFillEllipseInRect(c, CGRectMake(x-r, y-r, 2*r, 2*r));
}

/* A narrow rim and a soft, top-lit bevel keep dark controls legible on the
   parchment. Use this on the current closed path. */
static void oot_pad_panel(CGContextRef c, unsigned top, unsigned bottom, CGFloat rim) {
    CGPathRef path = CGContextCopyPath(c);
    CGRect bounds = CGPathGetBoundingBox(path);
    CGContextSaveGState(c);
    CGContextClip(c);
    CGFloat stops[] = {
        (top >> 16)/255., ((top >> 8)&255)/255., (top&255)/255., 1,
        (bottom >> 16)/255., ((bottom >> 8)&255)/255., (bottom&255)/255., 1
    };
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGGradientRef gradient = CGGradientCreateWithColorComponents(space, stops, NULL, 2);
    CGContextDrawLinearGradient(c, gradient, CGPointMake(0, CGRectGetMinY(bounds)),
                                CGPointMake(0, CGRectGetMaxY(bounds)), 0);
    CGGradientRelease(gradient);
    CGColorSpaceRelease(space);
    CGContextRestoreGState(c);
    CGContextAddPath(c, path);
    CGContextSetRGBStrokeColor(c, .105, .089, .082, 1);
    CGContextSetLineWidth(c, rim);
    CGContextStrokePath(c);
    CGPathRelease(path);
}

static void oot_pad_shell(CGContextRef c, BOOL ps) {
    /* The four shoulder callouts have fixed anchors on both layouts. */
    for (int i = 0; i < 2; i++) {
        CGContextSaveGState(c);
        if (i) { CGContextTranslateCTM(c, 1160, 0); CGContextScaleCTM(c, -1, 1); }
        oot_pad_fill(c, 0x211e1d);
        fill_rounded(c, CGRectMake(325, 28, 100, 62), 24);
        CGContextMoveToPoint(c, 250, 126);
        CGContextAddCurveToPoint(c, 274, 54, 324, 44, 403, 50);
        CGContextAddLineToPoint(c, 441, 98);
        CGContextClosePath(c);
        oot_pad_panel(c, 0x777064, 0x26221f, 4);
        CGContextRestoreGState(c);
    }
    CGContextMoveToPoint(c, 580, 58);
    CGContextAddCurveToPoint(c, 750, 58, 876, 18, 933, 155);
    CGContextAddCurveToPoint(c, 977, 261, 1035, 534, 992, 613);
    CGContextAddCurveToPoint(c, 969, 657, 913, 662, 875, 607);
    CGContextAddCurveToPoint(c, 804, 499, 808, 468, 747, 468);
    CGContextAddLineToPoint(c, 413, 468);
    CGContextAddCurveToPoint(c, 352, 468, 356, 499, 285, 607);
    CGContextAddCurveToPoint(c, 247, 662, 191, 657, 168, 613);
    CGContextAddCurveToPoint(c, 125, 534, 183, 261, 227, 155);
    CGContextAddCurveToPoint(c, 284, 18, 410, 58, 580, 58);
    CGContextClosePath(c);
    oot_pad_panel(c, ps ? 0xf3ebd7 : 0x5b564e, ps ? 0xb6ab98 : 0x201d1c, 6);

    if (ps) {
        /* Sweeping black insert under the touch surface and sticks. */
        CGContextMoveToPoint(c, 452, 63);
        CGContextAddCurveToPoint(c, 492, 266, 432, 285, 304, 340);
        CGContextAddCurveToPoint(c, 248, 369, 261, 543, 242, 639);
        CGContextAddCurveToPoint(c, 311, 631, 352, 454, 424, 454);
        CGContextAddLineToPoint(c, 736, 454);
        CGContextAddCurveToPoint(c, 808, 454, 849, 631, 918, 639);
        CGContextAddCurveToPoint(c, 899, 543, 912, 369, 856, 340);
        CGContextAddCurveToPoint(c, 728, 285, 668, 266, 708, 63);
        CGContextClosePath(c);
        oot_pad_panel(c, 0x433f3c, 0x141313, 4);
        CGContextMoveToPoint(c, 490, 69);
        CGContextAddQuadCurveToPoint(c, 580, 61, 670, 69);
        CGContextAddQuadCurveToPoint(c, 690, 69, 680, 98);
        CGContextAddLineToPoint(c, 652, 207);
        CGContextAddQuadCurveToPoint(c, 647, 220, 632, 220);
        CGContextAddLineToPoint(c, 528, 220);
        CGContextAddQuadCurveToPoint(c, 513, 220, 508, 207);
        CGContextAddLineToPoint(c, 480, 98);
        CGContextAddQuadCurveToPoint(c, 470, 69, 490, 69);
        CGContextClosePath(c);
        oot_pad_panel(c, 0xfffaeb, 0xc6bfaf, 6);
        for (int row = 0; row < 3; row++)
            for (int x = -3+row; x <= 3-row; x++) oot_pad_disc(c, 580+x*12, 240+row*10, 3.4, 0x151313);
        oot_pad_fill(c, 0xa89c88);
        fill_rounded(c, CGRectMake(562, 350, 36, 10), 5);
    } else {
        /* Recessed, faceted grips and a round centre key. */
        for (int i = 0; i < 2; i++) {
            CGContextSaveGState(c);
            if (i) { CGContextTranslateCTM(c, 1160, 0); CGContextScaleCTM(c, -1, 1); }
            CGContextMoveToPoint(c, 222, 179);
            CGContextAddCurveToPoint(c, 198, 309, 272, 417, 369, 446);
            CGContextAddCurveToPoint(c, 332, 485, 285, 658, 215, 635);
            CGContextAddCurveToPoint(c, 106, 603, 181, 305, 222, 179);
            CGContextClosePath(c);
            oot_pad_panel(c, 0x3c3833, 0x191715, 3);
            CGContextRestoreGState(c);
        }
        oot_pad_disc(c, 580, 131, 37, 0x1f1c19);
        oot_pad_disc(c, 580, 131, 30, 0xa49984);
        oot_pad_disc(c, 580, 131, 22, 0x423c35);
        oot_pad_fill(c, 0x211e1b);
        fill_rounded(c, CGRectMake(551, 230, 58, 26), 13);
    }
    for (int i = 0; i < 2; i++) {
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, i ? 682 : 478, 158);
        if (ps) CGContextRotateCTM(c, i ? .30 : -.30);
        oot_pad_fill(c, 0x171514);
        if (ps) fill_rounded(c, CGRectMake(-17, -24, 34, 48), 12);
        else oot_pad_disc(c, 0, 0, 23, 0x171514);
        oot_pad_fill(c, 0xede1c5);
        if (i) {
            for (int j = -1; j <= 1; j++) fill_rounded(c, CGRectMake(-11, j*8-2, 22, 4), 2);
        } else if (ps) {
            CGContextFillRect(c, CGRectMake(-10, -10, 20, 20));
            oot_pad_fill(c, 0x23201c);
            CGContextFillRect(c, CGRectMake(-6, -6, 12, 12));
        } else {
            CGContextSetRGBStrokeColor(c, .93, .88, .77, 1);
            CGContextSetLineWidth(c, 3);
            CGContextStrokeRect(c, CGRectMake(-12, -10, 16, 13));
            oot_pad_fill(c, 0x171514);
            CGContextFillRect(c, CGRectMake(-6, -5, 18, 15));
            CGContextStrokeRect(c, CGRectMake(-4, -3, 16, 13));
        }
        CGContextRestoreGState(c);
    }
}

static void oot_pad_stick(CGContextRef c, CGFloat x, CGFloat y) {
    oot_pad_disc(c, x, y, 77, 0x191716);
    oot_pad_disc(c, x, y, 70, 0x625a50);
    oot_pad_disc(c, x, y, 66, 0x252320);
    oot_pad_disc(c, x, y+5, 56, 0x131212);
    oot_pad_disc(c, x, y-2, 52, 0x8a8171);
    oot_pad_disc(c, x, y, 49, 0x554f46);
    oot_pad_disc(c, x, y, 39, 0x302c28);
    oot_pad_disc(c, x, y+2, 36, 0x46403a);
}

static void oot_pad_controls(CGContextRef c, BOOL ps) {
    oot_pad_stick(c, ps ? 449 : 354, ps ? 344 : 224);
    oot_pad_stick(c, 681, 344);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, ps ? 354 : 457, ps ? 224 : 344);
    if (!ps) {
        oot_pad_disc(c, 0, 0, 70, 0x1a1816);
        oot_pad_disc(c, 0, 0, 61, 0x514a41);
    }
    for (int i = 0; i < 4; i++) {
        oot_pad_fill(c, ps ? 0x35312d : 0x211f1d);
        fill_rounded(c, CGRectMake(-21, -66, 42, ps ? 42 : 68), 8);
        if (ps) {
            const CGPoint tip[] = {{-21,-30},{0,-7},{21,-30}};
            CGContextAddLines(c, tip, 3);
            CGContextFillPath(c);
        }
        const CGPoint arrow[] = {{-9,-42},{0,-54},{9,-42}};
        oot_pad_fill(c, 0xc7bba1);
        CGContextAddLines(c, arrow, 3);
        CGContextFillPath(c);
        CGContextRotateCTM(c, M_PI_2);
    }
    CGContextRestoreGState(c);

    /* Physical order (south, east, west, north), independent of bindings.
       Reuse the exact marks used in the action labels. */
    const CGPoint buttons[] = {{797,284},{861,224},{733,224},{797,164}};
    for (int i = 0; i < 4; i++) {
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, buttons[i].x, buttons[i].y);
        CGContextScaleCTM(c, 1, -1);
        oot_pad_disc(c, 0, -2, 32, 0x181615);
        oot_pad_disc(c, 0, 0, 30, 0x71685c);
        oot_pad_disc(c, 0, -1, 27, 0x302c29);
        if (ps) oot_face_mark(c, CGRectMake(-30, -30, 60, 60), i, .94);
        else draw_label_color(c, CGRectMake(-24, -24, 48, 48), pad_label(PROMPT_XBOX, i),
                              CGColorGetConstantColor(kCGColorWhite));
        CGContextRestoreGState(c);
    }
}

/* The first mask also contains several right-side lines. Leave those and
   the textured joins at the label column intact. The PS left stick now
   sits below the D-pad, so route its line between the pad and Create. */
static void oot_pad_guides(CGContextRef c, unsigned part) {
    CGContextSetGrayFillColor(c, 0, 1);
    CGContextSetGrayStrokeColor(c, 1, 1);
    CGContextSetLineWidth(c, 6);
    if (part == OOT_PAD_MOVE) {
        CGContextFillRect(c, CGRectMake(300, 656, 240, 77));
        const CGPoint lead[] = {{299,669.5},{390,669.5},{390,594},{630,594},{630,850}};
        CGContextAddLines(c, lead, 5);
        CGContextStrokePath(c);
        CGContextSetGrayFillColor(c, 1, 1);
        const CGPoint mark[] = {{619,855},{621,844},{632,839},{641,848},{637,859},{627,861}};
        CGContextAddLines(c, mark, 6);
        CGContextFillPath(c);
    } else {
        CGContextFillRect(c, CGRectMake(300, 730, 450, 310));
        const CGPoint lead[] = {{299,1018},{522,1018},{522,807}};
        CGContextAddLines(c, lead, 3);
        CGContextStrokePath(c);
        CGContextTranslateCTM(c, 522, 715);
        CGContextRotateCTM(c, M_PI_4);
        CGPathRef outline = CGPathCreateWithRoundedRect(CGRectMake(-73,-73,146,146), 28, 28, NULL);
        CGContextAddPath(c, outline);
        CGPathRelease(outline);
        CGContextStrokePath(c);
    }
}

int runtime_prompt_diagram(PromptDevice device, unsigned part, uint8_t *pixels, unsigned width, unsigned height) {
    BOOL body = part == OOT_PAD_BODY, ps = device == PROMPT_PLAYSTATION;
    if (!pixels || (!ps && device != PROMPT_XBOX)) return 0;
    if (body) {
        if (width != 1160 || height != 680) return 0;
    } else if (!ps || (part != OOT_PAD_MOVE && part != OOT_PAD_DPAD) || width != 1555 || height != 1511) return 0;
    CGColorSpaceRef space = body ? CGColorSpaceCreateDeviceRGB() : CGColorSpaceCreateDeviceGray();
    CGContextRef c = CGBitmapContextCreate(pixels, width, height, 8, body ? width*4 : width, space,
        (CGBitmapInfo)(body ? kCGImageAlphaPremultipliedLast : kCGImageAlphaNone));
    CGColorSpaceRelease(space);
    if (!c) return 0;
    CGContextTranslateCTM(c, 0, height);
    CGContextScaleCTM(c, 1, -1);
    if (body) {
        CGContextClearRect(c, CGRectMake(0, 0, width, height));
        CGContextSetLineJoin(c, kCGLineJoinRound);
        oot_pad_shell(c, ps);
        oot_pad_controls(c, ps);
    } else oot_pad_guides(c, part);
    CGContextRelease(c);
    return 1;
}
