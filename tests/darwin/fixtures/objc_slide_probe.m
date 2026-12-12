// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A subclass compiled against a smaller superclass than the host defines,
// which is how the client's own classes meet Nightcap's AppKit.

typedef struct objc_class* Class;
typedef struct objc_object* id;

@interface NSObject {
    Class isa;
}
+ (id)new;
- (void)release;
@end

// Compiled as one word; the host's is four.
@interface HostBase : NSObject {
    char pad[8];
}
@end

@interface Derived : HostBase {
    int tag;
    long other;
}
- (void)setTag:(int)value;
- (int)tag;
- (long)other;
- (void)setOther:(long)value;
@end

@implementation Derived
- (void)setTag:(int)value {
    tag = value;
}
- (int)tag {
    return tag;
}
- (long)other {
    return other;
}
- (void)setOther:(long)value {
    other = value;
}
@end

int probe_slide(void) {
    Derived* d = [Derived new];
    [d setTag:5];
    [d setOther:70000];
    int ok = [d tag] == 5 && [d other] == 70000;
    [d release];
    return ok;
}

int main(void) { return 0; }
