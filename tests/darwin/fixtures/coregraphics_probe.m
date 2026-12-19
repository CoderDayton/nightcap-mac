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

int main(void) { return 0; }
