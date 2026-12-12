// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Forwarding and tagged pointers, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
#define nil ((id)0)

struct Triple {
    long a, b, c;
};

@protocol Forwarded
- (long)ping:(long)n;
- (double)scale:(double)x by:(int)k;
- (struct Triple)triple:(long)n;
- (long)sum:(long)a b:(long)b c:(long)c d:(long)d e:(long)e f:(long)f g:(long)g;
@end

@interface NSObject {
    Class isa;
}
+ (id)alloc;
+ (id)new;
- (id)init;
- (id)retain;
- (void)release;
- (id)autorelease;
- (unsigned long)retainCount;
@end

@interface Back : NSObject <Forwarded>
@end
@implementation Back
- (long)ping:(long)n {
    return n + 100;
}
- (double)scale:(double)x by:(int)k {
    return x * k;
}
- (struct Triple)triple:(long)n {
    struct Triple t = {n, n * 2, n * 3};
    return t;
}
- (long)sum:(long)a b:(long)b c:(long)c d:(long)d e:(long)e f:(long)f g:(long)g {
    return a + b + c + d + e + f + g;
}
@end

@interface Front : NSObject
@end
@implementation Front
- (id)forwardingTargetForSelector:(SEL)sel {
    static id back;
    if (back == nil) back = [Back new];
    return back;
}
@end

@interface Boxed : NSObject
- (unsigned long)payload;
@end
@implementation Boxed
- (unsigned long)payload {
    return (unsigned long)self >> 4;
}
@end

id g_front;

static id front(void) {
    if (g_front == nil) g_front = [Front new];
    return g_front;
}

int probe_forward_integer(void) { return (int)[(id<Forwarded>)front() ping:3]; }
int probe_forward_double(void) { return (int)[(id<Forwarded>)front() scale:2.5 by:4]; }

int probe_forward_struct(void) {
    struct Triple t = [(id<Forwarded>)front() triple:5];
    return (int)(t.a + t.b + t.c);
}

int probe_forward_stack_arguments(void) { return (int)[(id<Forwarded>)front() sum:1 b:2 c:3 d:4 e:5 f:6 g:7]; }

unsigned long probe_tagged_payload(id object) { return [(Boxed*)object payload]; }

int probe_tagged_refcounting(id object) {
    [object retain];
    [object autorelease];
    [object release];
    return (int)[object retainCount] == -1;
}

int main(void) { return 0; }
