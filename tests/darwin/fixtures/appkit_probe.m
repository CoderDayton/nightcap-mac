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

// A text view subclass that forwards keys to super and is its own delegate,
// as RobloxPlayer's InputMethodHandler is.
@interface NSString : NSObject
- (NSUInteger)length;
- (unsigned short)characterAtIndex:(NSUInteger)index;
@end
@interface NSTextView : NSView
- (void)setDelegate:(id)delegate;
- (id)string;
- (void)setString:(id)string;
- (void)keyDown:(id)event;
@end
@interface NSWindow (Responder)
- (BOOL)makeFirstResponder:(id)responder;
@end

static int g_selection_changes;
static id g_editor;

@interface Editor : NSTextView
@end
@implementation Editor
- (void)keyDown:(id)event {
  [super keyDown:event];
}
- (void)textViewDidChangeSelection:(id)notification {
  g_selection_changes++;
}
@end

int probe_editor_setup(void) {
  g_editor = [[Editor alloc] initWithFrame:(NSRect){{0, 0}, {100, 20}}];
  [g_editor setDelegate:g_editor];
  [[g_window contentView] addSubview:g_editor];
  return [g_window makeFirstResponder:g_editor];
}
int probe_editor_selection_changes(void) { return g_selection_changes; }
// The text as up to four characters packed into one int, one byte each.
int probe_editor_text(void) {
  id text = [g_editor string];
  int packed = 0;
  for (NSUInteger i = 0; i < [text length] && i < 4; ++i) packed = packed * 256 + [text characterAtIndex:i];
  return packed;
}
// The view setup RobloxOgreView does, plus a layer tree and the media clock.
@interface CALayer : NSObject
+ (id)layer;
- (void)setContentsScale:(double)scale;
- (double)contentsScale;
- (void)setOpaque:(BOOL)opaque;
- (BOOL)isOpaque;
- (NSPoint)anchorPoint;
- (void)addSublayer:(id)layer;
- (void)removeFromSuperlayer;
- (id)superlayer;
- (id)sublayers;
@end
@interface NSView (Layer)
- (void)setLayer:(id)layer;
- (id)layer;
@end
@interface NSArray : NSObject
- (NSUInteger)count;
@end
@interface CAMediaTimingFunction : NSObject
+ (id)functionWithName:(id)name;
@end
typedef struct {
  float minimum, maximum, preferred;
} CAFrameRateRange;
extern double CACurrentMediaTime(void);
extern CAFrameRateRange CAFrameRateRangeMake(float minimum, float maximum, float preferred);
extern id kCAMediaTimingFunctionEaseOut;

int probe_layer(void) {
  NSView* view = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
  [view setLayer:[CALayer layer]];
  CALayer* root = [view layer];
  [root setContentsScale:2.0];
  CALayer* child = [CALayer layer];
  [child setOpaque:YES];
  [root addSublayer:child];
  const int linked = [child superlayer] == root && [[root sublayers] count] == 1;
  [child removeFromSuperlayer];
  const int unlinked = [child superlayer] == nil && [root sublayers] == nil;
  const double t0 = CACurrentMediaTime();
  const double t1 = CACurrentMediaTime();
  const CAFrameRateRange range = CAFrameRateRangeMake(30, 120, 60);
  return (root != nil) + 2 * ([root contentsScale] == 2.0) + 4 * [child isOpaque] + 8 * ([root anchorPoint].x == 0.5) +
         16 * (linked && unlinked) + 32 * (t0 > 0 && t1 >= t0) +
         64 * (range.minimum == 30 && range.maximum == 120 && range.preferred == 60 &&
               [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseOut] != nil);
}

int probe_editor_clear(void) {
  [g_editor setString:nil];
  return (int)[[g_editor string] length];
}

int main(void) { return 0; }
