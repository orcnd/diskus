// Draws the app icon with CoreGraphics and writes an .iconset folder for iconutil.
//   clang++ -fobjc-arc -framework Cocoa tools/make_icon.mm -o build/make_icon && build/make_icon resources/AppIcon.iconset
#import <Cocoa/Cocoa.h>

#include <cmath>

static void drawIcon(CGContextRef c, CGFloat S) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGFloat m = S * 0.09, r = S * 0.2;
    CGRect box = CGRectMake(m, m, S - 2 * m, S - 2 * m);

    // drop shadow + leather base
    CGContextSaveGState(c);
    CGContextSetShadowWithColor(c, CGSizeMake(0, -S * 0.012), S * 0.03, [NSColor colorWithWhite:0 alpha:0.45].CGColor);
    CGPathRef base = CGPathCreateWithRoundedRect(box, r, r, nil);
    CGContextAddPath(c, base);
    CGContextSetRGBFillColor(c, 0.42, 0.26, 0.15, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);

    CGContextSaveGState(c);
    CGContextAddPath(c, base);
    CGContextClip(c);
    CGFloat leather[] = {0.62, 0.42, 0.26, 1, 0.36, 0.21, 0.12, 1};
    CGGradientRef g = CGGradientCreateWithColorComponents(cs, leather, nil, 2);
    CGContextDrawLinearGradient(c, g, CGPointMake(0, S - m), CGPointMake(0, m), 0);
    CGGradientRelease(g);
    // grain
    srand(7);
    for (int i = 0; i < 9000; ++i) {
        CGFloat x = m + (rand() / (CGFloat)RAND_MAX) * box.size.width, y = m + (rand() / (CGFloat)RAND_MAX) * box.size.height;
        CGFloat a = 0.05 + 0.08 * (rand() / (CGFloat)RAND_MAX);
        CGContextSetRGBFillColor(c, (i & 1) ? 0 : 1, (i & 1) ? 0 : 0.9, (i & 1) ? 0 : 0.8, a);
        CGContextFillEllipseInRect(c, CGRectMake(x, y, S * 0.004, S * 0.004));
    }
    CGContextRestoreGState(c);

    // stitches
    CGFloat inset = S * 0.045;
    CGPathRef stitch = CGPathCreateWithRoundedRect(CGRectInset(box, inset, inset), r - inset, r - inset, nil);
    CGFloat dash[] = {S * 0.022, S * 0.012};
    CGContextSaveGState(c);
    CGContextSetLineDash(c, 0, dash, 2);
    CGContextSetLineWidth(c, S * 0.008);
    CGContextTranslateCTM(c, 0, -S * 0.004);
    CGContextAddPath(c, stitch);
    CGContextSetRGBStrokeColor(c, 0, 0, 0, 0.45);
    CGContextStrokePath(c);
    CGContextTranslateCTM(c, 0, S * 0.004);
    CGContextAddPath(c, stitch);
    CGContextSetRGBStrokeColor(c, 0.96, 0.88, 0.72, 0.95);
    CGContextStrokePath(c);
    CGContextRestoreGState(c);

    // aluminium platter
    CGPoint ctr = CGPointMake(S * 0.5, S * 0.5);
    CGFloat R = S * 0.3;
    CGContextSaveGState(c);
    CGContextSetShadowWithColor(c, CGSizeMake(0, -S * 0.01), S * 0.025, [NSColor colorWithWhite:0 alpha:0.55].CGColor);
    CGContextSetRGBFillColor(c, 0.8, 0.8, 0.82, 1);
    CGContextFillEllipseInRect(c, CGRectMake(ctr.x - R, ctr.y - R, 2 * R, 2 * R));
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextAddEllipseInRect(c, CGRectMake(ctr.x - R, ctr.y - R, 2 * R, 2 * R));
    CGContextClip(c);
    CGFloat metal[] = {0.97, 0.97, 0.98, 1, 0.70, 0.71, 0.74, 1};
    g = CGGradientCreateWithColorComponents(cs, metal, nil, 2);
    CGContextDrawLinearGradient(c, g, CGPointMake(0, ctr.y + R), CGPointMake(0, ctr.y - R), 0);
    CGGradientRelease(g);
    // brushed rings
    for (int i = 0; i < 70; ++i) {
        CGFloat rr = R * (0.2 + 0.8 * i / 70.0);
        CGContextSetRGBStrokeColor(c, (i % 3) ? 1 : 0, (i % 3) ? 1 : 0, (i % 3) ? 1 : 0, 0.07);
        CGContextSetLineWidth(c, S * 0.002);
        CGContextStrokeEllipseInRect(c, CGRectMake(ctr.x - rr, ctr.y - rr, 2 * rr, 2 * rr));
    }
    CGContextRestoreGState(c);

    // usage ring: coloured arcs like the capacity bar
    struct Seg { CGFloat frac, r, g, b; } segs[] = {
        {0.30, 0.25, 0.70, 0.63}, {0.18, 0.64, 0.37, 0.85}, {0.14, 0.95, 0.60, 0.21}, {0.12, 0.25, 0.55, 0.90}, {0.10, 0.89, 0.34, 0.30}};
    CGFloat start = M_PI / 2, ringR = R * 0.72, w = R * 0.32;
    for (auto& s : segs) {
        CGFloat end = start - s.frac * 2 * M_PI;
        CGContextSetLineWidth(c, w);
        CGContextSetLineCap(c, kCGLineCapButt);
        CGContextSetRGBStrokeColor(c, s.r, s.g, s.b, 1);
        CGContextAddArc(c, ctr.x, ctr.y, ringR, start, end, 1);
        CGContextStrokePath(c);
        start = end - 0.03;
    }
    // gloss over the platter
    CGContextSaveGState(c);
    CGContextAddEllipseInRect(c, CGRectMake(ctr.x - R, ctr.y - R, 2 * R, 2 * R));
    CGContextClip(c);
    CGFloat gloss[] = {1, 1, 1, 0.55, 1, 1, 1, 0.05};
    g = CGGradientCreateWithColorComponents(cs, gloss, nil, 2);
    CGContextAddEllipseInRect(c, CGRectMake(ctr.x - R * 1.25, ctr.y - R * 0.05, 2.5 * R, 1.5 * R));
    CGContextClip(c);
    CGContextDrawLinearGradient(c, g, CGPointMake(0, ctr.y + R), CGPointMake(0, ctr.y), 0);
    CGGradientRelease(g);
    CGContextRestoreGState(c);
    // spindle
    CGFloat hr = R * 0.16;
    CGContextSetRGBFillColor(c, 0.55, 0.56, 0.6, 1);
    CGContextFillEllipseInRect(c, CGRectMake(ctr.x - hr, ctr.y - hr, 2 * hr, 2 * hr));
    CGContextSetRGBFillColor(c, 0.92, 0.92, 0.94, 1);
    CGContextFillEllipseInRect(c, CGRectMake(ctr.x - hr * 0.6, ctr.y - hr * 0.6, 1.2 * hr, 1.2 * hr));
    CGContextSetRGBStrokeColor(c, 0.3, 0.3, 0.34, 0.8);
    CGContextSetLineWidth(c, S * 0.004);
    CGContextStrokeEllipseInRect(c, CGRectMake(ctr.x - R, ctr.y - R, 2 * R, 2 * R));
    CGPathRelease(base);
    CGPathRelease(stitch);
    CGColorSpaceRelease(cs);
}

int main(int argc, const char** argv) {
    @autoreleasepool {
        NSString* dir = argc > 1 ? @(argv[1]) : @"AppIcon.iconset";
        [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        int sizes[] = {16, 32, 128, 256, 512};
        for (int s : sizes)
            for (int scale = 1; scale <= 2; ++scale) {
                int px = s * scale;
                CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
                CGContextRef c = CGBitmapContextCreate(nil, px, px, 8, 0, cs, kCGImageAlphaPremultipliedLast);
                drawIcon(c, px);
                CGImageRef img = CGBitmapContextCreateImage(c);
                NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithCGImage:img];
                NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
                NSString* name = scale == 1 ? [NSString stringWithFormat:@"icon_%dx%d.png", s, s]
                                            : [NSString stringWithFormat:@"icon_%dx%d@2x.png", s, s];
                [png writeToFile:[dir stringByAppendingPathComponent:name] atomically:YES];
                CGImageRelease(img);
                CGContextRelease(c);
                CGColorSpaceRelease(cs);
            }
    }
    return 0;
}
