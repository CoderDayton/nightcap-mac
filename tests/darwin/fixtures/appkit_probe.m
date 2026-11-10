// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// AppKit as Mach-O code uses it, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef signed char BOOL;
typedef unsigned long NSUInteger;
typedef long NSInteger;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)

typedef struct {
  double x, y;
} NSPoint;
typedef struct {
  double width, height;
} NSSize;
typedef struct {
  NSPoint origin;
  NSSize size;
} NSRect;

@interface NSObject {
  Class isa;
}
+ (id)alloc;
- (id)init;
@end

@interface NSEvent : NSObject
- (NSPoint)locationInWindow;
- (unsigned short)keyCode;
- (double)scrollingDeltaY;
@end

@interface NSResponder : NSObject
@end

@interface NSView : NSResponder
- (id)initWithFrame:(NSRect)frame;
- (NSRect)frame;
- (NSRect)bounds;
- (void)addSubview:(NSView*)view;
- (NSPoint)convertPoint:(NSPoint)point toView:(NSView*)view;
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView*)view;
- (void)setHidden:(BOOL)hidden;
- (BOOL)isHidden;
- (id)window;
- (id)superview;
@end

@interface NSWindow : NSResponder
- (id)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style backing:(NSUInteger)backing defer:(BOOL)defer;
- (NSRect)frame;
- (id)contentView;
- (void)setContentView:(id)view;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)setDelegate:(id)delegate;
- (NSInteger)windowNumber;
- (BOOL)isKeyWindow;
- (id)firstResponder;
- (void)setTitle:(id)title;
@end

@interface NSApplication : NSResponder
+ (id)sharedApplication;
- (id)nextEventMatchingMask:(NSUInteger)mask untilDate:(id)date inMode:(id)mode dequeue:(BOOL)dequeue;
@end

@interface NSScreen : NSObject
+ (id)mainScreen;
- (NSRect)frame;
@end

extern id NSApp;

static int g_down, g_key, g_scroll, g_resize;
static double g_x, g_y;
static id g_window;

@interface Counter : NSView
@end
@implementation Counter
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (void)mouseDown:(id)event {
  NSPoint p = [event locationInWindow];
  g_down++;
  g_x = p.x;
  g_y = p.y;
}
- (void)keyDown:(id)event {
  g_key += [event keyCode];
}
- (void)scrollWheel:(id)event {
  g_scroll += (int)[event scrollingDeltaY];
}
@end

@interface Watcher : NSObject
@end
@implementation Watcher
- (void)windowDidResize:(id)notification {
  g_resize++;
}
@end

int probe_setup(void) {
  [NSApplication sharedApplication];
  g_window = [[NSWindow alloc] initWithContentRect:(NSRect){{50, 50}, {400, 300}} styleMask:(1 | 2 | 8) backing:2 defer:NO];
  Counter* view = [[Counter alloc] initWithFrame:(NSRect){{0, 0}, {400, 300}}];
  [g_window setContentView:view];
  [g_window setDelegate:[Watcher new]];
  [g_window makeKeyAndOrderFront:nil];
  return (int)[g_window windowNumber];
}

int probe_pump(void) {
  [NSApp nextEventMatchingMask:~0UL untilDate:nil inMode:nil dequeue:YES];
  return 0;
}

int probe_frame_height(void) { return (int)[g_window frame].size.height; }
int probe_content_width(void) { return (int)[[g_window contentView] frame].size.width; }
int probe_content_height(void) { return (int)[[g_window contentView] frame].size.height; }
int probe_is_key(void) { return [g_window isKeyWindow]; }
int probe_view_has_window(void) { return [[g_window contentView] window] == g_window; }
int probe_first_responder_is_view(void) { return [g_window firstResponder] == [g_window contentView]; }
int probe_mouse_downs(void) { return g_down; }
int probe_mouse_x(void) { return (int)g_x; }
int probe_mouse_y(void) { return (int)g_y; }
int probe_key_total(void) { return g_key; }
int probe_scroll_total(void) { return g_scroll; }
int probe_resizes(void) { return g_resize; }

int probe_view_conversion(void) {
  NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{10, 20}, {200, 100}}];
  NSView* child = [[NSView alloc] initWithFrame:(NSRect){{5, 7}, {50, 50}}];
  [parent addSubview:child];
  NSPoint p = [child convertPoint:(NSPoint){1, 2} toView:parent];
  NSPoint q = [child convertPoint:(NSPoint){100, 100} fromView:parent];
  return (int)p.x + 10 * (int)p.y + 100 * ((int)q.x == 95 && (int)q.y == 93) + 1000 * ([child superview] == parent);
}

int probe_screen_width(void) { return (int)[[NSScreen mainScreen] frame].size.width; }

int main(void) { return 0; }
