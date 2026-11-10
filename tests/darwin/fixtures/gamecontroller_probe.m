// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// GameController as Mach-O code uses it, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
typedef signed char BOOL;
typedef unsigned long NSUInteger;
typedef long NSInteger;
#define nil ((id)0)
#define YES ((BOOL)1)

@interface NSObject {
  Class isa;
}
+ (id)alloc;
+ (id)new;
- (id)init;
@end

@interface NSString : NSObject
- (const char*)UTF8String;
@end

@interface NSArray : NSObject
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
@end

@interface NSNotificationCenter : NSObject
+ (id)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(id)name object:(id)object;
@end

@interface GCControllerButtonInput : NSObject
- (float)value;
- (BOOL)isPressed;
- (void)setValueChangedHandler:(void (^)(id button, float value, BOOL pressed))handler;
- (void)setPressedChangedHandler:(void (^)(id button, float value, BOOL pressed))handler;
@end

@interface GCControllerAxisInput : NSObject
- (float)value;
@end

@interface GCControllerDirectionPad : NSObject
- (GCControllerAxisInput*)xAxis;
- (GCControllerAxisInput*)yAxis;
- (GCControllerButtonInput*)up;
- (void)setValueChangedHandler:(void (^)(id pad, float x, float y))handler;
@end

@interface GCExtendedGamepad : NSObject
- (GCControllerButtonInput*)buttonA;
- (GCControllerButtonInput*)leftTrigger;
- (GCControllerDirectionPad*)dpad;
- (GCControllerDirectionPad*)leftThumbstick;
- (void)setValueChangedHandler:(void (^)(id gamepad, id element))handler;
@end

@interface GCController : NSObject
+ (NSArray*)controllers;
- (GCExtendedGamepad*)extendedGamepad;
- (NSString*)vendorName;
- (NSInteger)playerIndex;
- (void)setPlayerIndex:(NSInteger)index;
- (void)setControllerPausedHandler:(void (^)(id controller))handler;
@end

extern id GCControllerDidConnectNotification;
extern id GCControllerDidDisconnectNotification;

static int g_button_calls, g_pressed_calls, g_stick_calls, g_dpad_calls, g_pad_calls, g_pause_calls, g_connects, g_disconnects;
static id g_last_element;

@interface Watcher : NSObject
@end
@implementation Watcher
- (void)connected:(id)note {
  g_connects++;
}
- (void)disconnected:(id)note {
  g_disconnects++;
}
@end

static GCController* first(void) { return [[GCController controllers] objectAtIndex:0]; }

int probe_observe(void) {
  id watcher = [Watcher new];
  id center = [NSNotificationCenter defaultCenter];
  [center addObserver:watcher selector:@selector(connected:) name:GCControllerDidConnectNotification object:nil];
  [center addObserver:watcher selector:@selector(disconnected:) name:GCControllerDidDisconnectNotification object:nil];
  return 1;
}

int probe_controller_count(void) { return (int)[[GCController controllers] count]; }
int probe_connects(void) { return g_connects; }
int probe_disconnects(void) { return g_disconnects; }
const char* probe_vendor(void) { return [[first() vendorName] UTF8String]; }

int probe_player(void) {
  [first() setPlayerIndex:2];
  return (int)[first() playerIndex];
}

int probe_install(void) {
  GCExtendedGamepad* pad = [first() extendedGamepad];
  [[pad buttonA] setValueChangedHandler:^(id button, float value, BOOL pressed) { g_button_calls++; }];
  [[pad buttonA] setPressedChangedHandler:^(id button, float value, BOOL pressed) { g_pressed_calls++; }];
  [[pad leftThumbstick] setValueChangedHandler:^(id stick, float x, float y) { g_stick_calls++; }];
  [[pad dpad] setValueChangedHandler:^(id dpad, float x, float y) { g_dpad_calls++; }];
  [pad setValueChangedHandler:^(id gamepad, id element) {
    g_pad_calls++;
    g_last_element = element;
  }];
  [first() setControllerPausedHandler:^(id controller) { g_pause_calls++; }];
  return 1;
}

int probe_button_calls(void) { return g_button_calls; }
int probe_pressed_calls(void) { return g_pressed_calls; }
int probe_stick_calls(void) { return g_stick_calls; }
int probe_dpad_calls(void) { return g_dpad_calls; }
int probe_pad_calls(void) { return g_pad_calls; }
int probe_pause_calls(void) { return g_pause_calls; }
int probe_last_is_a(void) { return g_last_element == [[first() extendedGamepad] buttonA]; }
int probe_last_is_stick(void) { return g_last_element == [[first() extendedGamepad] leftThumbstick]; }
int probe_a_percent(void) { return (int)([[[first() extendedGamepad] buttonA] value] * 100.0f + 0.5f); }
int probe_a_pressed(void) { return [[[first() extendedGamepad] buttonA] isPressed]; }
int probe_trigger_percent(void) { return (int)([[[first() extendedGamepad] leftTrigger] value] * 100.0f + 0.5f); }
int probe_stick_x_percent(void) { return (int)([[[[first() extendedGamepad] leftThumbstick] xAxis] value] * 100.0f); }
int probe_stick_y_percent(void) { return (int)([[[[first() extendedGamepad] leftThumbstick] yAxis] value] * 100.0f); }
int probe_stick_up_percent(void) { return (int)([[[[first() extendedGamepad] leftThumbstick] up] value] * 100.0f + 0.5f); }
int probe_dpad_up_pressed(void) { return [[[[first() extendedGamepad] dpad] up] isPressed]; }
int probe_dpad_y_percent(void) { return (int)([[[[first() extendedGamepad] dpad] yAxis] value] * 100.0f); }

int main(void) { return 0; }
