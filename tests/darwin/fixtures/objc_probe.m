// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Objective-C classes built without an SDK; the host test sends them messages.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
typedef signed char BOOL;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)

@protocol Greeter
- (int)greet;
@end

@interface NSObject {
  Class isa;
}
+ (id)alloc;
+ (id)new;
+ (Class)class;
- (id)init;
- (id)retain;
- (void)release;
- (id)autorelease;
- (unsigned long)retainCount;
- (void)dealloc;
- (Class)class;
- (BOOL)isKindOfClass:(Class)cls;
- (BOOL)respondsToSelector:(SEL)sel;
- (BOOL)conformsToProtocol:(id)protocol;
@end

struct Triple {
  long a, b, c;
};

int g_loaded = 0;
int g_initialized = 0;
int g_deallocated = 0;

@interface Counter : NSObject <Greeter> {
  int count;
  id other;
}
+ (id)make;
- (void)increment;
- (int)value;
- (struct Triple)triple;
- (int)sum:(int)n, ...;
- (double)half:(double)x;
@end

@implementation Counter
+ (void)load {
  g_loaded += 1;
}
+ (void)initialize {
  g_initialized += 1;
}
+ (id)make {
  return [[[self alloc] init] autorelease];
}
- (void)increment {
  count += 1;
}
- (int)value {
  return count;
}
- (struct Triple)triple {
  struct Triple t = {count, count * 2, count * 3};
  return t;
}
- (int)sum:(int)n, ... {
  __builtin_va_list list;
  __builtin_va_start(list, n);
  int total = 0;
  for (int i = 0; i < n; ++i) total += __builtin_va_arg(list, int);
  __builtin_va_end(list);
  return total;
}
- (double)half:(double)x {
  return x / 2;
}
- (int)greet {
  return 7;
}
- (void)dealloc {
  g_deallocated += 1;
  [super dealloc];
}
@end

@interface Counter (Doubling)
- (int)doubled;
@end

@implementation Counter (Doubling)
- (int)doubled {
  return [self value] * 2;
}
@end

@interface Step : Counter
@end

@implementation Step
- (void)increment {
  [super increment];
  [super increment];
}
- (int)value {
  return [super value] + 100;
}
@end

int probe_load_count(void) { return g_loaded; }
int probe_initialize_count(void) { return g_initialized; }
int probe_dealloc_count(void) { return g_deallocated; }

int probe_counter(void) {
  Counter* c = [Counter new];
  [c increment];
  [c increment];
  int value = [c value];
  [c release];
  return value;
}

int probe_subclass(void) {
  Step* s = [Step new];
  [s increment];
  int value = [s value];
  [s release];
  return value;
}

int probe_category(void) {
  Counter* c = [Counter new];
  [c increment];
  [c increment];
  [c increment];
  int value = [c doubled];
  [c release];
  return value;
}

int probe_struct_return(void) {
  Counter* c = [Counter new];
  [c increment];
  [c increment];
  struct Triple t = [c triple];
  [c release];
  return (int)(t.a * 100 + t.b * 10 + t.c);
}

int probe_variadic(void) {
  Counter* c = [Counter new];
  int value = [c sum:4, 1, 2, 3, 4];
  [c release];
  return value;
}

int probe_double_return(void) {
  Counter* c = [Counter new];
  double half = [c half:5.0];
  [c release];
  return (int)(half * 10);
}

int probe_nil_message(void) {
  Counter* c = nil;
  struct Triple t = [c triple];
  return [c value] + (int)t.a + (int)[c half:3.0];
}

int probe_protocol(void) {
  Counter* c = [Counter new];
  int conforms = [c conformsToProtocol:@protocol(Greeter)];
  int greeted = [c greet];
  [c release];
  return conforms * 100 + greeted;
}

int probe_reflection(void) {
  Counter* c = [Counter new];
  int is_counter = [c isKindOfClass:[Counter class]];
  int is_step = [c isKindOfClass:[Step class]];
  int responds = [c respondsToSelector:@selector(increment)];
  int refuses = [c respondsToSelector:@selector(missing)];
  [c release];
  return is_counter * 1000 + is_step * 100 + responds * 10 + refuses;
}

int probe_retain_counts(void) {
  Counter* c = [Counter new];
  [c retain];
  [c retain];
  int count = (int)[c retainCount];
  [c release];
  [c release];
  [c release];
  return count;
}

int probe_autorelease_pool(void) {
  extern void* objc_autoreleasePoolPush(void);
  extern void objc_autoreleasePoolPop(void*);
  int before = g_deallocated;
  void* pool = objc_autoreleasePoolPush();
  [Counter make];
  [Counter make];
  int inside = g_deallocated - before;
  objc_autoreleasePoolPop(pool);
  return inside * 10 + (g_deallocated - before);
}

int main(void) { return 0; }
