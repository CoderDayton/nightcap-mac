// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// An Objective-C library loaded with dlopen after the program started.

typedef struct objc_class* Class;

@interface NSObject {
  Class isa;
}
@end

@interface NightcapRuntimePlugin : NSObject
+ (int)answer;
@end

@implementation NightcapRuntimePlugin
+ (int)answer {
  return 41;
}
@end

int plugin_objc_answer(void) { return [NightcapRuntimePlugin answer]; }
