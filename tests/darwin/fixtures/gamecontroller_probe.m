// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
+ (Class)class;
- (id)init;
- (BOOL)isKindOfClass:(Class)cls;
@end

@interface NSString : NSObject
- (const char*)UTF8String;
@end

@interface NSArray : NSObject
+ (id)arrayWithObject:(id)object;
+ (id)arrayWithObjects:(id)first, ...;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (id)retain;
- (void)release;
@end

@interface NSSet : NSObject
- (BOOL)containsObject:(id)object;
@end

@interface NSDictionary : NSObject
- (NSUInteger)count;
- (id)objectForKey:(id)key;
@end

@interface CHHapticEventParameter : NSObject
- (id)initWithParameterID:(id)parameter value:(float)value;
- (void)release;
@end

@interface CHHapticDynamicParameter : NSObject
- (id)initWithParameterID:(id)parameter value:(float)value relativeTime:(double)time;
- (void)release;
@end

@interface CHHapticEvent : NSObject
- (id)initWithEventType:(id)type parameters:(NSArray*)parameters relativeTime:(double)time duration:(double)duration;
- (void)release;
@end

@interface CHHapticPattern : NSObject
- (id)initWithEvents:(NSArray*)events parameters:(NSArray*)parameters error:(id*)error;
- (void)release;
@end

@interface HapticPlayer : NSObject
- (BOOL)startAtTime:(double)time error:(id*)error;
- (BOOL)stopAtTime:(double)time error:(id*)error;
- (BOOL)sendParameters:(NSArray*)parameters atTime:(double)time error:(id*)error;
- (BOOL)cancelAndReturnError:(id*)error;
- (id)retain;
- (void)release;
@end

@interface CHHapticEngine : NSObject
- (BOOL)startAndReturnError:(id*)error;
- (void)stopWithCompletionHandler:(void (^)(id error))handler;
- (void)setStoppedHandler:(void (^)(NSInteger reason))handler;
- (void)setResetHandler:(void (^)(void))handler;
- (HapticPlayer*)createPlayerWithPattern:(CHHapticPattern*)pattern error:(id*)error;
- (id)retain;
- (void)release;
@end

@interface GCDeviceHaptics : NSObject
- (NSSet*)supportedLocalities;
- (CHHapticEngine*)createEngineWithLocality:(id)locality;
@end

@interface NSNotificationCenter : NSObject
+ (id)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(id)name object:(id)object;
@end

@interface GCControllerButtonInput : NSObject
- (BOOL)isAnalog;
- (BOOL)isBoundToSystemGesture;
- (float)value;
- (BOOL)isPressed;
- (void)setValueChangedHandler:(void (^)(id button, float value, BOOL pressed))handler;
- (void)setPressedChangedHandler:(void (^)(id button, float value, BOOL pressed))handler;
@end

@interface GCControllerAxisInput : NSObject
- (BOOL)isAnalog;
- (float)value;
@end

@interface GCControllerDirectionPad : NSObject
- (BOOL)isAnalog;
- (GCControllerAxisInput*)xAxis;
- (GCControllerAxisInput*)yAxis;
- (GCControllerButtonInput*)up;
- (GCControllerButtonInput*)down;
- (GCControllerButtonInput*)left;
- (GCControllerButtonInput*)right;
- (void)setValueChangedHandler:(void (^)(id pad, float x, float y))handler;
@end

@interface GCExtendedGamepad : NSObject
- (GCControllerButtonInput*)buttonA;
- (GCControllerButtonInput*)buttonB;
- (GCControllerButtonInput*)buttonX;
- (GCControllerButtonInput*)buttonY;
- (GCControllerButtonInput*)leftTrigger;
- (GCControllerDirectionPad*)dpad;
- (GCControllerDirectionPad*)leftThumbstick;
- (GCControllerDirectionPad*)rightThumbstick;
- (void)setValueChangedHandler:(void (^)(id gamepad, id element))handler;
- (NSDictionary*)buttons;
- (NSDictionary*)elements;
- (NSDictionary*)dpads;
- (NSDictionary*)axes;
- (id)objectForKeyedSubscript:(id)key;
@end

@interface GCController : NSObject
+ (NSArray*)controllers;
- (GCExtendedGamepad*)extendedGamepad;
- (id)physicalInputProfile;
- (NSString*)vendorName;
- (NSString*)productCategory;
+ (BOOL)shouldMonitorBackgroundEvents;
+ (void)setShouldMonitorBackgroundEvents:(BOOL)enabled;
- (NSInteger)playerIndex;
- (void)setPlayerIndex:(NSInteger)index;
- (void)setControllerPausedHandler:(void (^)(id controller))handler;
- (GCDeviceHaptics*)haptics;
@end

extern id GCInputButtonA;
extern id GCInputXboxPaddleOne, GCInputXboxPaddleTwo, GCInputXboxPaddleThree, GCInputXboxPaddleFour;
extern id GCControllerDidConnectNotification;
extern id GCControllerDidDisconnectNotification;
extern id GCHapticsLocalityHandles, GCHapticsLocalityTriggers, GCHapticsLocalityLeftHandle,
    GCHapticsLocalityRightHandle;
extern id GCHapticsLocalityLeftTrigger, GCHapticsLocalityRightTrigger;
extern const float GCHapticDurationInfinite;
extern id CHHapticEventParameterIDHapticIntensity, CHHapticEventTypeHapticContinuous;
extern id CHHapticDynamicParameterIDHapticIntensityControl;

static int g_button_calls, g_pressed_calls, g_stick_calls, g_dpad_calls, g_pad_calls, g_pause_calls, g_connects,
    g_disconnects;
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
    [center addObserver:watcher
               selector:@selector(disconnected:)
                   name:GCControllerDidDisconnectNotification
                 object:nil];
    return 1;
}

int probe_controller_count(void) { return (int)[[GCController controllers] count]; }
int probe_connects(void) { return g_connects; }
int probe_disconnects(void) { return g_disconnects; }
const char* probe_vendor(void) { return [[first() vendorName] UTF8String]; }
const char* probe_product_category(void) { return [[first() productCategory] UTF8String]; }
const char* probe_input_button_a_constant(void) { return [GCInputButtonA UTF8String]; }
const char* probe_xbox_paddle_one_constant(void) { return [GCInputXboxPaddleOne UTF8String]; }
const char* probe_xbox_paddle_two_constant(void) { return [GCInputXboxPaddleTwo UTF8String]; }
const char* probe_xbox_paddle_three_constant(void) { return [GCInputXboxPaddleThree UTF8String]; }
const char* probe_xbox_paddle_four_constant(void) { return [GCInputXboxPaddleFour UTF8String]; }
int probe_physical_profile_matches_extended(void) {
    return [first() physicalInputProfile] == [first() extendedGamepad];
}
int probe_profile_button_count(void) { return (int)[[[first() physicalInputProfile] buttons] count]; }
int probe_profile_element_count(void) { return (int)[[[first() physicalInputProfile] elements] count]; }
int probe_profile_dpad_count(void) { return (int)[[[first() physicalInputProfile] dpads] count]; }
int probe_profile_axis_count(void) { return (int)[[[first() physicalInputProfile] axes] count]; }
int probe_profile_button_a_matches(void) {
    id profile = [first() physicalInputProfile];
    id buttons = [profile buttons];
    return [buttons objectForKey:@"Button A"] == [[first() extendedGamepad] buttonA];
}
int probe_profile_dpad_matches(void) {
    id profile = [first() physicalInputProfile];
    id elements = [profile elements];
    return [elements objectForKey:@"Direction Pad"] == [[first() extendedGamepad] dpad];
}
static NSString* const kDpadButtonNames[4] = {
    @"Direction Pad Up", @"Direction Pad Down", @"Direction Pad Left", @"Direction Pad Right"};
int probe_profile_dpad_buttons_match(void) {
    id buttons = [[first() physicalInputProfile] buttons];
    id dpad = [[first() extendedGamepad] dpad];
    return [buttons objectForKey:kDpadButtonNames[0]] == [dpad up] &&
           [buttons objectForKey:kDpadButtonNames[1]] == [dpad down] &&
           [buttons objectForKey:kDpadButtonNames[2]] == [dpad left] &&
           [buttons objectForKey:kDpadButtonNames[3]] == [dpad right];
}
int probe_profile_dpad_buttons_are_elements(void) {
    id profile = [first() physicalInputProfile];
    id elements = [profile elements];
    id buttons = [profile buttons];
    int found = 1;
    for (int i = 0; i < 4; ++i) {
        found &= [elements objectForKey:kDpadButtonNames[i]] == [buttons objectForKey:kDpadButtonNames[i]];
        found &= [[elements objectForKey:kDpadButtonNames[i]] isKindOfClass:[GCControllerButtonInput class]];
    }
    return found;
}
int probe_profile_dpad_pressed_mask(void) {
    id buttons = [[first() physicalInputProfile] buttons];
    int mask = 0;
    for (int i = 0; i < 4; ++i) mask |= [[buttons objectForKey:kDpadButtonNames[i]] isPressed] ? (1 << i) : 0;
    return mask;
}
int probe_profile_lookups_outlive_their_pools(void) {
    int found = 1;
    for (int i = 0; i < 64; ++i) {
        @autoreleasepool {
            found &= [[first() physicalInputProfile] objectForKeyedSubscript:GCInputButtonA] ==
                     [[first() extendedGamepad] buttonA];
        }
    }
    return found;
}
int probe_profile_elements_are_kept(void) {
    id profile = [first() physicalInputProfile];
    return [profile elements] == [profile elements];
}
int probe_left_thumbstick_is_analog(void) { return [[[first() extendedGamepad] leftThumbstick] isAnalog]; }
int probe_right_thumbstick_is_analog(void) { return [[[first() extendedGamepad] rightThumbstick] isAnalog]; }
int probe_dpad_is_analog(void) { return [[[first() extendedGamepad] dpad] isAnalog]; }
int probe_left_x_axis_is_analog(void) { return [[[[first() extendedGamepad] leftThumbstick] xAxis] isAnalog]; }
int probe_left_y_axis_is_analog(void) { return [[[[first() extendedGamepad] leftThumbstick] yAxis] isAnalog]; }
int probe_left_trigger_is_analog(void) { return [[[first() extendedGamepad] leftTrigger] isAnalog]; }
int probe_button_a_is_analog(void) { return [[[first() extendedGamepad] buttonA] isAnalog]; }
int probe_button_a_bound_to_gesture(void) { return [[[first() extendedGamepad] buttonA] isBoundToSystemGesture]; }
int probe_background_monitoring(int enabled) {
    [GCController setShouldMonitorBackgroundEvents:enabled ? YES : 0];
    return [GCController shouldMonitorBackgroundEvents];
}

int probe_player(void) {
    [first() setPlayerIndex:2];
    return (int)[first() playerIndex];
}

int probe_install(void) {
    GCExtendedGamepad* pad = [first() extendedGamepad];
    [[pad buttonA] setValueChangedHandler:^(id button, float value, BOOL pressed) {
      g_button_calls++;
    }];
    [[pad buttonA] setPressedChangedHandler:^(id button, float value, BOOL pressed) {
      g_pressed_calls++;
    }];
    [[pad leftThumbstick] setValueChangedHandler:^(id stick, float x, float y) {
      g_stick_calls++;
    }];
    [[pad dpad] setValueChangedHandler:^(id dpad, float x, float y) {
      g_dpad_calls++;
    }];
    [pad setValueChangedHandler:^(id gamepad, id element) {
      g_pad_calls++;
      g_last_element = element;
    }];
    [first() setControllerPausedHandler:^(id controller) {
      g_pause_calls++;
    }];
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

// 0..3 = buttonA, buttonB, buttonX, buttonY.
static GCControllerButtonInput* face(int which) {
    GCExtendedGamepad* pad = [first() extendedGamepad];
    switch (which) {
    case 0: return [pad buttonA];
    case 1: return [pad buttonB];
    case 2: return [pad buttonX];
    default: return [pad buttonY];
    }
}
int probe_face_pressed(int which) { return [face(which) isPressed]; }
int probe_last_is_face(int which) { return g_last_element == face(which); }
int probe_trigger_percent(void) { return (int)([[[first() extendedGamepad] leftTrigger] value] * 100.0f + 0.5f); }
int probe_stick_x_percent(void) { return (int)([[[[first() extendedGamepad] leftThumbstick] xAxis] value] * 100.0f); }
int probe_stick_y_percent(void) { return (int)([[[[first() extendedGamepad] leftThumbstick] yAxis] value] * 100.0f); }
int probe_stick_up_percent(void) {
    return (int)([[[[first() extendedGamepad] leftThumbstick] up] value] * 100.0f + 0.5f);
}
int probe_dpad_up_pressed(void) { return [[[[first() extendedGamepad] dpad] up] isPressed]; }
int probe_dpad_y_percent(void) { return (int)([[[[first() extendedGamepad] dpad] yAxis] value] * 100.0f); }

typedef struct {
    CHHapticEngine* engine;
    HapticPlayer* player;
    BOOL active;
} Motor;
static Motor g_motors[4];
static int g_stopped_calls, g_stopped_reason, g_completions;

static id locality(int which) {
    switch (which) {
    case 0: return GCHapticsLocalityLeftHandle;
    case 1: return GCHapticsLocalityRightHandle;
    case 2: return GCHapticsLocalityLeftTrigger;
    default: return GCHapticsLocalityRightTrigger;
    }
}

int probe_has_haptics(void) { return [first() haptics] != nil; }
int probe_supports(int triggers) {
    return [[[first() haptics] supportedLocalities]
        containsObject:triggers ? GCHapticsLocalityTriggers : GCHapticsLocalityHandles];
}
int probe_infinite_is_long(void) { return GCHapticDurationInfinite > 1e30f; }
int probe_stopped_calls(void) { return g_stopped_calls; }
int probe_stopped_reason(void) { return g_stopped_reason; }
int probe_completions(void) { return g_completions; }

static int motor_open(int which) {
    CHHapticEngine* engine = [[[first() haptics] createEngineWithLocality:locality(which)] retain];
    if (engine == nil) return 0;
    id error = nil;
    [engine startAndReturnError:&error];
    if (error != nil) {
        [engine release];
        return -1;
    }
    Motor* motor = &g_motors[which];
    [engine setStoppedHandler:^(NSInteger reason) {
      g_stopped_calls++;
      g_stopped_reason = (int)reason;
      [motor->player release];
      motor->player = nil;
      [motor->engine release];
      motor->engine = nil;
    }];
    [engine setResetHandler:^{
      [motor->player release];
      motor->player = nil;
      [motor->engine startAndReturnError:0];
    }];
    motor->engine = engine;
    motor->active = 0;
    return 1;
}

static int motor_set(int which, float intensity) {
    Motor* motor = &g_motors[which];
    if (motor->engine == nil) return 0;
    id error = nil;
    if (intensity == 0.0f) {
        if (motor->player != nil && motor->active) [motor->player stopAtTime:0 error:&error];
        motor->active = 0;
        return 1;
    }
    if (motor->player == nil) {
        CHHapticEventParameter* parameter =
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1.0f];
        CHHapticEvent* event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
                                                             parameters:[NSArray arrayWithObjects:parameter, nil]
                                                           relativeTime:0
                                                               duration:GCHapticDurationInfinite];
        NSArray* none = [[NSArray alloc] init];
        CHHapticPattern* pattern = [[CHHapticPattern alloc] initWithEvents:[NSArray arrayWithObject:event]
                                                                parameters:none
                                                                     error:&error];
        motor->player = [[motor->engine createPlayerWithPattern:pattern error:&error] retain];
        motor->active = 0;
        [none release];
        [pattern release];
        [event release];
        [parameter release];
        if (motor->player == nil) return -1;
    }
    CHHapticDynamicParameter* control =
        [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl
                                                        value:intensity
                                                 relativeTime:0];
    [motor->player sendParameters:[NSArray arrayWithObject:control] atTime:0 error:&error];
    [control release];
    if (!motor->active) {
        [motor->player startAtTime:0 error:&error];
        motor->active = 1;
    }
    return 1;
}

int probe_motor_open(int which) {
    int result;
    @autoreleasepool {
        result = motor_open(which);
    }
    return result;
}

int probe_motor_set(int which, float intensity) {
    int result;
    @autoreleasepool {
        result = motor_set(which, intensity);
    }
    return result;
}

int probe_motor_close(int which) {
    Motor* motor = &g_motors[which];
    if (motor->player != nil) {
        [motor->player cancelAndReturnError:0];
        [motor->player release];
        motor->player = nil;
    }
    if (motor->engine != nil) {
        [motor->engine stopWithCompletionHandler:^(id error) {
          g_completions++;
        }];
        [motor->engine release];
        motor->engine = nil;
    }
    motor->active = 0;
    return 1;
}

int probe_motor_drop_player(int which) {
    Motor* motor = &g_motors[which];
    [motor->player release];
    motor->player = nil;
    motor->active = 0;
    return 1;
}

int main(void) { return 0; }
