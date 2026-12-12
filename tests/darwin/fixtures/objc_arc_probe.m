// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// ARC-compiled code: the retain, release, weak and property calls the
// compiler inserts.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
typedef signed char BOOL;
#define nil ((id)0)

@interface NSObject {
    Class isa;
}
+ (id)alloc;
+ (id)new __attribute__((ns_returns_retained));
- (id)init;
- (id)copy;
@end

extern id objc_msgSend(id, SEL, ...);
extern SEL sel_registerName(const char*);
extern void* objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void*);
extern void objc_setAssociatedObject(id, const void*, id, unsigned long);
extern int objc_sync_enter(id);
extern int objc_sync_exit(id);

#define KEEP __attribute__((objc_precise_lifetime))

static unsigned long count_of(id object) {
    return ((unsigned long (*)(id, SEL))objc_msgSend)(object, sel_registerName("retainCount"));
}

int g_alive = 0;

@interface Value : NSObject {
@public
    int n;
}
@end

@implementation Value
- (id)init {
    g_alive += 1;
    return self;
}
- (id)copyWithZone:(void*)zone {
    Value* v = [[Value alloc] init];
    v->n = n;
    return v;
}
- (void)dealloc {
    g_alive -= 1;
}
@end

@interface Box : NSObject
@property(strong) Value* shared;
@property(nonatomic, strong) Value* local;
@property(copy) Value* copied;
@end

@implementation Box
@end

int probe_alive(void) { return g_alive; }

int probe_weak_zeroing(void) {
    __weak Value* w = nil;
    int before;
    {
        Value* KEEP v = [Value new];
        w = v;
        before = w != nil;
    }
    return before * 10 + (w != nil);
}

int probe_atomic_property(void) {
    Box* box = [Box new];
    Value* v = [Value new];
    int base = (int)count_of(v);
    box.shared = v;
    int held = (int)count_of(v);
    box.shared = nil;
    return (held - base) * 10 + ((int)count_of(v) - base);
}

int probe_nonatomic_property(void) {
    Box* box = [Box new];
    Value* v = [Value new];
    int base = (int)count_of(v);
    box.local = v;
    int held = (int)count_of(v);
    box.local = nil;
    return (held - base) * 10 + ((int)count_of(v) - base);
}

int probe_copy_property(void) {
    Box* box = [Box new];
    Value* v = [Value new];
    v->n = 9;
    box.copied = v;
    void* pool = objc_autoreleasePoolPush();
    Value* got = box.copied;
    int result = (got != v) * 100 + got->n;
    got = nil;
    objc_autoreleasePoolPop(pool);
    return result;
}

int probe_associated_object(void) {
    static char key;
    Value* v = [Value new];
    int base = (int)count_of(v);
    int inside;
    {
        NSObject* KEEP owner = [NSObject new];
        objc_setAssociatedObject(owner, &key, v, 01401);
        inside = (int)count_of(v);
    }
    return (inside - base) * 10 + ((int)count_of(v) - base);
}

int probe_sync_nested(void) {
    NSObject* lock = [NSObject new];
    int n = 0;
    objc_sync_enter(lock);
    objc_sync_enter(lock);
    n += 1;
    objc_sync_exit(lock);
    objc_sync_exit(lock);
    return n + objc_sync_exit(lock) * 10;
}

__attribute__((noinline)) static Value* make_value(void) { return [Value new]; }

int probe_return_values(void) {
    int before = g_alive;
    void* pool = objc_autoreleasePoolPush();
    void* raw = ((void* (*)(void))make_value)();
    (void)raw;
    int inside = g_alive - before;
    objc_autoreleasePoolPop(pool);
    return inside * 10 + (g_alive - before);
}

int probe_block_capture(void) {
    Value* v = [Value new];
    int base = (int)count_of(v);
    int copied;
    void (^block)(void);
    {
        id captured = v;
        block = ^{
          (void)captured;
        };
        copied = (int)count_of(v);
    }
    block = nil;
    return (copied > base) * 10 + ((int)count_of(v) == base);
}

int probe_scope_releases(void) {
    int before = g_alive;
    {
        Value* a = [Value new];
        Value* b = [Value new];
        (void)a;
        (void)b;
    }
    return g_alive - before;
}

@interface Maker : NSObject
- (Value*)make;
@end

@implementation Maker
- (Value*)make {
    return [Value new];
}
@end

int probe_returned_values_skip_the_pool(void) {
    Maker* maker = [Maker new];
    int before = g_alive;
    for (int i = 0; i < 1000; ++i) {
        Value* v = [maker make];
        (void)v;
    }
    for (int i = 0; i < 1000; ++i) [maker make];
    return g_alive - before;
}

extern int pthread_create(void*, const void*, void* (*)(void*), void*);
extern int pthread_join(void*, void**);

static void* leave_values_outside_a_pool(void* unused) {
    (void)unused;
    for (int i = 0; i < 100; ++i) (void)((void* (*)(void))make_value)();
    return 0;
}

int probe_thread_exit_drains_its_pool(void) {
    int before = g_alive;
    void* thread = 0;
    if (pthread_create(&thread, 0, leave_values_outside_a_pool, 0) != 0) return -1;
    pthread_join(thread, 0);
    return g_alive - before;
}

int main(void) { return 0; }
