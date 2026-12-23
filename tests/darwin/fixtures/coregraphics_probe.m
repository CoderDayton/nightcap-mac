// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CoreGraphics display and event calls as Mach-O code uses them, built without an SDK.

typedef const void* CFTypeRef;
typedef struct {
    double x, y;
} CGPoint;
typedef struct {
    double width, height;
} CGSize;
typedef struct {
    CGPoint origin;
    CGSize size;
} CGRect;

extern unsigned CGMainDisplayID(void);
extern CGRect CGDisplayBounds(unsigned display);
extern CGSize CGDisplayScreenSize(unsigned display);
extern int CGGetOnlineDisplayList(unsigned max, unsigned* displays, unsigned* count);
extern double CGRectGetWidth(CGRect rect);
extern double CGRectGetHeight(CGRect rect);
extern CFTypeRef CGEventCreateKeyboardEvent(CFTypeRef source, unsigned short key, signed char down);
extern void CGEventSetFlags(CFTypeRef event, unsigned long long flags);
extern void CGEventPost(unsigned tap, CFTypeRef event);
extern void CFRelease(CFTypeRef);
extern const CGRect CGRectZero;
extern signed char CGDisplayIsOnline(unsigned display);
extern signed char CGDisplayIsMain(unsigned display);
extern signed char CGDisplayIsAsleep(unsigned display);
extern unsigned CGDisplayMirrorsDisplay(unsigned display);
extern CFTypeRef CGDisplayCopyDisplayMode(unsigned display);
extern double CGDisplayModeGetRefreshRate(CFTypeRef mode);

int probe_display(void) {
    const unsigned display = CGMainDisplayID();
    const CGRect bounds = CGDisplayBounds(display);
    unsigned list[4] = {0};
    unsigned count = 0;
    CGGetOnlineDisplayList(4, list, &count);
    const CGSize size = CGDisplayScreenSize(display);
    return (CGRectGetWidth(bounds) == 1920) + 2 * (CGRectGetHeight(bounds) == 1080) +
           4 * (count == 1 && list[0] == display) + 8 * (size.width > 0 && size.height > 0) +
           16 * (CGRectZero.size.width == 0);
}

// What Qt's screen list checks before it keeps a display.
int probe_display_state(void) {
    const unsigned display = CGMainDisplayID();
    CFTypeRef mode = CGDisplayCopyDisplayMode(display);
    const double refresh = CGDisplayModeGetRefreshRate(mode);
    CFRelease(mode);
    return CGDisplayIsOnline(display) + 2 * CGDisplayIsMain(display) + 4 * !CGDisplayIsAsleep(display) +
           8 * (CGDisplayMirrorsDisplay(display) == 0) + 16 * (refresh > 0) + 32 * (CGDisplayIsMain(display + 1) == 0);
}

// A display's size in tenths of a millimetre, rounded.
int probe_screen_size(unsigned display, int height) {
    const CGSize size = CGDisplayScreenSize(display);
    return (int)((height ? size.height : size.width) * 10 + 0.5);
}

int probe_event(void) {
    CFTypeRef event = CGEventCreateKeyboardEvent(0, 4, 1);
    CGEventSetFlags(event, 0x100);
    CGEventPost(0, event);
    CFRelease(event);
    return 1;
}

typedef struct {
    double a, b, c, d, tx, ty;
} CGAffineTransform;
typedef struct {
    int type;
    CGPoint* points;
} CGPathElement;

extern const CFTypeRef kCGColorSpaceSRGB;
extern CFTypeRef CGColorSpaceCreateWithName(CFTypeRef name);
extern void CGColorSpaceRelease(CFTypeRef space);
extern CFTypeRef CGBitmapContextCreate(void* data, unsigned long width, unsigned long height, unsigned long bpc,
                                       unsigned long bpr, CFTypeRef space, unsigned info);
extern void CGContextRelease(CFTypeRef context);
extern void CGContextSetRGBFillColor(CFTypeRef context, double r, double g, double b, double a);
extern void CGContextFillRect(CFTypeRef context, CGRect rect);
extern void CGContextClipToRect(CFTypeRef context, CGRect rect);
extern void CGContextSaveGState(CFTypeRef context);
extern void CGContextRestoreGState(CFTypeRef context);
extern void CGContextDrawImage(CFTypeRef context, CGRect rect, CFTypeRef image);
extern CFTypeRef CGDataProviderCreateWithData(void* info, const void* data, unsigned long size, void* release);
extern void CGDataProviderRelease(CFTypeRef provider);
extern CFTypeRef CGImageCreate(unsigned long width, unsigned long height, unsigned long bpc, unsigned long bpp,
                               unsigned long bpr, CFTypeRef space, unsigned info, CFTypeRef provider,
                               const double* decode, _Bool interpolate, int intent);
extern void CGImageRelease(CFTypeRef image);
extern CFTypeRef CGPathCreateMutable(void);
extern void CGPathAddRect(CFTypeRef path, const CGAffineTransform* m, CGRect rect);
extern void CGPathAddArc(CFTypeRef path, const CGAffineTransform* m, double x, double y, double radius, double start,
                         double end, _Bool clockwise);
extern CGRect CGPathGetBoundingBox(CFTypeRef path);
extern void CGPathApply(CFTypeRef path, void* info, void (*function)(void* info, const CGPathElement* element));
extern void CGPathRelease(CFTypeRef path);
extern CGAffineTransform CGAffineTransformMakeScale(double sx, double sy);
extern CGAffineTransform CGAffineTransformTranslate(CGAffineTransform t, double tx, double ty);
extern CGAffineTransform CGAffineTransformInvert(CGAffineTransform t);
extern CGAffineTransform CGAffineTransformConcat(CGAffineTransform t1, CGAffineTransform t2);

enum { kPremultipliedLast = 1, kPremultipliedFirst = 2, kByteOrder32Little = 2 << 12 };
static const CGRect kAll = {{0, 0}, {4, 4}};

static CFTypeRef native_context(unsigned* pixels, unsigned long side) {
    CFTypeRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFTypeRef context =
        CGBitmapContextCreate(pixels, side, side, 8, side * 4, space, kPremultipliedFirst | kByteOrder32Little);
    CGColorSpaceRelease(space);
    return context;
}

// CG's origin is the bottom left: rows count up from the last one in memory.
int probe_fill_flipped(void) {
    unsigned px[16] = {0};
    CFTypeRef context = native_context(px, 4);
    CGContextSetRGBFillColor(context, 1, 0, 0, 1);
    CGContextFillRect(context, (CGRect){{0, 0}, {2, 2}});
    CGContextRelease(context);
    return (px[12] == 0xffff0000u) + 2 * (px[13] == 0xffff0000u) + 4 * (px[0] == 0) + 8 * (px[15] == 0);
}

// Big-endian RGBA is no cairo format: it's read in and written back byte for byte.
int probe_fill_converted(void) {
    unsigned char px[64];
    for (int i = 0; i < 64; i += 4) px[i] = 0, px[i + 1] = 255, px[i + 2] = 0, px[i + 3] = 255;
    CFTypeRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFTypeRef context = CGBitmapContextCreate(px, 4, 4, 8, 16, space, kPremultipliedLast);
    CGColorSpaceRelease(space);
    CGContextSetRGBFillColor(context, 0, 0, 1, 1);
    CGContextFillRect(context, (CGRect){{0, 0}, {1, 4}});
    CGContextRelease(context);
    const unsigned char* left = px;
    const unsigned char* right = px + 12;
    return (left[0] == 0 && left[1] == 0 && left[2] == 255 && left[3] == 255) +
           2 * (right[0] == 0 && right[1] == 255 && right[2] == 0 && right[3] == 255);
}

int probe_clip(void) {
    unsigned px[16] = {0};
    CFTypeRef context = native_context(px, 4);
    CGContextSetRGBFillColor(context, 1, 0, 0, 1);
    CGContextSaveGState(context);
    CGContextClipToRect(context, (CGRect){{2, 2}, {2, 2}});
    CGContextFillRect(context, kAll);
    const int clipped = (px[2] == 0xffff0000u) + 2 * (px[12] == 0);
    CGContextRestoreGState(context);
    CGContextFillRect(context, (CGRect){{0, 0}, {1, 1}});
    CGContextRelease(context);
    return clipped + 4 * (px[12] == 0xffff0000u);
}

// Source-in replaces only what the shape covers.
void CGContextSetBlendMode(CFTypeRef context, int mode);
int probe_fill_source_in(void) {
    unsigned px[16] = {0};
    CFTypeRef context = native_context(px, 4);
    CGContextSetRGBFillColor(context, 1, 0, 0, 1);
    CGContextFillRect(context, kAll);
    CGContextSetBlendMode(context, 18);
    CGContextSetRGBFillColor(context, 0, 0, 1, 1);
    CGContextFillRect(context, (CGRect){{0, 0}, {2, 2}});
    CGContextRelease(context);
    return (px[12] == 0xff0000ffu) + 2 * (px[0] == 0xffff0000u);
}

// The same for a stroke: of a rect whose left edge alone is in the picture, over its left half.
CFTypeRef CGColorCreateGenericRGB(double r, double g, double b, double a);
void CGContextSetStrokeColorWithColor(CFTypeRef context, CFTypeRef color);
void CGContextSetLineWidth(CFTypeRef context, double width);
void CGContextAddRect(CFTypeRef context, CGRect rect);
void CGContextStrokePath(CFTypeRef context);
int probe_stroke_source_in(void) {
    unsigned px[16] = {0};
    CFTypeRef context = native_context(px, 4);
    CGContextSetRGBFillColor(context, 1, 0, 0, 1);
    CGContextFillRect(context, kAll);
    CGContextSetBlendMode(context, 18);
    CGContextSetStrokeColorWithColor(context, CGColorCreateGenericRGB(0, 0, 1, 1));
    CGContextSetLineWidth(context, 2);
    CGContextAddRect(context, (CGRect){{1, -5}, {10, 14}});
    CGContextStrokePath(context);
    CGContextRelease(context);
    return (px[0] == 0xff0000ffu && px[13] == 0xff0000ffu) + 2 * (px[2] == 0xffff0000u && px[15] == 0xffff0000u);
}

// An image's first row is its top, wherever the CTM puts it.
int probe_draw_image(void) {
    static const unsigned char rgba[16] = {255, 0, 0, 255};
    CFTypeRef provider = CGDataProviderCreateWithData(0, rgba, sizeof rgba, 0);
    CFTypeRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFTypeRef image = CGImageCreate(2, 2, 8, 32, 8, space, kPremultipliedLast, provider, 0, 0, 0);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    if (image == 0) return -1;
    unsigned px[4] = {0};
    CFTypeRef context = native_context(px, 2);
    CGContextDrawImage(context, (CGRect){{0, 0}, {2, 2}}, image);
    CGContextRelease(context);
    CGImageRelease(image);
    return (px[0] == 0xffff0000u) + 2 * (px[1] == 0 && px[2] == 0 && px[3] == 0);
}

static void count_element(void* info, const CGPathElement* element) {
    int* seen = info;
    seen[0] += 1;
    seen[1] = seen[1] * 8 + element->type;
}

int probe_path(void) {
    CFTypeRef rect = CGPathCreateMutable();
    CGPathAddRect(rect, 0, (CGRect){{1, 2}, {3, 4}});
    const CGRect box = CGPathGetBoundingBox(rect);
    int seen[2] = {0, 0};
    CGPathApply(rect, seen, count_element);
    CGPathRelease(rect);
    CFTypeRef arc = CGPathCreateMutable();
    CGPathAddArc(arc, 0, 0, 0, 1, 0, 1.5707963267948966, 0);
    const CGRect quarter = CGPathGetBoundingBox(arc);
    CGPathRelease(arc);
    const int near_unit = quarter.origin.x > -1e-9 && quarter.origin.y > -1e-9 &&
                          quarter.size.width > 0.99 && quarter.size.width < 1.01 &&
                          quarter.size.height > 0.99 && quarter.size.height < 1.01;
    return (box.origin.x == 1 && box.origin.y == 2 && box.size.width == 3 && box.size.height == 4) +
           2 * (seen[0] == 5 && seen[1] == 01114) + 4 * near_unit;
}

// CGAffineTransformTranslate translates first, then applies the old transform.
int probe_affine(void) {
    const CGAffineTransform t = CGAffineTransformTranslate(CGAffineTransformMakeScale(2, 3), 5, 7);
    const CGAffineTransform round = CGAffineTransformConcat(t, CGAffineTransformInvert(t));
    const double err = (round.a - 1) * (round.a - 1) + round.b * round.b + round.c * round.c +
                       (round.d - 1) * (round.d - 1) + round.tx * round.tx + round.ty * round.ty;
    return (t.tx == 10 && t.ty == 21) + 2 * (err < 1e-18);
}

int main(void) { return 0; }
