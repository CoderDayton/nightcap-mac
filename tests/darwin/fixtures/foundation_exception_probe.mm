// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Exceptions raised inside host code (Foundation, the forwarding path) must
// unwind through its frames into a Mach-O @catch.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
typedef signed char BOOL;
typedef unsigned long NSUInteger;

typedef struct {
    unsigned long state;
    id* itemsPtr;
    unsigned long* mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;

@protocol NSFastEnumeration
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState*)state objects:(id*)buffer count:(NSUInteger)len;
@end

@interface NSObject {
    Class isa;
}
+ (id)new;
- (id)autorelease;
@end

@interface NSString : NSObject
- (BOOL)isEqualToString:(NSString*)other;
@end

@interface NSException : NSObject
- (NSString*)name;
@end

@interface NSMethodSignature : NSObject
+ (id)signatureWithObjCTypes:(const char*)types;
@end

@interface NSArray : NSObject <NSFastEnumeration>
- (id)objectAtIndex:(NSUInteger)index;
@end

@interface NSMutableArray : NSArray
+ (id)array;
- (void)addObject:(id)object;
@end

@interface NSMutableDictionary : NSObject <NSFastEnumeration>
+ (id)dictionary;
- (void)setObject:(id)object forKey:(id)key;
@end

@protocol Missing
- (int)missing;
@end

@interface Thrower : NSObject
@end
@implementation Thrower
- (id)methodSignatureForSelector:(SEL)sel {
    return [NSMethodSignature signatureWithObjCTypes:"i16@0:8"];
}
- (void)forwardInvocation:(id)invocation {
    @throw self;
}
@end

namespace {
bool named(id exception, NSString* name) { return [[(NSException*)exception name] isEqualToString:name]; }
}  // namespace

int main() { return 0; }

extern "C" int probe_range_exception() {
    NSMutableArray* items = [NSMutableArray array];
    @try {
        [items objectAtIndex:3];
    } @catch (NSException* e) {
        return named(e, @"NSRangeException") ? 1 : 2;
    }
    return 0;
}

extern "C" int probe_array_mutation() {
    NSMutableArray* items = [NSMutableArray array];
    for (int i = 0; i < 3; ++i) [items addObject:@"x"];
    @try {
        for (id item in items) [items addObject:item];
    } @catch (NSException* e) {
        return named(e, @"NSGenericException") ? 1 : 2;
    }
    return 0;
}

extern "C" int probe_dictionary_mutation() {
    NSMutableDictionary* table = [NSMutableDictionary dictionary];
    [table setObject:@"v" forKey:@"a"];
    [table setObject:@"v" forKey:@"b"];
    [table setObject:@"v" forKey:@"c"];
    @try {
        for (id key in table) [table setObject:@"v" forKey:@"added"];
    } @catch (NSException* e) {
        return named(e, @"NSGenericException") ? 1 : 2;
    }
    return 0;
}

extern "C" int probe_throw_through_forwarding() {
    id<Missing> thrower = (id<Missing>)[Thrower new];
    @try {
        return [thrower missing];
    } @catch (id e) {
        return e == (id)thrower ? 1 : 2;
    }
}
