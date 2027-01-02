// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
+ (id)new;
- (id)init;
- (id)methodSignatureForSelector:(SEL)selector;
@end

@interface NSInvocation : NSObject
+ (id)invocationWithMethodSignature:(id)signature;
- (void)setTarget:(id)target;
- (void)setSelector:(SEL)selector;
- (void)setArgument:(void*)value atIndex:(NSInteger)index;
- (void)getReturnValue:(void*)value;
- (void)invoke;
@end

@interface NSEvent : NSObject
+ (double)doubleClickInterval;
- (NSPoint)locationInWindow;
- (id)trackingArea;
- (unsigned short)keyCode;
- (id)characters;
- (double)scrollingDeltaY;
- (double)deltaX;
- (BOOL)hasPreciseScrollingDeltas;
- (long)type;
- (id)window;
- (long)clickCount;
+ (id)mouseEventWithType:(unsigned long)type
                location:(NSPoint)location
           modifierFlags:(unsigned long)flags
               timestamp:(double)timestamp
            windowNumber:(long)windowNumber
                 context:(id)context
             eventNumber:(long)eventNumber
              clickCount:(long)clickCount
                pressure:(float)pressure;
+ (id)otherEventWithType:(unsigned long)type
                location:(NSPoint)location
           modifierFlags:(unsigned long)flags
               timestamp:(double)timestamp
            windowNumber:(long)windowNumber
                 context:(id)context
                 subtype:(short)subtype
                   data1:(long)data1
                   data2:(long)data2;
- (short)subtype;
- (long)data1;
- (long)data2;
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
- (NSSize)convertSizeToBacking:(NSSize)size;
- (void)setHidden:(BOOL)hidden;
- (BOOL)isHidden;
- (id)window;
- (id)superview;
- (void)setAutoresizingMask:(NSUInteger)mask;
- (void)addTrackingArea:(id)area;
- (void)removeTrackingArea:(id)area;
- (void)addCursorRect:(NSRect)rect cursor:(id)cursor;
- (void)discardCursorRects;
@end

@interface NSImage : NSObject
- (id)initWithSize:(NSSize)size;
- (void)release;
@end

@interface NSCursor : NSObject
+ (id)currentCursor;
+ (id)arrowCursor;
+ (id)openHandCursor;
+ (id)closedHandCursor;
+ (id)resizeUpDownCursor;
+ (id)_windowResizeEastWestCursor;
- (id)initWithImage:(id)image hotSpot:(NSPoint)hot;
- (void)set;
@end

@interface NSTrackingArea : NSObject
- (id)initWithRect:(NSRect)rect options:(NSUInteger)options owner:(id)owner userInfo:(id)info;
@end

@interface NSWindow : NSResponder
- (id)initWithContentRect:(NSRect)rect styleMask:(NSUInteger)style backing:(NSUInteger)backing defer:(BOOL)defer;
- (NSRect)frame;
- (id)contentView;
- (void)setContentView:(id)view;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)setDelegate:(id)delegate;
- (NSInteger)windowNumber;
- (BOOL)isZoomed;
- (BOOL)isKeyWindow;
- (id)firstResponder;
- (void)setTitle:(id)title;
- (void)invalidateCursorRectsForView:(id)view;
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

static int g_key_character;
static int first_character(id text);
static int g_down, g_key, g_scroll, g_resize, g_moved_dx, g_precise_scrolls, g_entered, g_exited, g_tracking_updates,
    g_pastes;
static id g_tracking;
static id g_rect_cursor;
static double g_x, g_y, g_moved_x, g_moved_y;
static NSPoint g_entered_at;
static id g_window;
static int g_view_moves, g_tracker_moves;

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
    g_key_character = first_character([event characters]);
}
- (void)paste:(id)sender {
    g_pastes++;
}
- (void)scrollWheel:(id)event {
    g_scroll += (int)[event scrollingDeltaY];
    g_precise_scrolls += [event hasPreciseScrollingDeltas] ? 1 : 0;
}
- (void)updateTrackingAreas {
    g_tracking_updates++;
}
- (void)resetCursorRects {
    [self discardCursorRects];
    if (g_rect_cursor != nil) [self addCursorRect:[self bounds] cursor:g_rect_cursor];
}
- (void)mouseEntered:(id)event {
    if ([event trackingArea] == g_tracking) g_entered++;
    g_entered_at = [event locationInWindow];
}
- (void)mouseExited:(id)event {
    if ([event trackingArea] == g_tracking) g_exited++;
}
- (void)mouseMoved:(id)event {
    NSPoint p = [event locationInWindow];
    g_view_moves++;
    g_moved_x = p.x;
    g_moved_y = p.y;
    g_moved_dx += (int)(float)[event deltaX];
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
    g_window = [[NSWindow alloc] initWithContentRect:(NSRect) { {50, 50}, {400, 300} }
                                           styleMask:(1 | 2 | 8)
                                             backing:2
                                               defer:NO];
    Counter* view = [[Counter alloc] initWithFrame:(NSRect){{0, 0}, {400, 300}}];
    [g_window setContentView:view];
    [g_window setDelegate:[Watcher new]];
    [g_window makeKeyAndOrderFront:nil];
    return (int)[g_window windowNumber];
}

// Qt's backing store probes the window for a private method, then sets its argument by index.
int probe_unimplemented_method_takes_arguments(void) {
    SEL selector = @selector(_intersectBottomCornersWithRect:);
    id signature = [g_window methodSignatureForSelector:selector];
    if (signature == nil) return -1;
    id invocation = [NSInvocation invocationWithMethodSignature:signature];
    [invocation setTarget:g_window];
    [invocation setSelector:selector];
    NSRect rect = {{0, 0}, {400, 300}};
    [invocation setArgument:&rect atIndex:2];
    [invocation invoke];
    NSRect overlap = {{0, 0}, {0, 0}};
    [invocation getReturnValue:&overlap];
    return overlap.origin.x == 0 && overlap.size.width == 0 ? 1 : 0;
}

int probe_pump(void) {
    [NSApp nextEventMatchingMask:~0UL untilDate:nil inMode:nil dequeue:YES];
    return 0;
}

int probe_detached_backing_width(void) { return (int)[[NSView new] convertSizeToBacking:(NSSize){400, 300}].width; }
int probe_content_backing(int height) {
    NSView* view = [g_window contentView];
    NSSize size = [view convertSizeToBacking:[view bounds].size];
    return (int)(height ? size.height : size.width);
}

int probe_frame_height(void) { return (int)[g_window frame].size.height; }
int probe_content_width(void) { return (int)[[g_window contentView] frame].size.width; }
int probe_content_height(void) { return (int)[[g_window contentView] frame].size.height; }
// The content's top-left in top-down screen points, where screen mouse positions put it.
int probe_content_left(void) { return (int)[g_window frame].origin.x; }
int probe_content_top(void) {
    return (int)([[NSScreen mainScreen] frame].size.height -
                 ([g_window frame].origin.y + [[g_window contentView] frame].size.height));
}
int probe_is_key(void) { return [g_window isKeyWindow]; }
int probe_view_has_window(void) { return [[g_window contentView] window] == g_window; }
int probe_first_responder_is_view(void) { return [g_window firstResponder] == [g_window contentView]; }
int probe_mouse_downs(void) { return g_down; }
int probe_mouse_x(void) { return (int)g_x; }
int probe_mouse_y(void) { return (int)g_y; }
int probe_key_total(void) { return g_key; }
int probe_key_character(void) { return g_key_character; }
int probe_scroll_total(void) { return g_scroll; }
int probe_pastes(void) { return g_pastes; }
int probe_precise_scrolls(void) { return g_precise_scrolls; }
int probe_track(void) {
    id view = [g_window contentView];
    g_tracking = [[NSTrackingArea alloc] initWithRect:(NSRect) { {0, 0}, {400, 300} }
                                              options:(0x01 | 0x80)
                                                owner:view
                                             userInfo:nil];
    [view addTrackingArea:g_tracking];
    g_entered = g_exited = 0;
    return 0;
}
int probe_untrack(void) {
    [[g_window contentView] removeTrackingArea:g_tracking];
    return 0;
}
int probe_crossings(void) { return g_entered * 10 + g_exited; }
int probe_entered_x(void) { return (int)g_entered_at.x; }
int probe_entered_y(void) { return (int)g_entered_at.y; }
int probe_tracking_updates(void) { return g_tracking_updates; }
int probe_cursor_rect(void) {
    [[NSCursor arrowCursor] set];
    id image = [[NSImage alloc] initWithSize:(NSSize){16, 16}];
    g_rect_cursor = [[NSCursor alloc] initWithImage:image hotSpot:(NSPoint){8, 8}];
    [g_window invalidateCursorRectsForView:[g_window contentView]];
    return [NSCursor currentCursor] == g_rect_cursor;
}
int probe_moved_x(void) { return (int)g_moved_x; }
int probe_built_mouse_event(void) {
    id event = [NSEvent mouseEventWithType:1
                                  location:(NSPoint){12, 34}
                             modifierFlags:0
                                 timestamp:5
                              windowNumber:[g_window windowNumber]
                                   context:nil
                               eventNumber:0
                                clickCount:1
                                  pressure:1];
    NSPoint p = [event locationInWindow];
    return [event type] == 1 && [event window] == g_window && [event clickCount] == 1 && p.x == 12 && p.y == 34;
}
// Qt posts these to wake its event loop and carries a pointer in data1.
int probe_application_defined_event(void) {
    static int target;
    id event = [NSEvent otherEventWithType:15
                                  location:(NSPoint){0, 0}
                             modifierFlags:0
                                 timestamp:0
                              windowNumber:0
                                   context:nil
                                   subtype:3
                                     data1:(long)&target
                                     data2:-7];
    return [event type] == 15 && [event subtype] == 3 && [event data1] == (long)&target && [event data2] == -7;
}
int probe_moved_y(void) { return (int)g_moved_y; }
int probe_moved_dx(void) { return g_moved_dx; }
int probe_resizes(void) { return g_resize; }

int probe_view_conversion(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{10, 20}, {200, 100}}];
    NSView* child = [[NSView alloc] initWithFrame:(NSRect){{5, 7}, {50, 50}}];
    [parent addSubview:child];
    NSPoint p = [child convertPoint:(NSPoint){1, 2} toView:parent];
    NSPoint q = [child convertPoint:(NSPoint){100, 100} fromView:parent];
    return (int)p.x + 10 * (int)p.y + 100 * ((int)q.x == 95 && (int)q.y == 93) + 1000 * ([child superview] == parent);
}

// Subviews of the content view: one that fills it, one held to its top-right corner.
static NSView *g_fill, *g_corner;
int probe_add_subviews(void) {
    g_fill = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {400, 300}}];
    [g_fill setAutoresizingMask:2 | 16];
    g_corner = [[NSView alloc] initWithFrame:(NSRect){{300, 250}, {100, 50}}];
    [g_corner setAutoresizingMask:1 | 8];
    [[g_window contentView] addSubview:g_fill];
    [[g_window contentView] addSubview:g_corner];
    return 0;
}
int probe_fill_size(void) { return (int)[g_fill frame].size.width * 1000 + (int)[g_fill frame].size.height; }
int probe_corner_origin(void) { return (int)[g_corner frame].origin.x * 1000 + (int)[g_corner frame].origin.y; }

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
    return (root != nil) + 2 * ([root contentsScale] == 2.0) + 4 * [child isOpaque] +
           8 * ([root anchorPoint].x == 0.5) + 16 * (linked && unlinked) + 32 * (t0 > 0 && t1 >= t0) +
           64 * (range.minimum == 30 && range.maximum == 120 && range.preferred == 60 &&
                 [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseOut] != nil);
}

// RBXDisplayRefreshRateObserver watches its view's window this way.
@interface NSObject (KVO)
- (void)addObserver:(id)observer forKeyPath:(id)path options:(NSUInteger)options context:(void*)context;
- (void)removeObserver:(id)observer forKeyPath:(id)path;
- (BOOL)isEqual:(id)other;
@end
@interface NSDictionary : NSObject
- (id)objectForKey:(id)key;
@end
@interface NSView (Detach)
- (void)removeFromSuperview;
@end

@interface NSObject (Memory)
- (void)release;
- (void)dealloc;
@end
static int g_focusable_freed;
@interface Focusable : NSView
@end
@implementation Focusable
- (BOOL)acceptsFirstResponder {
    return YES;
}
- (void)dealloc {
    g_focusable_freed++;
    [super dealloc];
}
@end
static Focusable* focused_view(NSWindow* window) {
    Focusable* view = [[Focusable alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
    [[window contentView] addSubview:view];
    return [window makeFirstResponder:view] ? view : nil;
}
int probe_first_responder_freed(void) {
    Focusable* view = focused_view(g_window);
    [view removeFromSuperview];
    [view release];
    return g_focusable_freed == 1 && [g_window firstResponder] == g_window &&
           [g_window makeFirstResponder:[g_window contentView]];
}
int probe_first_responder_removed(void) {
    Focusable* view = focused_view(g_window);
    [[g_window contentView] addSubview:view];
    int kept = [g_window firstResponder] == view;
    [view removeFromSuperview];
    int dropped = [g_window firstResponder] == g_window;
    [view release];
    return kept * 10 + dropped;
}
@interface FocusTaker : Focusable
@end
@implementation FocusTaker
- (void)viewDidMoveToWindow {
    [[self window] makeFirstResponder:self];
}
@end
int probe_first_responder_taken_in_a_move(void) {
    FocusTaker* taker = [[FocusTaker alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
    [[g_window contentView] addSubview:taker];
    Focusable* holder = focused_view(g_window);
    int held = [g_window firstResponder] == holder;
    [[g_window contentView] addSubview:taker];
    int taken = [g_window firstResponder] == taker;
    [g_window makeFirstResponder:[g_window contentView]];
    [taker removeFromSuperview];
    [taker release];
    [holder removeFromSuperview];
    [holder release];
    return held * 10 + taken;
}
int probe_first_responder_outlives_window(void) {
    NSWindow* window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:0 backing:2 defer:NO];
    [window setContentView:[[NSView alloc] initWithFrame:(NSRect){{0, 0}, {50, 50}}]];
    Focusable* view = focused_view(window);
    [view removeFromSuperview];
    [window release];
    [view release];
    return g_focusable_freed == 2;
}
int probe_views_outlive_window(void) {
    NSWindow* window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:0 backing:2 defer:NO];
    NSView* content = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {50, 50}}];
    NSView* child = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
    [content addSubview:child];
    [window setContentView:content];
    if ([content window] != window || [child window] != window) return -1;
    [window release];
    const int cleared = [content window] == nil && [child window] == nil;
    [content release];
    [child release];
    return cleared;
}

static int g_window_changes, g_window_matches;

@interface WindowWatcher : NSObject
@end
@implementation WindowWatcher
- (void)observeValueForKeyPath:(id)path ofObject:(id)object change:(id)change context:(void*)context {
    g_window_changes++;
    if ([path isEqual:@"window"] && context == (void*)7 && [change objectForKey:@"new"] == g_window) g_window_matches++;
}
@end

int probe_window_observed(void) {
    NSView* view = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
    WindowWatcher* watcher = [WindowWatcher new];
    [view addObserver:watcher forKeyPath:@"window" options:1 context:(void*)7];
    [[g_window contentView] addSubview:view];
    const int joined = g_window_changes == 1 && g_window_matches == 1;
    [view removeObserver:watcher forKeyPath:@"window"];
    [view removeFromSuperview];
    return joined + 2 * (g_window_changes == 1);
}

int probe_editor_clear(void) {
    [g_editor setString:nil];
    return (int)[[g_editor string] length];
}

@interface NSURL : NSObject
- (id)absoluteString;
@end
@interface NSArray (Links)
- (id)firstObject;
@end
@interface NSApplication (Launch)
- (void)setDelegate:(id)delegate;
- (void)finishLaunching;
@end

static int g_launch_step, g_will_at, g_open_at, g_did_at, g_opened, g_last_link_length;

@interface LaunchDelegate : NSObject
@end
@implementation LaunchDelegate
- (void)applicationWillFinishLaunching:(id)notification {
    g_will_at = ++g_launch_step;
}
- (void)application:(id)app openURLs:(id)urls {
    g_open_at = ++g_launch_step;
    g_opened += (int)[urls count];
    g_last_link_length = (int)[[[urls firstObject] absoluteString] length];
}
- (void)application:(id)app openFiles:(id)paths {
    g_open_at = ++g_launch_step;
    g_opened += (int)[paths count];
    g_last_link_length = (int)[(NSString*)[paths firstObject] length];
}
- (void)applicationDidFinishLaunching:(id)notification {
    g_did_at = ++g_launch_step;
}
@end

int probe_launch(void) {
    g_launch_step = g_will_at = g_open_at = g_did_at = g_opened = g_last_link_length = 0;
    [NSApp setDelegate:[LaunchDelegate new]];
    [NSApp finishLaunching];
    return g_will_at * 100 + g_open_at * 10 + g_did_at;
}

@interface NSAppleEventDescriptor : NSObject
- (NSAppleEventDescriptor*)paramDescriptorForKeyword:(unsigned)keyword;
- (NSString*)stringValue;
@end
@interface NSAppleEventManager : NSObject
+ (NSAppleEventManager*)sharedAppleEventManager;
- (void)setEventHandler:(id)handler andSelector:(SEL)action forEventClass:(unsigned)type andEventID:(unsigned)event;
- (void)removeEventHandlerForEventClass:(unsigned)type andEventID:(unsigned)event;
@end

@interface NSBundle : NSObject
+ (NSBundle*)mainBundle;
- (NSString*)bundleIdentifier;
@end
@interface NSRunningApplication : NSObject
+ (id)runningApplicationsWithBundleIdentifier:(NSString*)identifier;
- (int)processIdentifier;
@end

int probe_running_self(void) {
    id running = [NSRunningApplication runningApplicationsWithBundleIdentifier:[[NSBundle mainBundle] bundleIdentifier]];
    return [running count] == 1 ? [[running firstObject] processIdentifier] : -(int)[running count];
}

@interface EventDelegate : NSObject
@end
@implementation EventDelegate
- (void)applicationWillFinishLaunching:(id)notification {
    g_will_at = ++g_launch_step;
    [[NSAppleEventManager sharedAppleEventManager] setEventHandler:self
                                                       andSelector:@selector(getUrl:withReplyEvent:)
                                                     forEventClass:'GURL'
                                                        andEventID:'GURL'];
}
- (void)getUrl:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply {
    g_open_at = ++g_launch_step;
    g_opened++;
    g_last_link_length = (int)[[[event paramDescriptorForKeyword:'----'] stringValue] length];
}
- (void)applicationDidFinishLaunching:(id)notification {
    g_did_at = ++g_launch_step;
}
@end

int probe_launch_events(void) {
    g_launch_step = g_will_at = g_open_at = g_did_at = g_opened = g_last_link_length = 0;
    [NSApp setDelegate:[EventDelegate new]];
    [NSApp finishLaunching];
    return g_will_at * 100 + g_open_at * 10 + g_did_at;
}
int probe_forget_events(void) {
    [[NSAppleEventManager sharedAppleEventManager] removeEventHandlerForEventClass:'GURL' andEventID:'GURL'];
    return 0;
}

static int g_became_active, g_resigned_active;

@interface NSApplication (Activity)
- (void)activateIgnoringOtherApps:(BOOL)flag;
- (BOOL)isActive;
@end

@interface ActivityDelegate : NSObject
@end
@implementation ActivityDelegate
- (void)applicationDidBecomeActive:(id)notification {
    g_became_active++;
}
- (void)applicationDidResignActive:(id)notification {
    g_resigned_active++;
}
@end

int probe_activity_setup(void) {
    [NSApp setDelegate:[ActivityDelegate new]];
    [NSApp activateIgnoringOtherApps:YES];
    g_became_active = g_resigned_active = 0;
    return [NSApp isActive];
}
int probe_is_active(void) { return [NSApp isActive]; }
int probe_became_active(void) { return g_became_active; }
int probe_resigned_active(void) { return g_resigned_active; }

static int g_asked_after_last_window, g_asked_to_terminate;

@interface NSApplication (Quit)
- (id)windows;
@end
@interface NSArray (Quit)
- (id)objectAtIndex:(NSUInteger)index;
@end
@interface NSWindow (Quit)
- (void)close;
@end

@interface QuitDelegate : NSObject
@end
@implementation QuitDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(id)app {
    g_asked_after_last_window++;
    return YES;
}
- (NSInteger)applicationShouldTerminate:(id)app {
    g_asked_to_terminate++;
    return 0;
}
@end

int probe_quit_setup(void) {
    [NSApp setDelegate:[QuitDelegate new]];
    [NSApp finishLaunching];
    g_asked_after_last_window = g_asked_to_terminate = 0;
    return 1;
}

int probe_close_every_window(void) {
    probe_quit_setup();
    id windows = [NSApp windows];
    NSUInteger count = [windows count];
    for (NSUInteger i = 0; i < count; ++i) [[windows objectAtIndex:i] close];
    return (int)count;
}

int probe_close_a_second_window(void) {
    probe_quit_setup();
    id second = [[NSWindow alloc] initWithContentRect:(NSRect) { {0, 0}, {100, 100} } styleMask:1 backing:2 defer:NO];
    [second makeKeyAndOrderFront:nil];
    [second close];
    return 1;
}

int probe_asked_after_last_window(void) { return g_asked_after_last_window; }
int probe_asked_to_terminate(void) { return g_asked_to_terminate; }

int probe_links_opened(void) { return g_opened; }
int probe_last_link_length(void) { return g_last_link_length; }

@interface NSRunLoop : NSObject
+ (id)mainRunLoop;
- (void)runUntilDate:(id)date;
@end
@interface NSDate : NSObject
+ (id)dateWithTimeIntervalSinceNow:(double)seconds;
@end
@interface CADisplayLink : NSObject
- (void)addToRunLoop:(id)loop forMode:(id)mode;
- (void)invalidate;
- (double)timestamp;
- (double)targetTimestamp;
- (double)duration;
- (long)preferredFramesPerSecond;
- (void)setPreferredFramesPerSecond:(long)fps;
- (void)setPaused:(BOOL)paused;
@end
@interface NSView (DisplayLink)
- (id)displayLinkWithTarget:(id)target selector:(SEL)selector;
@end

static int g_ticks;
static int g_ordered = 1;
static double g_last_timestamp;

@interface Ticker : NSObject
@end
@implementation Ticker
- (void)tick:(CADisplayLink*)link {
    if ([link targetTimestamp] <= [link timestamp] || [link timestamp] < g_last_timestamp || [link duration] <= 0)
        g_ordered = 0;
    g_last_timestamp = [link timestamp];
    g_ticks++;
}
@end

int probe_display_link_ticks(void) {
    id view = [[NSView alloc] init];
    id ticker = [[Ticker alloc] init];
    CADisplayLink* link = [view displayLinkWithTarget:ticker selector:@selector(tick:)];
    id loop = [NSRunLoop mainRunLoop];
    [link addToRunLoop:loop forMode:@"kCFRunLoopCommonModes"];
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
    [link invalidate];
    int during = g_ticks;
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    return (during >= 5 && g_ticks == during && g_ordered) ? 1 : -during;
}

int probe_display_link_rate(void) {
    id view = [[NSView alloc] init];
    id ticker = [[Ticker alloc] init];
    CADisplayLink* link = [view displayLinkWithTarget:ticker selector:@selector(tick:)];
    if ([link preferredFramesPerSecond] != 0) return -1;
    [link setPreferredFramesPerSecond:20];
    if ([link preferredFramesPerSecond] != 20) return -2;
    id loop = [NSRunLoop mainRunLoop];
    int before = g_ticks;
    [link addToRunLoop:loop forMode:@"kCFRunLoopCommonModes"];
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
    int slowed = g_ticks - before;
    [link setPaused:YES];
    int paused_at = g_ticks;
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    [link invalidate];
    if (slowed < 3 || slowed > 8) return -100 - slowed;
    return g_ticks == paused_at ? 1 : -3;
}

@interface NSObject (Perform)
- (void)performSelector:(SEL)selector withObject:(id)object afterDelay:(double)delay;
- (void)performSelectorOnMainThread:(SEL)selector withObject:(id)object waitUntilDone:(BOOL)wait;
+ (void)cancelPreviousPerformRequestsWithTarget:(id)target;
+ (void)cancelPreviousPerformRequestsWithTarget:(id)target selector:(SEL)selector object:(id)object;
@end

static int g_performed;
static id g_performed_with;

@interface Performer : NSObject
@end
@implementation Performer
- (void)hit:(id)object {
    g_performed++;
    g_performed_with = object;
}
@end

// Qt's title bar guard defers work with afterDelay: and cancels it by target.
int probe_perform_after_delay(void) {
    id loop = [NSRunLoop mainRunLoop];
    Performer* performer = [[Performer alloc] init];
    [performer performSelector:@selector(hit:) withObject:performer afterDelay:0.01];
    if (g_performed != 0) return -1;
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    if (g_performed != 1 || g_performed_with != performer) return -2;

    [performer performSelector:@selector(hit:) withObject:nil afterDelay:0.01];
    [performer performSelector:@selector(hit:) withObject:performer afterDelay:0.01];
    [NSObject cancelPreviousPerformRequestsWithTarget:performer selector:@selector(hit:) object:nil];
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    if (g_performed != 2 || g_performed_with != performer) return -3;

    [performer performSelector:@selector(hit:) withObject:nil afterDelay:0.01];
    [NSObject cancelPreviousPerformRequestsWithTarget:performer];
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    if (g_performed != 2) return -4;

    [performer performSelectorOnMainThread:@selector(hit:) withObject:nil waitUntilDone:YES];
    if (g_performed != 3) return -5;
    [performer performSelectorOnMainThread:@selector(hit:) withObject:nil waitUntilDone:NO];
    if (g_performed != 3) return -6;
    [loop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    return g_performed == 4 ? 1 : -7;
}

@interface NSButtonCell : NSObject
- (id)controlView;
- (void)setControlView:(id)view;
- (void)setBackgroundStyle:(long)style;
- (long)backgroundStyle;
- (void)drawBezelWithFrame:(NSRect)frame inView:(id)view;
@end

// Qt's style draws native buttons through a cell attached to a view.
int probe_button_cell(void) {
    NSButtonCell* cell = [[NSButtonCell alloc] init];
    id view = [[NSView alloc] init];
    if ([cell controlView] != nil) return -1;
    [cell setControlView:view];
    [cell setBackgroundStyle:1];
    [cell drawBezelWithFrame:(NSRect){{0, 0}, {10, 10}} inView:view];
    if ([cell controlView] != view || [cell backgroundStyle] != 1) return -2;
    [cell setControlView:nil];
    return [cell controlView] == nil ? 1 : -3;
}

@interface NSColor : NSObject
+ (id)textColor;
+ (id)labelColor;
+ (id)linkColor;
+ (id)alternatingContentBackgroundColors;
- (id)colorSpaceName;
- (id)colorUsingColorSpaceName:(id)name;
- (void)getRed:(double*)red green:(double*)green blue:(double*)blue alpha:(double*)alpha;
- (id)className;
@end

// Qt turns each system color into a QColor through colorSpaceName and getRed:green:blue:alpha:.
int probe_system_colors(void) {
    double r = -1, g = -1, b = -1, a = -1;
    id text = [NSColor textColor];
    id rgb = [text colorUsingColorSpaceName:[text colorSpaceName]];
    if (rgb == nil || [text className] == nil) return -1;
    [rgb getRed:&r green:&g blue:&b alpha:&a];
    if (r != 0 || g != 0 || b != 0 || a != 1) return -2;
    [[NSColor labelColor] getRed:&r green:&g blue:&b alpha:&a];
    if (a <= 0 || a >= 1) return -3;
    [[NSColor linkColor] getRed:&r green:&g blue:&b alpha:&a];
    if (b <= r) return -4;
    return [[NSColor alternatingContentBackgroundColors] count] == 2 ? 1 : -5;
}

@interface NSView (HitTest)
- (id)hitTest:(NSPoint)point;
- (id)trackingAreas;
@end

int probe_hit_test(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    NSView* child = [[NSView alloc] initWithFrame:(NSRect){{10, 10}, {20, 20}}];
    NSView* inner = [[NSView alloc] initWithFrame:(NSRect){{5, 5}, {5, 5}}];
    [parent addSubview:child];
    [child addSubview:inner];
    if ([parent hitTest:(NSPoint){12, 12}] != child) return -1;
    if ([parent hitTest:(NSPoint){16, 16}] != inner) return -2;
    if ([parent hitTest:(NSPoint){50, 50}] != parent) return -3;
    if ([parent hitTest:(NSPoint){150, 150}] != nil) return -4;
    [child setHidden:YES];
    if ([parent hitTest:(NSPoint){16, 16}] != parent) return -5;
    id area = [[NSTrackingArea alloc] initWithRect:(NSRect){{0, 0}, {1, 1}} options:0 owner:parent userInfo:nil];
    [parent addTrackingArea:area];
    return [[parent trackingAreas] count] == 1 ? 1 : -6;
}

// Studio's title bar overlay covers the window and declines clicks outside its drag strip.
static int g_overlay_downs;
@interface Declining : NSView
@end
@implementation Declining
- (id)hitTest:(NSPoint)point {
    return nil;
}
- (void)mouseDown:(id)event {
    g_overlay_downs++;
}
@end

int probe_add_declining_overlay(void) {
    NSView* content = [g_window contentView];
    [content addSubview:[[Declining alloc] initWithFrame:[content bounds]]];
    return 1;
}
int probe_overlay_downs(void) { return g_overlay_downs; }

static int g_qt_downs;
@interface QNSView : NSView
@end
@implementation QNSView
- (void)mouseDown:(id)event {
    g_qt_downs++;
}
@end
// Studio's RBXCaptionDragOverlay keeps the presses on the empty parts of its title bar from Qt.
@interface CaptionOverlay : NSView
@end
@implementation CaptionOverlay
- (void)mouseDown:(id)event {
    g_overlay_downs++;
}
@end

int probe_add_caption_overlay(void) {
    g_overlay_downs = g_qt_downs = 0;
    NSView* content = [g_window contentView];
    QNSView* qt = [[QNSView alloc] initWithFrame:[content bounds]];
    [content addSubview:qt];
    [qt addSubview:[[CaptionOverlay alloc] initWithFrame:[qt bounds]]];
    return 1;
}
int probe_qt_downs(void) { return g_qt_downs; }

@interface Flipped : NSView
@end
@implementation Flipped
- (BOOL)isFlipped {
    return YES;
}
@end

// A flipped view counts y down from its top edge.
int probe_flipped_conversion(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {200, 300}}];
    Flipped* flipped = [[Flipped alloc] initWithFrame:(NSRect){{0, 200}, {100, 100}}];
    NSView* corner = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {20, 20}}];
    [parent addSubview:flipped];
    [flipped addSubview:corner];
    NSPoint up = [flipped convertPoint:(NSPoint){10, 10} toView:parent];
    if (up.x != 10 || up.y != 290) return -1;
    NSPoint down = [flipped convertPoint:(NSPoint){10, 290} fromView:parent];
    if (down.x != 10 || down.y != 10) return -2;
    if ([parent hitTest:(NSPoint){5, 295}] != corner) return -3;
    return [parent hitTest:(NSPoint){5, 205}] == flipped ? 1 : -4;
}

@interface NSWindow (State)
- (long)depthLimit;
- (void)setDepthLimit:(long)limit;
- (void)setDocumentEdited:(BOOL)edited;
- (BOOL)isDocumentEdited;
- (void)setTitleWithRepresentedFilename:(id)path;
- (id)title;
- (BOOL)isSheet;
- (id)toolbar;
@end

// Studio's document windows set these as files open and change.
int probe_window_state(void) {
    NSWindow* window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {100, 100}}
                                                   styleMask:1
                                                     backing:2
                                                       defer:NO];
    if ([window depthLimit] != 0x208) return -1;
    [window setDepthLimit:0x210];
    if ([window depthLimit] != 0x210) return -2;
    [window setDocumentEdited:YES];
    if (![window isDocumentEdited] || [window isSheet] || [window toolbar] != nil) return -3;
    [window setTitleWithRepresentedFilename:@"/home/user/place.rbxl"];
    return [[window title] length] == 10 && [[window title] characterAtIndex:0] == 'p' ? 1 : -4;
}

@interface NSWindow (StyleMask)
- (void)setStyleMask:(NSUInteger)mask;
- (void)setContentMinSize:(NSSize)size;
- (void)setContentMaxSize:(NSSize)size;
- (NSUInteger)styleMask;
- (void)toggleFullScreen:(id)sender;
- (NSRect)contentRectForFrameRect:(NSRect)frame;
@end

// Studio draws its own title bar in a full-size content view that fills the frame.
int probe_full_size_content_view(void) {
    NSWindow* window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {200, 100}}
                                                   styleMask:1
                                                     backing:2
                                                       defer:NO];
    [window setContentView:[[NSView alloc] initWithFrame:(NSRect){{0, 0}, {200, 100}}]];
    const double titled = [window frame].size.height;
    if ([[window contentView] frame].size.height != 100 || titled <= 100) return -1;
    [window setStyleMask:1 | (1 << 15)];
    if ([window frame].size.height != titled) return -2;
    if ([[window contentView] frame].size.height != titled) return -3;
    return [window contentRectForFrameRect:[window frame]].size.height == titled ? 1 : -4;
}

static NSWindow* g_zoom_window;
int probe_open_zoom_window(void) {
    g_zoom_window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {200, 100}}
                                                styleMask:1 | 8
                                                  backing:2
                                                    defer:NO];
    return (int)[g_zoom_window windowNumber];
}
int probe_zoom_window_is_zoomed(void) { return [g_zoom_window isZoomed] ? 1 : 0; }

@interface NSScroller : NSView
- (void)setFloatValue:(float)value;
- (float)floatValue;
- (void)setKnobProportion:(double)proportion;
- (NSRect)rectForPart:(NSUInteger)part;
- (void)drawKnobSlotInRect:(NSRect)rect highlight:(BOOL)highlight;
- (void)drawKnob;
@end
@interface NSGraphicsContext : NSObject
+ (void)setCurrentContext:(id)context;
+ (id)graphicsContextWithCGContext:(id)context flipped:(BOOL)flipped;
@end
extern id CGColorSpaceCreateWithName(id name);
extern const id kCGColorSpaceSRGB;
extern id CGBitmapContextCreate(void* data, NSUInteger width, NSUInteger height, NSUInteger bits, NSUInteger row,
                                id space, unsigned info);

static int same_rect(NSRect r, double x, double y, double w, double h) {
    return r.origin.x == x && r.origin.y == y && r.size.width == w && r.size.height == h;
}
// Sets a scroll bar up as Qt's Mac style does: made at a stock size, then given its frame, value and proportion.
static NSScroller* make_scroller(NSRect stock, NSRect frame) {
    NSScroller* bar = [[NSScroller alloc] initWithFrame:stock];
    [bar setFrame:frame];
    [bar setFloatValue:0.5f];
    [bar setKnobProportion:0.25];
    return bar;
}
int probe_scroller_parts(void) {
    NSScroller* down = make_scroller((NSRect){{0, 0}, {20, 200}}, (NSRect){{0, 0}, {15, 400}});
    NSScroller* across = make_scroller((NSRect){{0, 0}, {200, 20}}, (NSRect){{0, 0}, {400, 15}});
    int ok = [down floatValue] == 0.5f;
    ok += 2 * same_rect([down rectForPart:2], 0, 150, 15, 100);
    ok += 4 * same_rect([down rectForPart:1], 0, 0, 15, 150);
    ok += 8 * same_rect([down rectForPart:3], 0, 250, 15, 150);
    ok += 16 * same_rect([down rectForPart:6], 0, 0, 15, 400);
    ok += 32 * same_rect([across rectForPart:2], 150, 0, 100, 15);
    [down setKnobProportion:0.001];
    ok += 64 * same_rect([down rectForPart:2], 0, 190, 15, 20);
    return ok;
}
// Alpha of the knob's middle, then of the bare track, in one number.
int probe_scroller_drawing(void) {
    static unsigned pixels[15 * 400];
    id space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    id context = CGBitmapContextCreate(pixels, 15, 400, 8, 15 * 4, space, 2 | (2 << 12));
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:context flipped:0]];
    NSScroller* bar = make_scroller((NSRect){{0, 0}, {20, 200}}, (NSRect){{0, 0}, {15, 400}});
    [bar drawKnobSlotInRect:[bar rectForPart:6] highlight:0];
    [bar drawKnob];
    [NSGraphicsContext setCurrentContext:nil];
    return (int)(pixels[15 * 200 + 7] >> 24) * 1000 + (int)(pixels[15 * 20 + 7] >> 24);
}

@interface NSWindow (Zoom)
- (void)zoom:(id)sender;
@end
static int g_width_at_maximize;
@interface ZoomWatcher : NSObject
@end
@implementation ZoomWatcher
- (void)windowDidResize:(id)notification {
    if (g_width_at_maximize == 0 && [g_zoom_window isZoomed])
        g_width_at_maximize = (int)[g_zoom_window frame].size.width;
}
@end
void probe_watch_zoom_window(void) {
    g_width_at_maximize = 0;
    [g_zoom_window setDelegate:[ZoomWatcher new]];
}
int probe_width_at_maximize(void) { return g_width_at_maximize; }
int probe_zoom_covering_window(void) {
    g_zoom_window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {1920, 1000}}
                                                styleMask:1 | 8
                                                  backing:2
                                                    defer:NO];
    [g_zoom_window zoom:0];
    return (int)[g_zoom_window windowNumber];
}

@interface NSWindow (Popups)
- (void)setLevel:(NSInteger)level;
- (void)setIgnoresMouseEvents:(BOOL)ignores;
+ (NSInteger)windowNumberAtPoint:(NSPoint)point belowWindowWithWindowNumber:(NSInteger)number;
- (void)orderFront:(id)sender;
- (void)orderOut:(id)sender;
@end

static int g_popup_moves, g_popup_closes;
@interface PopupWatcher : NSObject
@end
@implementation PopupWatcher
- (void)windowDidMove:(id)note {
    (void)note;
    ++g_popup_moves;
}
- (BOOL)windowShouldClose:(id)window {
    (void)window;
    ++g_popup_closes;
    return YES;
}
@end

// Qt gives its frameless windows a miniaturizable style.
static NSWindow* make_popup(NSRect rect, NSInteger level) {
    NSWindow* window = [[NSWindow alloc] initWithContentRect:rect styleMask:4 backing:2 defer:NO];
    [window setLevel:level];
    [window setDelegate:[PopupWatcher new]];
    return window;
}
static NSWindow *g_menu, *g_submenu, *g_tooltip, *g_panel, *g_looks;

static int g_panel_keys;
@interface ToolPanel : NSWindow
@end
@implementation ToolPanel
- (BOOL)canBecomeKeyWindow {
    return YES;
}
- (void)keyDown:(id)event {
    (void)event;
    ++g_panel_keys;
}
@end
// As Qt opens a frameless Qt::Tool window: a utility style at the floating level.
int probe_open_tool_panel(void) {
    g_panel_keys = g_popup_closes = 0;
    g_panel = [[ToolPanel alloc] initWithContentRect:(NSRect){{70, 250}, {100, 80}} styleMask:20 backing:2 defer:NO];
    [g_panel setLevel:3];
    [g_panel setDelegate:[PopupWatcher new]];
    [g_panel makeKeyAndOrderFront:nil];
    return (int)[g_panel windowNumber];
}
// Left, bottom, width and height.
int probe_panel_frame(int side) {
    const NSRect frame = [g_panel frame];
    const double sides[] = {frame.origin.x, frame.origin.y, frame.size.width, frame.size.height};
    return (int)sides[side];
}
int probe_hide_tool_panel(void) {
    [g_panel orderOut:nil];
    return 0;
}
int probe_tool_panel_is_key(void) { return [g_panel isKeyWindow] ? 1 : 0; }
int probe_tool_panel_keys(void) { return g_panel_keys; }

@interface NSEvent (FromCG)
+ (id)eventWithCGEvent:(void*)event;
- (void*)CGEvent;
- (unsigned long)modifierFlags;
@end
@interface NSWindow (Drag)
- (void)makeKeyWindow;
- (void)performWindowDragWithEvent:(id)event;
@end
extern void* CGEventCreateMouseEvent(void* source, unsigned type, NSPoint location, unsigned button);
extern long long CGEventGetIntegerValueField(void* event, unsigned field);
extern NSPoint CGEventGetLocation(void* event);
extern void CFRelease(const void* object);

// As Qtitan floats a dock panel: a titled Qt::Tool window that draws its own title bar, made key before it shows.
int probe_open_floating_panel(void) {
    g_popup_moves = 0;
    g_panel = [[ToolPanel alloc] initWithContentRect:(NSRect){{70, 250}, {100, 80}} styleMask:25 backing:2 defer:NO];
    [g_panel setLevel:3];
    [g_panel setDelegate:[PopupWatcher new]];
    [g_panel setStyleMask:25 | (1 << 15)];
    [g_panel setContentMinSize:(NSSize){90, 70}];
    [g_panel makeKeyWindow];
    [g_panel makeKeyAndOrderFront:nil];
    return (int)[g_panel windowNumber];
}
int probe_drag_floating_panel(void) {
    void* press = CGEventCreateMouseEvent(0, 1, (NSPoint){100, 800}, 0);
    id event = [NSEvent eventWithCGEvent:press];
    NSPoint at = [event locationInWindow];
    [g_panel performWindowDragWithEvent:event];
    CFRelease(press);
    return [event type] == 1 && [event window] == nil && at.x == 100 && at.y == 1080 - 800;
}
// Studio asks each press which process made it: none, for real hardware.
int probe_event_to_cg(void) {
    id event = [NSEvent mouseEventWithType:1
                                  location:(NSPoint){10, 20}
                             modifierFlags:1 << 17
                                 timestamp:0
                              windowNumber:[g_panel windowNumber]
                                   context:nil
                               eventNumber:0
                                clickCount:2
                                  pressure:1];
    void* press = [event CGEvent];
    const NSRect frame = [g_panel frame];
    const NSPoint at = CGEventGetLocation(press);
    return press != 0 && CGEventGetIntegerValueField(press, 41) == 0 && CGEventGetIntegerValueField(press, 1) == 2 &&
           at.x == frame.origin.x + 10 && at.y == 1080 - (frame.origin.y + 20) &&
           [[NSEvent eventWithCGEvent:press] type] == 1 && [[NSEvent eventWithCGEvent:press] modifierFlags] == 1 << 17;
}
int probe_open_menu(void) {
    g_popup_moves = g_popup_closes = 0;
    g_menu = make_popup((NSRect){{70, 250}, {100, 80}}, 101);
    [g_menu makeKeyAndOrderFront:nil];
    return (int)[g_menu windowNumber];
}
int probe_open_submenu(void) {
    g_submenu = make_popup((NSRect){{170, 240}, {60, 70}}, 101);
    [g_submenu orderFront:nil];
    return (int)[g_submenu windowNumber];
}
static int open_at_tooltip_level(BOOL ignores_mouse) {
    g_tooltip = make_popup((NSRect){{300, 60}, {50, 20}}, 1000);
    [g_tooltip setIgnoresMouseEvents:ignores_mouse];
    [g_tooltip orderFront:nil];
    return (int)[g_tooltip windowNumber];
}
int probe_open_tooltip(void) { return open_at_tooltip_level(YES); }
// As Studio opens its File menu: a Qt::ToolTip window with items to click.
int probe_open_popover(void) { return open_at_tooltip_level(NO); }
@interface CAMetalLayer : CALayer
- (void)setOpaque:(BOOL)opaque;
@end
// The Metal layer of the popover's view, or of the main window's when `popover` is 0.
void* probe_metal_layer(int popover) {
    NSView* view = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {50, 20}}];
    if (popover) {
        [g_tooltip setContentView:view];
    } else {
        [[g_window contentView] addSubview:view];
    }
    [view setLayer:[CAMetalLayer layer]];
    return [view layer];
}
// As Qt's views count themselves drawn.
static int g_layer_displays, g_layer_hides;
@interface LayerView : NSView
@end
@implementation LayerView
- (void)displayLayer:(id)layer {
    if (layer == [self layer]) ++g_layer_displays;
}
- (void)viewDidHide {
    ++g_layer_hides;
}
@end
static NSView *g_layer_pane, *g_layer_view;
int probe_layer_view(void) {
    g_layer_displays = g_layer_hides = 0;
    g_layer_pane = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {80, 60}}];
    g_layer_view = [[LayerView alloc] initWithFrame:(NSRect){{10, 10}, {50, 20}}];
    [g_layer_view setLayer:[CAMetalLayer layer]];
    [g_layer_pane addSubview:g_layer_view];
    [[g_window contentView] addSubview:g_layer_pane];
    return 0;
}
int probe_layer_displays(void) { return g_layer_displays; }
int probe_layer_hides(void) { return g_layer_hides; }
int probe_layer_mark(void) {
    [(id)g_layer_view setNeedsDisplay:YES];
    return 0;
}
int probe_layer_resize(void) {
    [(id)g_layer_view setFrame:(NSRect){{10, 10}, {60, 30}}];
    return 0;
}
int probe_layer_hide_pane(void) {
    [g_layer_pane setHidden:YES];
    return 0;
}
int probe_layer_show_pane(void) {
    [g_layer_pane setHidden:NO];
    return 0;
}
int probe_layer_remove(void) {
    [g_layer_pane removeFromSuperview];
    return 0;
}
void probe_metal_layer_set_opaque(void* layer, int opaque) { [(CAMetalLayer*)layer setOpaque:opaque != 0]; }
int probe_window_under_popover(void) {
    return (int)[NSWindow windowNumberAtPoint:(NSPoint){310, 70} belowWindowWithWindowNumber:0];
}
int probe_reopen_menu(void) {
    [g_menu orderOut:nil];
    [g_menu orderFront:nil];
    return (int)[g_menu windowNumber];
}
int probe_menu_number(void) { return (int)[g_menu windowNumber]; }
int probe_popup_moves(void) { return g_popup_moves; }
int probe_popup_closes(void) { return g_popup_closes; }
int probe_main_window_is_key(void) { return [g_window isKeyWindow] ? 1 : 0; }
int probe_close_main_window(void) {
    [g_window close];
    return 0;
}
int probe_close_popups(void) {
    [g_submenu close];
    [g_menu close];
    [g_tooltip close];
    [g_panel close];
    [g_looks close];
    g_submenu = g_menu = g_tooltip = g_panel = g_looks = nil;
    return 0;
}

typedef struct {
    NSUInteger location, length;
} NSRange;
@interface NSTextView (InputMethod)
- (BOOL)hasMarkedText;
- (NSRange)markedRange;
- (NSRange)selectedRange;
- (void)setEditable:(BOOL)editable;
@end

int probe_editor_length(void) { return (int)[[g_editor string] length]; }
static int first_character(id text) { return [text length] != 0 ? [text characterAtIndex:0] : 0; }
int probe_editor_char(int index) { return [[g_editor string] characterAtIndex:(NSUInteger)index]; }
int probe_editor_marked_length(void) { return [g_editor hasMarkedText] ? (int)[g_editor markedRange].length : -1; }
int probe_editor_marked_location(void) { return [g_editor hasMarkedText] ? (int)[g_editor markedRange].location : -1; }
int probe_editor_selection(void) {
    NSRange range = [g_editor selectedRange];
    return (int)(range.location * 100 + range.length);
}
// RobloxPlayer's InputMethodHandler holds keyboard focus all game and records in
// this ivar whether a TextBox is focused.
@interface GameEditor : Editor {
@public
    BOOL _hasFocusedTextbox;
}
@end
@implementation GameEditor
@end

static GameEditor* g_game_editor;

int probe_game_editor_focus(void) {
    g_game_editor = [[GameEditor alloc] initWithFrame:(NSRect){{0, 0}, {100, 20}}];
    [[g_window contentView] addSubview:g_game_editor];
    return [g_window makeFirstResponder:g_game_editor];
}
int probe_game_editor_open_textbox(void) {
    g_game_editor->_hasFocusedTextbox = YES;
    return 0;
}
int probe_game_editor_close_textbox(void) {
    g_game_editor->_hasFocusedTextbox = NO;
    return 0;
}

@interface NSTextInputContext : NSObject
+ (id)currentInputContext;
- (BOOL)handleEvent:(id)event;
@end
// Qt's view stays first responder, and gives a caret only while its focused widget takes text.
@interface QtInput : NSView {
@public
    BOOL _takesText;
    int _marked, _unmarked;
}
@end
@implementation QtInput
- (BOOL)acceptsFirstResponder {
    return YES;
}
- (NSRange)selectedRange {
    return (NSRange){0, 0};
}
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRange*)actual {
    return _takesText ? (NSRect){{200, 300}, {1, 16}} : (NSRect){{0, 0}, {0, 0}};
}
- (void)setMarkedText:(id)text selectedRange:(NSRange)selected replacementRange:(NSRange)range {
    _marked = (int)[text length];
}
- (BOOL)hasMarkedText {
    return _marked > 0 && _unmarked == 0;
}
- (void)unmarkText {
    ++_unmarked;
}
@end

static QtInput* g_qt_input;
int probe_qt_input_focus(void) {
    g_qt_input = [[QtInput alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    [[g_window contentView] addSubview:g_qt_input];
    return [g_window makeFirstResponder:g_qt_input];
}
int probe_qt_input_focus_in_panel(void) {
    g_qt_input = [[QtInput alloc] initWithFrame:(NSRect){{0, 0}, {100, 80}}];
    [[g_panel contentView] addSubview:g_qt_input];
    return [g_panel makeFirstResponder:g_qt_input];
}
int probe_qt_input_takes_text(int takes) {
    g_qt_input->_takesText = takes != 0;
    return [NSTextInputContext currentInputContext] != nil;
}
int probe_qt_input_marked(void) { return g_qt_input->_marked * 10 + g_qt_input->_unmarked; }
int probe_qt_input_click(void) { return [[NSTextInputContext currentInputContext] handleEvent:nil]; }

int probe_editor_resign(void) { return [g_window makeFirstResponder:[g_window contentView]]; }
int probe_editor_focus(void) { return [g_window makeFirstResponder:g_editor]; }
int probe_editor_read_only(void) {
    [g_editor setEditable:NO];
    return 0;
}

// RobloxPlayer's InputMethodHandler: each selection change commits the whole
// string, then a main-queue task empties it; changes before that task runs are
// ignored.
@interface NSTextView (Replace)
- (void)replaceCharactersInRange:(NSRange)range withString:(id)string;
@end
typedef struct dispatch_queue_s* dispatch_queue_t;
extern struct dispatch_queue_s _dispatch_main_q;
void dispatch_async_f(dispatch_queue_t, void*, void (*)(void*));

static int g_composed;
static BOOL g_composer_clearing;

static void composer_clear(void* view) {
    [(id)view replaceCharactersInRange:(NSRange){0, [[(id)view string] length]} withString:@""];
    g_composer_clearing = NO;
}

@interface Composer : NSTextView
@end
@implementation Composer
- (void)textViewDidChangeSelection:(id)notification {
    if (g_composer_clearing) return;
    id text = [self string];
    if ([text length] == 0) return;
    for (NSUInteger i = 0; i < [text length]; ++i) g_composed = g_composed * 256 + [text characterAtIndex:i];
    g_composer_clearing = YES;
    dispatch_async_f(&_dispatch_main_q, self, composer_clear);
}
@end

int probe_composer_setup(void) {
    id composer = [[Composer alloc] initWithFrame:(NSRect){{0, 0}, {100, 20}}];
    [composer setDelegate:composer];
    [[g_window contentView] addSubview:composer];
    g_composed = 0;
    g_composer_clearing = NO;
    return [g_window makeFirstResponder:composer];
}
// Everything committed so far, one byte per character.
int probe_composed(void) { return g_composed; }

@interface NSTextField : NSView
+ (id)labelWithString:(id)text;
@end
@interface NSAlert : NSObject
- (void)setMessageText:(id)text;
- (void)setInformativeText:(id)text;
- (void)setAccessoryView:(id)view;
- (id)addButtonWithTitle:(id)title;
- (NSInteger)runModal;
- (void)beginSheetModalForWindow:(id)window completionHandler:(void (^)(NSInteger))handler;
@end

static NSInteger g_sheet_answer = -1;

int probe_alert_modal(void) {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:@"Roblox"];
    [alert setInformativeText:@"Authentication failed."];
    [alert setAccessoryView:[NSTextField labelWithString:@"Error Code: 403"]];
    [alert addButtonWithTitle:@"Retry"];
    [alert addButtonWithTitle:@"Cancel"];
    return (int)[alert runModal];
}

int probe_alert_without_buttons(void) {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:@"Roblox"];
    return (int)[alert runModal];
}

int probe_alert_sheet(void) {
    g_sheet_answer = -1;
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setMessageText:@"Roblox"];
    [alert addButtonWithTitle:@"Continue"];
    [alert addButtonWithTitle:@"Cancel"];
    [alert beginSheetModalForWindow:g_window
                  completionHandler:^(NSInteger answer) {
                    g_sheet_answer = answer;
                  }];
    return (int)g_sheet_answer;
}

int probe_alert_sheet_answer(void) {
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    return (int)g_sheet_answer;
}

@interface NSSavePanel : NSObject
+ (id)savePanel;
- (void)setTitle:(id)title;
- (void)setPrompt:(id)prompt;
- (void)setDirectoryURL:(id)url;
- (void)setNameFieldStringValue:(id)name;
- (void)setAllowedFileTypes:(id)types;
- (void)setAccessoryView:(id)view;
- (id)URL;
- (BOOL)isVisible;
- (void)close;
- (NSInteger)runModal;
- (void)beginWithCompletionHandler:(void (^)(NSInteger))handler;
- (void)beginSheetModalForWindow:(id)window completionHandler:(void (^)(NSInteger))handler;
@end
@interface NSOpenPanel : NSSavePanel
+ (id)openPanel;
- (void)setCanChooseFiles:(BOOL)files;
- (void)setCanChooseDirectories:(BOOL)directories;
- (void)setAllowsMultipleSelection:(BOOL)many;
- (id)URLs;
@end
@interface NSURL (Panels)
+ (id)fileURLWithPath:(id)path;
- (id)path;
@end
@interface NSArray (Panels)
+ (id)arrayWithObjects:(id)first, ...;
- (id)objectAtIndex:(NSUInteger)index;
@end
@interface NSString (Panels)
+ (id)stringWithUTF8String:(const char*)text;
- (const char*)UTF8String;
@end

static NSSavePanel* g_files;
static NSInteger g_files_answer = -1;

int probe_open_panel(int folders) {
    NSOpenPanel* panel = [[NSOpenPanel alloc] init];
    [panel setTitle:@"Import"];
    [panel setPrompt:@"Import"];
    [panel setCanChooseFiles:!folders];
    [panel setCanChooseDirectories:YES];
    [panel setAllowsMultipleSelection:YES];
    [panel setAllowedFileTypes:[NSArray arrayWithObjects:@"fbx", @"obj", @"not an extension", nil]];
    g_files = panel;
    return (int)[panel runModal];
}
const char* probe_open_panel_path(int index) {
    id urls = [(NSOpenPanel*)g_files URLs];
    return (NSUInteger)index < [urls count] ? [[[urls objectAtIndex:index] path] UTF8String] : "";
}

@interface NSPopUpButton : NSView
- (id)initWithFrame:(NSRect)frame pullsDown:(BOOL)pulls;
- (void)setTarget:(id)target;
- (void)setAction:(SEL)action;
- (void)addItemWithTitle:(id)title;
- (void)selectItemAtIndex:(NSInteger)index;
- (NSInteger)indexOfSelectedItem;
@end

static int g_type_changes, g_type_chosen;

@interface TypeChooser : NSObject
@end
@implementation TypeChooser
- (void)filterChanged:(id)sender {
    ++g_type_changes;
    g_type_chosen = (int)[(NSPopUpButton*)sender indexOfSelectedItem];
}
@end

// As Qt builds its panel: the type menu sits inside the accessory view, starting on the second type.
static id make_type_menu(void) {
    static TypeChooser* chooser;
    if (chooser == nil) chooser = [TypeChooser new];
    NSPopUpButton* button = [[NSPopUpButton alloc] initWithFrame:(NSRect){{0, 0}, {250, 30}} pullsDown:NO];
    [button setTarget:chooser];
    [button setAction:@selector(filterChanged:)];
    [button addItemWithTitle:@"XML Places (*.rbxlx)"];
    [button addItemWithTitle:@"Places (*.rbxl)"];
    [button addItemWithTitle:@"Models (*.rbxm *.rbxmx)"];
    [button addItemWithTitle:@"All files (*.*)"];
    [button selectItemAtIndex:1];
    NSView* accessory = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {450, 33}}];
    [accessory addSubview:button];
    g_type_changes = 0, g_type_chosen = 1;
    return accessory;
}
static BOOL g_offer_types;
void probe_offer_file_types(int offer) { g_offer_types = offer; }
int probe_file_type_changes(void) { return g_type_changes; }
int probe_file_type_chosen(void) { return g_type_chosen; }

int probe_save_panel(const char* folder, int sheet) {
    g_files_answer = -1;
    g_files = [[NSSavePanel alloc] init];
    [g_files setDirectoryURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:folder]]];
    [g_files setNameFieldStringValue:@"Place"];
    [g_files setAllowedFileTypes:[NSArray arrayWithObjects:@"rbxl", nil]];
    if (g_offer_types) [g_files setAccessoryView:make_type_menu()];
    void (^answered)(NSInteger) = ^(NSInteger answer) {
      g_files_answer = answer;
    };
    if (sheet)
        [g_files beginSheetModalForWindow:g_window completionHandler:answered];
    else
        [g_files beginWithCompletionHandler:answered];
    return (int)g_files_answer;
}
int probe_save_panel_answer(void) {
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    return (int)g_files_answer;
}
int probe_save_panel_visible(void) { return [g_files isVisible]; }
void probe_save_panel_close(void) { [g_files close]; }
const char* probe_save_panel_path(void) { return [[[g_files URL] path] UTF8String]; }

@interface NSTimer : NSObject
+ (id)scheduledTimerWithTimeInterval:(double)interval
                              target:(id)target
                            selector:(SEL)selector
                            userInfo:(id)info
                             repeats:(BOOL)repeats;
- (void)invalidate;
@end
@interface NSApplication (Run)
- (void)run;
- (void)stop:(id)sender;
@end

static int g_loop_ticks;

@interface LoopTicker : NSObject
@end
@implementation LoopTicker
- (void)tick:(id)timer {
    if (++g_loop_ticks < 40) return;
    [timer invalidate];
    [NSApp stop:nil];
}
@end

int probe_run_with_timer(void) {
    g_loop_ticks = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.0025
                                     target:[LoopTicker new]
                                   selector:@selector(tick:)
                                   userInfo:nil
                                    repeats:YES];
    [NSApp run];
    return g_loop_ticks;
}

@interface NSAppearance : NSObject
- (id)name;
- (id)bestMatchFromAppearancesWithNames:(id)names;
@end
@interface NSApplication (Appearance)
- (NSAppearance*)effectiveAppearance;
@end
@interface NSString (Appearance)
- (BOOL)isEqualToString:(id)other;
@end
@interface NSArray (Appearance)
+ (id)arrayWithObjects:(const id*)objects count:(NSUInteger)count;
@end
extern id NSAppearanceNameAqua;
extern id NSAppearanceNameDarkAqua;

int probe_appearance_is_dark(void) {
    id names[] = {NSAppearanceNameAqua, NSAppearanceNameDarkAqua};
    id best = [[NSApp effectiveAppearance] bestMatchFromAppearancesWithNames:[NSArray arrayWithObjects:names count:2]];
    return [best isEqualToString:NSAppearanceNameDarkAqua];
}

int probe_appearance_name_is_dark(void) {
    return [[[NSApp effectiveAppearance] name] isEqualToString:NSAppearanceNameDarkAqua];
}

@interface NSMenuItem : NSObject
+ (id)separatorItem;
- (id)initWithTitle:(id)title action:(SEL)action keyEquivalent:(id)key;
- (void)setSubmenu:(id)menu;
- (id)submenu;
- (id)menu;
- (id)parentItem;
- (BOOL)isEnabled;
- (BOOL)isSeparatorItem;
- (void)setTag:(NSInteger)tag;
- (SEL)action;
@end

@interface NSMenu : NSObject
- (id)initWithTitle:(id)title;
- (void)addItem:(id)item;
- (void)insertItem:(id)item atIndex:(NSInteger)index;
- (void)removeItem:(id)item;
- (NSInteger)numberOfItems;
- (id)itemAtIndex:(NSInteger)index;
- (NSInteger)indexOfItem:(id)item;
- (id)itemWithTag:(NSInteger)tag;
- (id)supermenu;
- (BOOL)autoenablesItems;
@end

// Qt's own item class, which calls up to NSMenuItem's initializer.
@interface QtStyleItem : NSMenuItem
@end
@implementation QtStyleItem
- (id)initWithTitle:(id)title action:(SEL)action keyEquivalent:(id)key {
    return [super initWithTitle:title action:action keyEquivalent:key];
}
@end

int probe_menu_tree(void) {
    id bar = [[NSMenu alloc] initWithTitle:@"bar"];
    id file = [[QtStyleItem alloc] initWithTitle:@"File" action:@selector(description) keyEquivalent:@""];
    id sub = [[NSMenu alloc] initWithTitle:@"File"];
    id open = [[NSMenuItem alloc] initWithTitle:@"Open" action:0 keyEquivalent:@"o"];
    [open setTag:7];
    [sub addItem:open];
    [sub insertItem:[NSMenuItem separatorItem] atIndex:0];
    [file setSubmenu:sub];
    [bar addItem:file];
    int bits = 0;
    bits |= (file != nil && [file isEnabled] && [file action] == @selector(description)) << 0;
    bits |= ([sub numberOfItems] == 2 && [[sub itemAtIndex:0] isSeparatorItem] && [sub indexOfItem:open] == 1) << 1;
    bits |= ([file menu] == bar && [sub supermenu] == bar && [open parentItem] == file) << 2;
    bits |= ([sub itemWithTag:7] == open && [bar autoenablesItems]) << 3;
    [bar removeItem:file];
    bits |= ([bar numberOfItems] == 0 && [file menu] == nil && [sub supermenu] == nil) << 4;
    return bits;
}

@interface NSWindow (Screen)
- (id)initWithContentRect:(NSRect)rect
                styleMask:(NSUInteger)style
                  backing:(NSUInteger)backing
                    defer:(BOOL)defer
                   screen:(id)screen;
@end

int probe_window_on_screen(void) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {320, 200}}
                                            styleMask:0
                                              backing:2
                                                defer:NO
                                               screen:[NSScreen mainScreen]];
    return window != nil && [window frame].size.width == 320;
}

@interface NSApplication (Modal)
- (void*)beginModalSessionForWindow:(id)window;
- (NSInteger)runModalSession:(void*)session;
- (void)endModalSession:(void*)session;
- (NSInteger)runModalForWindow:(id)window;
- (void)stopModal;
- (void)stopModalWithCode:(NSInteger)code;
- (id)modalWindow;
@end

static void stop_modal(void* unused) {
    (void)unused;
    [NSApp stopModal];
}

// Qt's dialogs run either a session they pump themselves or a blocking modal loop.
static void* dialog_sessions[2];
static id dialog_windows[2];
int probe_open_dialog(int which) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:3 backing:2 defer:NO];
    dialog_windows[which] = window;
    dialog_sessions[which] = [NSApp beginModalSessionForWindow:window];
    return (int)[window windowNumber];
}
void probe_end_dialog(int which) { [NSApp endModalSession:dialog_sessions[which]]; }
void probe_hide_dialog(int which) { [dialog_windows[which] orderOut:nil]; }
int probe_full_screen_style(void) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:3 backing:2 defer:NO];
    [window toggleFullScreen:nil];
    const int entered = [window styleMask] == (3 | 1 << 14);
    [window setStyleMask:[window styleMask]];
    [window toggleFullScreen:nil];
    return entered && [window styleMask] == 3;
}
int probe_modal_session(void) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:1 backing:2 defer:NO];
    void* session = [NSApp beginModalSessionForWindow:window];
    if (session == 0 || [NSApp modalWindow] != window) return -1;
    if ([NSApp runModalSession:session] != -1002) return -2;
    [NSApp stopModalWithCode:5];
    if ([NSApp runModalSession:session] != 5) return -3;
    [NSApp endModalSession:session];
    if ([NSApp modalWindow] != nil) return -4;
    dispatch_async_f(&_dispatch_main_q, 0, stop_modal);
    if ([NSApp runModalForWindow:window] != -1000) return -5;
    return [NSApp runModalForWindow:nil] == -1001 ? 1 : -6;
}

@interface NSObject (DialogWait)
+ (id)distantFuture;
+ (id)distantPast;
- (void)postEvent:(id)event atStart:(BOOL)start;
@end
extern const void* CFRunLoopGetMain(void);
extern const void* CFRunLoopObserverCreate(const void*, unsigned long, unsigned char, long,
                                           void (*)(const void*, unsigned long, void*), void*);
extern void CFRunLoopAddObserver(const void*, const void*, const void*);
extern const void* const kCFRunLoopCommonModes;

static int g_waits;
static void count_wait(const void* observer, unsigned long activity, void* unused) {
    (void)observer, (void)activity, (void)unused;
    ++g_waits;
}

// Qt's dialog loop: run the session, wait for an event, put it back for the session to send. Returns the waits of three
// passes that start with a posted event, times 10, plus those of one call whose date has passed.
int probe_dialog_waits(void) {
    id app = [NSApplication sharedApplication];
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:1 backing:2 defer:NO];
    const void* observer = CFRunLoopObserverCreate(0, 1UL << 5, 1, 0, count_wait, 0);
    CFRunLoopAddObserver(CFRunLoopGetMain(), observer, kCFRunLoopCommonModes);
    void* session = [app beginModalSessionForWindow:window];
    [app postEvent:[NSEvent otherEventWithType:15
                                      location:(NSPoint){0, 0}
                                 modifierFlags:0
                                     timestamp:0
                                  windowNumber:0
                                       context:nil
                                       subtype:0
                                         data1:0
                                         data2:0]
           atStart:NO];
    g_waits = 0;
    for (int pass = 0; pass < 3; ++pass) {
        id event = [app nextEventMatchingMask:~0UL untilDate:[NSDate distantFuture] inMode:nil dequeue:YES];
        if (event != nil) [app postEvent:event atStart:YES];
        [app runModalSession:session];
    }
    const int waits = g_waits;
    g_waits = 0;
    [app nextEventMatchingMask:~0UL untilDate:[NSDate distantPast] inMode:nil dequeue:YES];
    [app endModalSession:session];
    return waits * 10 + g_waits;
}

@interface NSWindow (Sheet)
- (void)beginSheet:(id)sheet completionHandler:(void (^)(NSInteger))handler;
- (void)endSheet:(id)sheet returnCode:(NSInteger)code;
- (void)endSheet:(id)sheet;
- (id)attachedSheet;
@end

// Opens a sheet on a window of its own, or closes it. Returns the sheet's number.
int probe_open_sheet(int open) {
    static id parent, sheet;
    if (!open) {
        [parent endSheet:sheet];
        return 0;
    }
    parent = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:1 backing:2 defer:NO];
    sheet = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {20, 20}} styleMask:1 backing:2 defer:NO];
    [parent orderFront:nil];
    [parent beginSheet:sheet completionHandler:nil];
    return (int)[sheet windowNumber];
}
int probe_sheet(void) {
    __block NSInteger answer = 0;
    id parent = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:1 backing:2 defer:NO];
    id sheet = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {20, 20}} styleMask:1 backing:2 defer:NO];
    [parent beginSheet:sheet
        completionHandler:^(NSInteger code) {
          answer = code;
        }];
    if ([parent attachedSheet] != sheet || answer != 0) return -1;
    [parent endSheet:sheet returnCode:7];
    if (answer != 7 || [parent attachedSheet] != nil) return -2;
    [parent beginSheet:sheet
        completionHandler:^(NSInteger code) {
          answer = code;
        }];
    [parent endSheet:sheet];
    return answer == -1000 ? 1 : -3;
}

@interface NSView (Drag)
- (id)beginDraggingSessionWithItems:(id)items event:(id)event source:(id)source;
- (NSRect)visibleRect;
- (NSRect)convertRect:(NSRect)rect toView:(NSView*)view;
- (NSRect)convertRect:(NSRect)rect fromView:(NSView*)view;
@end

static int g_drag_ended;

@interface DragSource : NSObject
@end
@implementation DragSource
- (void)draggingSession:(id)session endedAtPoint:(NSPoint)point operation:(NSUInteger)operation {
    (void)session;
    (void)point;
    g_drag_ended = operation == 0 ? 1 : -1;
}
@end

// No drag can reach another window, so the session ends on the next turn of the main queue.
int probe_drag_session(void) {
    g_drag_ended = 0;
    id view = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {10, 10}}];
    id session = [view beginDraggingSessionWithItems:@[] event:nil source:[DragSource new]];
    if (session == nil || g_drag_ended != 0) return -1;
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    return g_drag_ended == 1 ? 1 : -2;
}

int probe_visible_rect(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    NSView* child = [[NSView alloc] initWithFrame:(NSRect){{80, 80}, {50, 50}}];
    [parent addSubview:child];
    NSRect seen = [child visibleRect];
    if (seen.origin.x != 0 || seen.origin.y != 0 || seen.size.width != 20 || seen.size.height != 20) return -1;
    NSRect whole = [parent visibleRect];
    return whole.size.width == 100 && whole.size.height == 100 ? 1 : -2;
}

// The y a rect 20 from a flipped view's top has in its unflipped parent; negative when it doesn't come back.
int probe_flipped_rect(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    Flipped* flipped = [[Flipped alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    [parent addSubview:flipped];
    NSRect placed = [flipped convertRect:(NSRect){{10, 20}, {30, 40}} toView:parent];
    NSRect back = [flipped convertRect:placed fromView:parent];
    if (placed.origin.x != 10 || placed.size.height != 40 || back.origin.x != 10 || back.origin.y != 20) return -1;
    return (int)placed.origin.y;
}
int probe_flipped_visible_height(void) {
    NSView* parent = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    Flipped* flipped = [[Flipped alloc] initWithFrame:(NSRect){{0, 0}, {100, 100}}];
    [parent addSubview:flipped];
    return (int)[flipped visibleRect].size.height;
}

@interface NSColor (Conversion)
+ (id)colorWithDeviceCyan:(double)c magenta:(double)m yellow:(double)y black:(double)k alpha:(double)a;
+ (id)whiteColor;
- (void)getCyan:(double*)c magenta:(double*)m yellow:(double*)y black:(double*)k alpha:(double*)a;
- (void)getWhite:(double*)white alpha:(double*)alpha;
- (void*)CGColor;
@end

int probe_color_conversion(void) {
    double r = -1, g = -1, b = -1, a = -1, c = -1, m = -1, y = -1, k = -1, w = -1;
    id cyan = [NSColor colorWithDeviceCyan:1 magenta:0 yellow:0 black:0 alpha:1];
    [cyan getRed:&r green:&g blue:&b alpha:&a];
    if (r != 0 || g != 1 || b != 1 || a != 1) return -1;
    [cyan getCyan:&c magenta:&m yellow:&y black:&k alpha:&a];
    if (c != 1 || m != 0 || y != 0 || k != 0) return -2;
    [[NSColor whiteColor] getWhite:&w alpha:&a];
    if (w < 0.999 || a != 1) return -3;
    if ([cyan colorUsingColorSpaceName:@"NSPatternColorSpace"] != nil) return -4;
    if ([cyan colorUsingColorSpaceName:@"NSCalibratedRGBColorSpace"] != cyan) return -5;
    void* cg = [cyan CGColor];
    return cg != 0 && [cyan CGColor] == cg ? 1 : -6;
}

@interface NSColor (Shared)
+ (id)controlTextColor;
+ (id)controlAlternatingRowBackgroundColors;
- (double)alphaComponent;
@end

// Qt's palette table holds system colors from load time without retaining them.
int probe_shared_system_colors(void) {
    id text;
    id rows;
    @autoreleasepool {
        text = [NSColor controlTextColor];
        rows = [NSColor controlAlternatingRowBackgroundColors];
        if ([NSColor controlTextColor] != text || [NSColor controlAlternatingRowBackgroundColors] != rows) return -3;
    }
    if ([NSColor controlTextColor] != text || [NSColor controlAlternatingRowBackgroundColors] != rows) return -1;
    return [text alphaComponent] == 0.85 && [rows count] == 2 ? 1 : -2;
}

@interface NSPasteboard : NSObject
+ (id)generalPasteboard;
+ (id)pasteboardWithName:(id)name;
- (NSInteger)clearContents;
- (BOOL)setString:(id)string forType:(id)type;
- (id)stringForType:(id)type;
- (id)types;
- (id)pasteboardItems;
@end

// Qt keeps find text and drags on named boards; only the general board is the desktop clipboard.
int probe_private_pasteboard(void) {
    id board = [NSPasteboard pasteboardWithName:@"QtFind"];
    if (board == nil || board == [NSPasteboard generalPasteboard]) return -1;
    if ([NSPasteboard pasteboardWithName:@"QtFind"] != board) return -2;
    [board clearContents];
    if ([[board types] count] != 0 || [board stringForType:@"public.utf8-plain-text"] != nil) return -3;
    [board setString:@"abc" forType:@"public.utf8-plain-text"];
    if (![[board stringForType:@"public.utf8-plain-text"] isEqualToString:@"abc"]) return -4;
    if ([[board types] count] != 1 || [[board pasteboardItems] count] != 1) return -5;
    id general = [[NSPasteboard generalPasteboard] stringForType:@"public.utf8-plain-text"];
    return ![general isEqualToString:@"abc"] ? 1 : -6;
}

@interface NSPrintInfo : NSObject
+ (id)sharedPrintInfo;
- (void*)PMPrintSession;
- (void*)PMPageFormat;
- (void*)PMPrintSettings;
@end

// Qt's print engine hands these straight to PMSession* calls.
void* probe_print_session(void) { return [[NSPrintInfo sharedPrintInfo] PMPrintSession]; }
void* probe_print_settings(void) { return [[NSPrintInfo sharedPrintInfo] PMPrintSettings]; }

extern void* CGDataProviderCreateWithData(void* info, const void* data, NSUInteger size, void* release);
extern void* CGImageCreate(NSUInteger width, NSUInteger height, NSUInteger component_bits, NSUInteger pixel_bits,
                           NSUInteger row_bytes, void* space, unsigned int info, void* provider, const double* decode,
                           BOOL interpolate, int intent);
extern void* CGImageCreateCopyWithColorSpace(void* image, void* space);

@interface NSColorSpace : NSObject
+ (NSColorSpace*)deviceRGBColorSpace;
- (void*)CGColorSpace;
@end
@interface NSWindow (BackingStore)
- (NSColorSpace*)colorSpace;
@end
@interface NSView (BackingStore)
- (BOOL)lockFocusIfCanDraw;
- (void)unlockFocus;
- (void)setNeedsDisplay:(BOOL)needed;
- (void)setFrame:(NSRect)frame;
@end
@interface NSImage (BackingStore)
- (id)initWithCGImage:(void*)image size:(NSSize)size;
- (void)drawInRect:(NSRect)rect
          fromRect:(NSRect)from
         operation:(NSUInteger)operation
          fraction:(double)fraction
    respectFlipped:(BOOL)flipped
             hints:(id)hints;
@end

// The steps Qt's widget backing store takes to show what it painted. Leaves the view focused. One bit for
// each step that handed something on.
int probe_widget_flush(void) {
    static unsigned int red[16];
    for (int i = 0; i < 16; ++i) red[i] = 0xffff0000u;
    id view = [g_window contentView];
    if (![view lockFocusIfCanDraw]) return 0;
    void* provider = CGDataProviderCreateWithData(0, red, sizeof red, 0);
    // Premultiplied alpha first, 32-bit little endian, as QImage::toCGImage makes it.
    void* painted = CGImageCreate(4, 4, 8, 32, 16, [[NSColorSpace deviceRGBColorSpace] CGColorSpace], 2 | (2 << 12),
                                  provider, 0, NO, 0);
    void* tagged = CGImageCreateCopyWithColorSpace(painted, [[g_window colorSpace] CGColorSpace]);
    NSImage* image = [[NSImage alloc] initWithCGImage:tagged size:(NSSize){0, 0}];
    [image drawInRect:[view bounds]
              fromRect:(NSRect) { {0, 0}, {4, 4} }
             operation:1
              fraction:1.0
        respectFlipped:YES
                 hints:nil];
    return 1 + 2 * (painted != 0) + 4 * ([[g_window colorSpace] CGColorSpace] != 0) + 8 * (tagged != 0);
}
int probe_widget_flush_end(void) {
    [[g_window contentView] unlockFocus];
    return 0;
}

extern void CGImageRelease(void* image);
extern void CGDataProviderRelease(void* provider);
static int g_stores_released;
int probe_stores_released(void) { return g_stores_released; }
static void store_released(void* info, const void* data, NSUInteger size) { ++g_stores_released; }
// One of Qt's flushes: a piece of a large backing store, drawn where it belongs in the content view.
int probe_flush_piece(unsigned int* store, int width, int height, int x, int y, int across, int down) {
    id view = [g_window contentView];
    if (![view lockFocusIfCanDraw]) return 0;
    void* provider = CGDataProviderCreateWithData(0, store, (NSUInteger)width * height * 4, store_released);
    void* painted = CGImageCreate(width, height, 8, 32, (NSUInteger)width * 4,
                                  [[NSColorSpace deviceRGBColorSpace] CGColorSpace], 2 | (2 << 12), provider, 0, NO, 0);
    CGDataProviderRelease(provider);
    void* tagged = CGImageCreateCopyWithColorSpace(painted, [[g_window colorSpace] CGColorSpace]);
    CGImageRelease(painted);
    NSImage* image = [[NSImage alloc] initWithCGImage:tagged size:(NSSize){0, 0}];
    CGImageRelease(tagged);
    const double up = [view isFlipped] ? y : [view bounds].size.height - y - down;
    [image drawInRect:(NSRect){{x, up}, {across, down}}
              fromRect:(NSRect) { {x, height - y - down}, {across, down} }
             operation:1
              fraction:1.0
        respectFlipped:YES
                 hints:nil];
    [image release];
    return 1;
}

// Qt's mouse move helper: not a view, and only a tracking area's owner.
@interface Tracker : NSObject
@end
@implementation Tracker
- (void)mouseMoved:(id)event {
    g_tracker_moves++;
}
@end

static id moves_area(NSRect rect, NSUInteger options, id owner) {
    return [[NSTrackingArea alloc] initWithRect:rect options:0x02 | 0x40 | options owner:owner userInfo:nil];
}

// Three areas asking for moves: Qt's (a zero rect over the visible view), one the pointer is outside, and one
// the view owns itself.
int probe_track_moves(void) {
    id view = [g_window contentView];
    id helper = [[Tracker alloc] init];
    [view addTrackingArea:moves_area((NSRect){{0, 0}, {0, 0}}, 0x200, helper)];
    [view addTrackingArea:moves_area((NSRect){{300, 200}, {10, 10}}, 0, helper)];
    [view addTrackingArea:moves_area((NSRect){{0, 0}, {0, 0}}, 0x200, view)];
    g_view_moves = g_tracker_moves = 0;
    return 0;
}
// Takes the next area away while its own move is being delivered.
static id g_doomed_area;
@interface Remover : NSObject
@end
@implementation Remover
- (void)mouseMoved:(id)event {
    [[g_window contentView] removeTrackingArea:g_doomed_area];
}
@end
int probe_track_removed(void) {
    id view = [g_window contentView];
    [view addTrackingArea:moves_area((NSRect){{0, 0}, {0, 0}}, 0x200, [[Remover alloc] init])];
    g_doomed_area = moves_area((NSRect){{0, 0}, {0, 0}}, 0x200, [[Tracker alloc] init]);
    [view addTrackingArea:g_doomed_area];
    g_tracker_moves = 0;
    return 0;
}
int probe_view_moves(void) { return g_view_moves; }
int probe_tracker_moves(void) { return g_tracker_moves; }

// Studio's splitter sets its cursor on every move; the view beside it sets none.
@interface Splitter : NSView
@end
@implementation Splitter
- (void)mouseMoved:(id)event {
    [[NSCursor _windowResizeEastWestCursor] set];
}
@end
int probe_splitter_add(void) {
    id splitter = [[Splitter alloc] initWithFrame:(NSRect){{100, 0}, {4, 300}}];
    id beside = [[NSView alloc] initWithFrame:(NSRect){{104, 0}, {200, 300}}];
    [beside addTrackingArea:moves_area((NSRect){{0, 0}, {0, 0}}, 0x204, beside)];
    [[g_window contentView] addSubview:splitter];
    [[g_window contentView] addSubview:beside];
    return 0;
}
// Its area covers its left half; the view inside it, over both halves, has none.
@interface CursorHolder : NSView
@end
@implementation CursorHolder
- (void)cursorUpdate:(id)event {
    [[NSCursor _windowResizeEastWestCursor] set];
}
@end
int probe_cursor_holder_add(void) {
    id holder = [[CursorHolder alloc] initWithFrame:(NSRect){{0, 0}, {80, 300}}];
    id inside = [[NSView alloc] initWithFrame:(NSRect){{10, 0}, {60, 300}}];
    [holder addTrackingArea:moves_area((NSRect){{0, 0}, {40, 300}}, 0x4, holder)];
    [holder addSubview:inside];
    [[g_window contentView] addSubview:holder];
    return 0;
}

int probe_cursor_left_right(void) {
    [[NSCursor _windowResizeEastWestCursor] set];
    return 0;
}
int probe_double_click_ms(void) { return (int)([NSEvent doubleClickInterval] * 1000 + 0.5); }
int probe_cursor_open_hand(void) {
    [[NSCursor openHandCursor] set];
    return 0;
}
int probe_cursor_closed_hand(void) {
    [[NSCursor closedHandCursor] set];
    return 0;
}
int probe_cursor_up_down(void) {
    [[NSCursor resizeUpDownCursor] set];
    return 0;
}
// 4x4 pixels as Qt makes its images: from a CGImage, with no representation.
static NSImage* image_of(unsigned int* pixels, NSSize size) {
    void* provider = CGDataProviderCreateWithData(0, pixels, 16 * sizeof *pixels, 0);
    void* painted = CGImageCreate(4, 4, 8, 32, 16, [[NSColorSpace deviceRGBColorSpace] CGColorSpace], 2 | (2 << 12),
                                  provider, 0, NO, 0);
    return [[NSImage alloc] initWithCGImage:painted size:size];
}
static NSImage* red_image(void) {
    static unsigned int red[16];
    for (int i = 0; i < 16; ++i) red[i] = 0xffff0000u;
    return image_of(red, (NSSize){0, 0});
}

@interface NSWindow (ImageDrag)
- (void)dragImage:(id)image
               at:(NSPoint)at
           offset:(NSSize)offset
            event:(id)event
       pasteboard:(id)pasteboard
           source:(id)source
        slideBack:(BOOL)slide;
@end
@interface NSView (Drop)
- (void)registerForDraggedTypes:(id)types;
@end
@interface NSDraggingItem : NSObject
- (id)initWithPasteboardWriter:(id)writer;
- (void)setDraggingFrame:(NSRect)frame contents:(id)contents;
@end
@interface NSObject (DraggingInfo)
- (NSPoint)draggingLocation;
- (NSUInteger)draggingSourceOperationMask;
- (id)draggingPasteboard;
- (id)name;
@end

// What the views of a drag hear, one letter each; a run of updates is one.
static char g_drag_log[64];
static int g_drag_logged, g_drag_as_session;
static NSUInteger g_drop_answer = 1, g_drop_mask;
static NSPoint g_drop_at;
static id g_drop_board;
static void drag_log(char what) {
    if (what == 'U' && g_drag_logged > 0 && g_drag_log[g_drag_logged - 1] == 'U') return;
    if (g_drag_logged < 63) g_drag_log[g_drag_logged++] = what;
}
@interface PictureSource : NSObject
@end
@implementation PictureSource
- (NSUInteger)draggingSession:(id)session sourceOperationMaskForDraggingContext:(NSInteger)context {
    (void)session;
    return context == 1 ? 17 : 0;
}
- (void)draggingSession:(id)session endedAtPoint:(NSPoint)point operation:(NSUInteger)operation {
    (void)session;
    (void)point;
    drag_log((char)('0' + operation));
}
@end
@interface DragView : NSView
@end
@implementation DragView
- (void)mouseDown:(id)event {
    id source = [PictureSource new];
    if (g_drag_as_session) {
        NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:nil];
        [item setDraggingFrame:(NSRect) { {1, 1}, {4, 4} } contents:red_image()];
        [self beginDraggingSessionWithItems:@[ item ] event:event source:source];
        drag_log('b');
        return;
    }
    NSPoint at = [event locationInWindow];
    [[self window] dragImage:red_image()
                          at:(NSPoint){at.x - 1, at.y - 2}
                      offset:(NSSize){0, 0}
                       event:event
                  pasteboard:[NSPasteboard pasteboardWithName:@"Apple CFPasteboard drag"]
                      source:source
                   slideBack:YES];
    drag_log('r');
}
- (void)mouseDragged:(id)event {
    (void)event;
    drag_log('d');
}
- (void)mouseUp:(id)event {
    (void)event;
    drag_log('u');
}
@end
@interface DropView : NSView
@end
@implementation DropView
- (NSUInteger)draggingEntered:(id)info {
    drag_log('E');
    g_drop_at = [info draggingLocation];
    g_drop_mask = [info draggingSourceOperationMask];
    return g_drop_answer;
}
- (NSUInteger)draggingUpdated:(id)info {
    drag_log('U');
    g_drop_at = [info draggingLocation];
    return g_drop_answer;
}
- (void)draggingExited:(id)info {
    (void)info;
    drag_log('X');
}
- (BOOL)performDragOperation:(id)info {
    g_drop_board = [info draggingPasteboard];
    drag_log('P');
    return YES;
}
- (void)concludeDragOperation:(id)info {
    (void)info;
    drag_log('C');
}
@end

// The window's left half starts a drag when pressed, and its right half takes one.
int probe_drag_views(int as_session) {
    g_drag_as_session = as_session;
    NSView* content = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {400, 300}}];
    [content addSubview:[[DragView alloc] initWithFrame:(NSRect){{0, 0}, {200, 300}}]];
    DropView* drop = [[DropView alloc] initWithFrame:(NSRect){{200, 0}, {200, 300}}];
    [drop registerForDraggedTypes:@[ @"public.data" ]];
    [content addSubview:drop];
    [g_window setContentView:content];
    return 0;
}
int probe_drop_menu(void) {
    g_menu = make_popup((NSRect){{70, 250}, {100, 80}}, 101);
    DropView* drop = [[DropView alloc] initWithFrame:(NSRect){{0, 0}, {100, 80}}];
    [drop registerForDraggedTypes:@[ @"public.data" ]];
    [g_menu setContentView:drop];
    [g_menu orderFront:nil];
    return (int)[g_menu windowNumber];
}
// Lies over the first window, as an undocked panel may.
int probe_drop_window(void) {
    g_panel = [[NSWindow alloc] initWithContentRect:(NSRect) { {60, 60}, {200, 100} }
                                          styleMask:(1 | 2 | 8)
                                            backing:2
                                              defer:NO];
    DropView* drop = [[DropView alloc] initWithFrame:(NSRect){{0, 0}, {200, 100}}];
    [drop registerForDraggedTypes:@[ @"public.data" ]];
    [g_panel setContentView:drop];
    [g_panel orderFront:nil];
    return (int)[g_panel windowNumber];
}
int probe_drop_answer(int answer) {
    g_drop_answer = (NSUInteger)answer;
    return 0;
}
const char* probe_drag_log(void) { return g_drag_log; }
int probe_drop_x(void) { return (int)g_drop_at.x; }
int probe_drop_y(void) { return (int)g_drop_at.y; }
int probe_drop_mask(void) { return (int)g_drop_mask; }
void* probe_drop_board_name(void) { return (__bridge void*)[g_drop_board name]; }

int probe_cursor_from_cg_image(void) {
    [[[NSCursor alloc] initWithImage:red_image() hotSpot:(NSPoint){1, 2}] set];
    return 0;
}

// As Qt makes a cursor on a 2x screen: 4x4 pixels shown as 2x2 points, its left half clear.
int probe_cursor_at_two_x(void) {
    static unsigned int half[16];
    for (int i = 0; i < 16; ++i) half[i] = i % 4 < 2 ? 0 : 0xffff0000u;
    [[[NSCursor alloc] initWithImage:image_of(half, (NSSize){2, 2}) hotSpot:(NSPoint){1, 1}] set];
    return 0;
}

// Fills itself with red, as Qt's widgets draw: an image into the focused view.
@interface Painter : NSView
@end
@implementation Painter
- (void)drawRect:(NSRect)rect {
    [red_image() drawInRect:[self bounds]
                   fromRect:(NSRect) { {0, 0}, {4, 4} }
                  operation:1
                   fraction:1.0
             respectFlipped:YES
                      hints:nil];
}
@end

static id g_painter;
int probe_painter_add(void) {
    g_painter = [[Painter alloc] initWithFrame:(NSRect){{10, 10}, {20, 20}}];
    [[g_window contentView] addSubview:g_painter];
    [g_painter setNeedsDisplay:YES];
    return 0;
}
// Covers the painter: blue, or clear.
@interface Cover : NSView
@end
static id g_cover;
static int g_cover_clear;
@implementation Cover
- (void)drawRect:(NSRect)rect {
    static unsigned int blue[16], clear[16];
    for (int i = 0; i < 16; ++i) blue[i] = 0xff0000ffu;
    [image_of(g_cover_clear ? clear : blue, (NSSize){4, 4}) drawInRect:[self bounds]
                                                              fromRect:(NSRect) { {0, 0}, {4, 4} }
                                                             operation:2
                                                              fraction:1.0
                                                        respectFlipped:YES
                                                                 hints:nil];
}
@end
int probe_cover_add(void) {
    g_cover_clear = 0;
    g_cover = [[Cover alloc] initWithFrame:(NSRect){{5, 5}, {30, 30}}];
    [[g_window contentView] addSubview:g_cover];
    [g_cover setNeedsDisplay:YES];
    return 0;
}
static int draw_cover(int clear) {
    g_cover_clear = clear;
    [g_cover setNeedsDisplay:YES];
    return 0;
}
int probe_cover_draw(void) { return draw_cover(0); }
int probe_cover_draw_clear(void) { return draw_cover(1); }
int probe_cover_hide(void) {
    [g_cover setHidden:YES];
    return 0;
}
int probe_window_clear(void) {
    [g_window setOpaque:NO];
    return [g_window isOpaque];
}
int probe_painter_hide(void) {
    [g_painter setHidden:YES];
    return 0;
}
int probe_painter_show(void) {
    [g_painter setHidden:NO];
    return 0;
}
int probe_painter_move(void) {
    [g_painter setFrame:(NSRect){{100, 10}, {20, 20}}];
    return 0;
}
int probe_painter_remove(void) {
    [g_painter removeFromSuperview];
    return 0;
}
int probe_focus_content(void) { return [[g_window contentView] lockFocusIfCanDraw]; }

int main(void) { return 0; }

@interface NSColor (WindowLooks)
+ (id)colorWithSRGBRed:(double)red green:(double)green blue:(double)blue alpha:(double)alpha;
@end
@interface NSWindow (WindowLooks)
- (void)setBackgroundColor:(id)color;
- (void)setTitlebarAppearsTransparent:(BOOL)clear;
- (void)setHasShadow:(BOOL)shadow;
- (void)setOpaque:(BOOL)opaque;
- (double)alphaValue;
- (void)setAlphaValue:(double)alpha;
- (void)flushWindow;
@end

// As Studio colors a dialog, in either order.
int probe_open_colored_dialog(int color_first) {
    [g_looks close];
    g_looks = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {200, 100}} styleMask:3 backing:2 defer:NO];
    if (!color_first) [g_looks setTitlebarAppearsTransparent:YES];
    [g_looks setBackgroundColor:[NSColor colorWithSRGBRed:0.2 green:0.4 blue:1 alpha:1]];
    if (color_first) [g_looks setTitlebarAppearsTransparent:YES];
    return (int)[g_looks windowNumber];
}
int probe_recolor_dialog(void) {
    [g_looks setBackgroundColor:[NSColor colorWithSRGBRed:1 green:1 blue:1 alpha:0]];
    [g_looks setBackgroundColor:[NSColor colorWithSRGBRed:1 green:1 blue:1 alpha:1]];
    return 0;
}
int probe_change_dialog(int how) {
    if (how < 2) [g_looks setTitlebarAppearsTransparent:how == 1];
    if (how == 2) [g_looks setBackgroundColor:nil];
    if (how == 3) [g_looks setBackgroundColor:[NSColor colorWithSRGBRed:0.2 green:0.4 blue:1 alpha:0.5]];
    return 0;
}
// Studio's RBXTitleBarGuard: Qt turns the clear title bar off when the window shows, and this turns it back on.
static int g_guard_told;
@interface TitleBarGuard : NSObject
@end
@implementation TitleBarGuard
- (void)observeValueForKeyPath:(id)path ofObject:(id)object change:(id)change context:(void*)context {
    if (g_guard_told++ < 8) [object setTitlebarAppearsTransparent:YES];
}
@end
int probe_guard_dialog(void) {
    TitleBarGuard* guard = [TitleBarGuard new];
    g_guard_told = 0;
    [g_looks addObserver:guard forKeyPath:@"titlebarAppearsTransparent" options:0 context:0];
    [g_looks setTitlebarAppearsTransparent:NO];
    [g_looks removeObserver:guard forKeyPath:@"titlebarAppearsTransparent"];
    return g_guard_told;
}
int probe_open_shadowed_menu(int opaque) {
    [g_looks close];
    g_looks = make_popup((NSRect){{70, 250}, {100, 80}}, 101);
    [g_looks setOpaque:opaque != 0];
    [g_looks setHasShadow:YES];
    [g_looks setContentView:[[NSView alloc] initWithFrame:(NSRect){{0, 0}, {100, 80}}]];
    [g_looks orderFront:nil];
    return (int)[g_looks windowNumber];
}
int probe_reopen_looks(void) {
    [g_looks orderOut:nil];
    [g_looks orderFront:nil];
    return (int)[g_looks windowNumber];
}
int probe_draw_looks(int begin) {
    if (begin) return [[g_looks contentView] lockFocusIfCanDraw];
    [[g_looks contentView] unlockFocus];
    [g_looks flushWindow];
    return 1;
}
// Qt's flush of a window that isn't opaque: `argb` all over the content view or a view in it, blended.
int probe_blend_looks(unsigned int argb, int inside) {
    static unsigned int pixels[16];
    for (int i = 0; i < 16; ++i) pixels[i] = argb;
    if ([g_looks contentView] == nil) {
        [g_looks setContentView:[[NSView alloc] initWithFrame:(NSRect){{0, 0}, {200, 100}}]];
    }
    id view = [g_looks contentView];
    if (inside) {
        view = [[NSView alloc] initWithFrame:[view bounds]];
        [[g_looks contentView] addSubview:view];
    }
    if (![view lockFocusIfCanDraw]) return 0;
    [image_of(pixels, (NSSize){4, 4}) drawInRect:[view bounds]
                                        fromRect:(NSRect) { {0, 0}, {4, 4} }
                                       operation:2
                                        fraction:1.0
                                  respectFlipped:YES
                                           hints:nil];
    [view unlockFocus];
    return 1;
}
int probe_clear_looks(void) {
    [g_looks setOpaque:NO];
    return 0;
}
int probe_fade_looks(int percent) {
    const int before = (int)([g_looks alphaValue] * 100);
    [g_looks setAlphaValue:percent / 100.0];
    return before;
}

static int g_linked_freed;
@interface Linked : NSObject
@end
@implementation Linked
- (void)dealloc {
    g_linked_freed++;
    [super dealloc];
}
@end
@interface NSObject (Linking)
- (id)delegate;
- (void)setDelegate:(id)delegate;
- (id)target;
- (void)setTarget:(id)target;
- (id)dataSource;
- (void)setDataSource:(id)source;
- (id)client;
- (id)retain;
- (id)initWithClient:(id)client;
@end
@interface NSButton : NSView
+ (id)buttonWithImage:(id)image target:(id)target action:(SEL)action;
@end
@interface NSComboBox : NSView
@end
@interface NSSplitView : NSView
@end
@interface NSFontManager : NSObject
@end

static id link_of(id holder, int i) {
    if (i < 4) return [holder delegate];
    if (i < 7) return [holder target];
    return i == 7 ? [holder dataSource] : [holder client];
}

// How many of the links let go of an object its owner released, and then read nil. Below 0, one lost a live object.
int probe_links_let_go(void) {
    int let_go = 0;
    for (int i = 0; i < 10; ++i) {
        Linked* linked = [Linked new];
        id holder = nil;
        const int before = g_linked_freed;
        @autoreleasepool {
            switch (i) {
            case 0: holder = [NSMenu new]; break;
            case 1: holder = [NSSplitView new]; break;
            case 2: holder = [NSTextView new]; break;
            case 3: holder = [NSFontManager new]; break;
            case 4: holder = [NSMenuItem new]; break;
            case 5: holder = [NSFontManager new]; break;
            case 6: holder = [[NSButton buttonWithImage:nil target:linked action:0] retain]; break;
            case 7: holder = [NSComboBox new]; break;
            case 8: holder = [[NSTextInputContext alloc] initWithClient:linked]; break;
            default:
                holder = [[NSTrackingArea alloc] initWithRect:(NSRect){{0, 0}, {1, 1}} options:0 owner:linked userInfo:nil];
            }
            if (i < 4) [holder setDelegate:linked];
            if (i == 4 || i == 5) [holder setTarget:linked];
            if (i == 7) [holder setDataSource:linked];
        }
        // A tracking area's owner has no getter here.
        @autoreleasepool {
            if (i < 9 && link_of(holder, i) != linked) return -1 - i;
        }
        [linked release];
        @autoreleasepool {
            if (g_linked_freed == before + 1 && (i == 9 || link_of(holder, i) == nil)) ++let_go;
        }
        [holder release];
    }
    return let_go;
}

@interface NSColorPanel : NSObject
+ (NSColorPanel*)sharedColorPanel;
- (void)setRestorable:(BOOL)restorable;
- (id)contentView;
- (void)setContentView:(id)view;
- (void)setDefaultButtonCell:(id)cell;
- (void)setShowsAlpha:(BOOL)shows;
- (void)setColor:(NSColor*)color;
- (NSColor*)color;
- (void)makeKeyAndOrderFront:(id)sender;
- (BOOL)isVisible;
- (void)close;
@end
@interface NSColor (Calibrated)
+ (NSColor*)colorWithCalibratedRed:(double)red green:(double)green blue:(double)blue alpha:(double)alpha;
@end
@interface NSButton (Press)
- (void)setTarget:(id)target;
- (void)setAction:(SEL)action;
- (id)cell;
@end
@interface NSNotificationCenter : NSObject
+ (NSNotificationCenter*)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(id)name object:(id)object;
@end

extern id const NSWindowDidEnterFullScreenNotification;
extern id const NSWindowDidExitFullScreenNotification;
static int g_full_screen_notes;
@interface FullScreenWatcher : NSObject
@end
@implementation FullScreenWatcher
- (void)entered:(id)note {
    g_full_screen_notes += 1;
}
- (void)left:(id)note {
    g_full_screen_notes += 10;
}
@end
int probe_watch_full_screen(void) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:3 backing:2 defer:NO];
    id watcher = [FullScreenWatcher new];
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    [center addObserver:watcher selector:@selector(entered:) name:NSWindowDidEnterFullScreenNotification object:window];
    [center addObserver:watcher selector:@selector(left:) name:NSWindowDidExitFullScreenNotification object:window];
    return (int)[window windowNumber];
}
int probe_full_screen_notes(void) { return g_full_screen_notes; }

extern id const NSWindowDidChangeScreenNotification;
extern id const NSWindowDidChangeBackingPropertiesNotification;
extern id const NSApplicationDidChangeScreenParametersNotification;
@interface NSWindow (OnScreen)
- (NSScreen*)screen;
@end
static int g_screen_notes;
static id g_screen_window;
@interface ScreenView : NSView
@end
@implementation ScreenView
- (void)viewDidChangeBackingProperties {
    g_screen_notes += 1000;
}
@end
@interface ScreenWatcher : NSObject
@end
@implementation ScreenWatcher
- (void)screen:(id)note {
    g_screen_notes += 1;
}
- (void)backing:(id)note {
    g_screen_notes += 10;
}
- (void)screens:(id)note {
    g_screen_notes += 100;
}
@end
int probe_watch_screen(void) {
    g_screen_window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {50, 50}} styleMask:3 backing:2 defer:NO];
    id content = [[NSView alloc] initWithFrame:(NSRect){{0, 0}, {50, 50}}];
    [content addSubview:[[ScreenView alloc] initWithFrame:(NSRect){{0, 0}, {9, 9}}]];
    [g_screen_window setContentView:content];
    id watcher = [ScreenWatcher new];
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    [center addObserver:watcher
               selector:@selector(screen:)
                   name:NSWindowDidChangeScreenNotification
                 object:g_screen_window];
    [center addObserver:watcher
               selector:@selector(backing:)
                   name:NSWindowDidChangeBackingPropertiesNotification
                 object:g_screen_window];
    [center addObserver:watcher
               selector:@selector(screens:)
                   name:NSApplicationDidChangeScreenParametersNotification
                 object:[NSApplication sharedApplication]];
    return (int)[g_screen_window windowNumber];
}
int probe_screen_notes(void) {
    const int notes = g_screen_notes;
    g_screen_notes = 0;
    return notes;
}
int probe_window_screen_width(void) { return (int)[[g_screen_window screen] frame].size.width; }
// As Qt makes its windows: the rectangle counts from the screen's corner.
int probe_open_on_screen(int index) {
    id screen = index < 0 ? nil : [[NSScreen screens] objectAtIndex:(NSUInteger)index];
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{100, 200}, {300, 150}}
                                            styleMask:0
                                              backing:2
                                                defer:NO
                                               screen:screen];
    return (int)[window windowNumber];
}
// As Qt does for a dialog of one size, then for one with only a smallest size.
int probe_open_limited_window(int fixed) {
    id window = [[NSWindow alloc] initWithContentRect:(NSRect){{0, 0}, {80, 60}} styleMask:15 backing:2 defer:NO];
    [window setContentMinSize:(NSSize){80, 60}];
    [window setContentMaxSize:fixed ? (NSSize){80, 60} : (NSSize){16777215, 16777215}];
    return (int)[window windowNumber];
}
extern id NSColorPanelColorDidChangeNotification;
extern id NSWindowWillCloseNotification;

static int g_color_code, g_color_changes, g_color_closes, g_color_picked, g_color_opacity;

// As Qt's color dialog: its own OK and Cancel buttons around the panel's view, and it listens to the panel.
@interface ColorButtons : NSView {
    NSButton* _ok;
    NSButton* _cancel;
}
@end
@implementation ColorButtons
- (id)initWithTarget:(id)target {
    self = [super initWithFrame:(NSRect){{0, 0}, {0, 0}}];
    _ok = [[NSButton alloc] initWithFrame:(NSRect){{0, 0}, {0, 0}}];
    _cancel = [[NSButton alloc] initWithFrame:(NSRect){{0, 0}, {0, 0}}];
    [_ok setTarget:target];
    [_ok setAction:@selector(onOkClicked)];
    [_cancel setTarget:target];
    [_cancel setAction:@selector(onCancelClicked)];
    return self;
}
- (id)okButton {
    return _ok;
}
- (id)cancelButton {
    return _cancel;
}
@end

@interface ColorHelper : NSObject
@end
@implementation ColorHelper
- (void)finish:(int)code {
    [[NSColorPanel sharedColorPanel] close];
    g_color_code = code;
    [NSApp stopModal];
}
- (void)onOkClicked {
    [self finish:1];
}
- (void)onCancelClicked {
    [self finish:0];
}
- (void)colorChanged:(id)notification {
    (void)notification;
    double part[4] = {0, 0, 0, 0};
    [[[NSColorPanel sharedColorPanel] color] getRed:&part[0] green:&part[1] blue:&part[2] alpha:&part[3]];
    g_color_picked = (int)(part[0] * 255 + 0.5) << 16 | (int)(part[1] * 255 + 0.5) << 8 | (int)(part[2] * 255 + 0.5);
    g_color_opacity = (int)(part[3] * 255 + 0.5);
    ++g_color_changes;
}
- (void)willClose:(id)notification {
    (void)notification;
    ++g_color_closes;
}
@end

static NSColorPanel* color_panel(int alpha) {
    static ColorHelper* helper;
    NSColorPanel* panel = [NSColorPanel sharedColorPanel];
    if (helper == nil) {
        helper = [ColorHelper new];
        [panel setRestorable:NO];
        NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
        [center addObserver:helper
                   selector:@selector(colorChanged:)
                       name:NSColorPanelColorDidChangeNotification
                     object:panel];
        [center addObserver:helper selector:@selector(willClose:) name:NSWindowWillCloseNotification object:panel];
        id old = [[panel contentView] retain];
        if (old == nil) return nil;
        [panel setContentView:nil];
        ColorButtons* buttons = [[ColorButtons alloc] initWithTarget:helper];
        [buttons addSubview:old];
        [panel setContentView:buttons];
        [panel setDefaultButtonCell:[[buttons okButton] cell]];
    }
    g_color_code = -1;
    g_color_changes = g_color_closes = g_color_picked = g_color_opacity = 0;
    [panel setShowsAlpha:alpha != 0];
    [panel setColor:[NSColor colorWithCalibratedRed:1 green:0.2 blue:0 alpha:alpha != 0 ? 0.4 : 1]];
    return panel;
}

// The dialog's code, or what runModalForWindow: returned when it wasn't stopped.
int probe_color_modal(int alpha) {
    NSColorPanel* panel = color_panel(alpha);
    if (panel == nil) return -2;
    const NSInteger ended = [NSApp runModalForWindow:panel];
    return ended == -1000 ? g_color_code : (int)ended;
}
int probe_color_show(void) {
    [color_panel(0) makeKeyAndOrderFront:nil];
    return [[NSColorPanel sharedColorPanel] isVisible];
}
int probe_color_close(void) {
    [[NSColorPanel sharedColorPanel] close];
    return [[NSColorPanel sharedColorPanel] isVisible];
}
int probe_color_visible(void) { return [[NSColorPanel sharedColorPanel] isVisible]; }
int probe_color_code(void) { return g_color_code; }
int probe_color_changes(void) { return g_color_changes; }
int probe_color_closes(void) { return g_color_closes; }
int probe_color_picked(void) { return g_color_picked; }
int probe_color_opacity(void) { return g_color_opacity; }
