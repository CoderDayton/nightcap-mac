// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// C++ exceptions crossing Objective-C++ frames, which unwind with
// __objc_personality_v0.

struct objc_class;
typedef objc_class* Class;
typedef struct objc_object* id;

@interface NSObject {
    Class isa;
}
+ (id)new;
- (void)release;
@end

namespace {
int g_cleanups = 0;

struct Guard {
    ~Guard() { g_cleanups += 1; }
};

int throws_int() {
    Guard guard;
    throw 42;
}
}  // namespace

extern "C" int probe_cpp_through_objc_frame() {
    try {
        @try {
            return throws_int();
        } @catch (id) {
            return -1;
        }
    } catch (int value) {
        return value + 1000 * g_cleanups;
    }
}

extern "C" int probe_cpp_caught_around_objc_try() {
    try {
        @try {
            Guard guard;
            throw 7;
        } @catch (id) {
            return -1;
        }
    } catch (int value) {
        return value;
    }
    return 0;
}

extern "C" int probe_finally_runs_during_unwind() {
    int ran = 0;
    try {
        @try {
            throw 1;
        } @finally {
            ran = 1;
        }
    } catch (int) {
        return ran * 10 + g_cleanups;
    }
    return -1;
}

@interface Oops : NSObject
@end
@implementation Oops
@end

@interface Other : NSObject
@end
@implementation Other
@end

extern "C" int probe_throw_objc_object() {
    int path = 0;
    @try {
        @throw [Oops new];
    } @catch (Other*) {
        path = 1;
    } @catch (Oops* exception) {
        path = 2;
        [exception release];
    }
    return path;
}

extern "C" int probe_throw_objc_object_caught_as_id() {
    @try {
        @throw [Other new];
    } @catch (id exception) {
        [exception release];
        return 3;
    }
    return 0;
}

namespace {
struct CppBase {
    virtual ~CppBase() {}
};
}  // namespace

// A C++ class handler tests the thrown type with dynamic_cast, which reads the type_info of its vtable.
extern "C" int probe_objc_object_passes_cpp_class_catch() {
    @try {
        try {
            @throw [Oops new];
        } catch (const CppBase&) {
            return 1;
        }
    } @catch (Oops* exception) {
        [exception release];
        return 4;
    }
    return 0;
}

extern "C" int probe_cleanup_count() { return g_cleanups; }

int main() { return 0; }
