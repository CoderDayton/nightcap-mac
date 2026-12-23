// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Foundation as Mach-O code uses it, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef struct objc_selector* SEL;
typedef signed char BOOL;
typedef unsigned long NSUInteger;
typedef long NSInteger;
#define nil ((id)0)
#define YES ((BOOL)1)
#define NO ((BOOL)0)

typedef struct {
    NSUInteger location;
    NSUInteger length;
} NSRange;

struct Triple {
    long a, b, c;
};

@interface NSObject {
    Class isa;
}
+ (id)alloc;
+ (id)new;
- (id)init;
- (id)retain;
- (void)release;
- (id)autorelease;
- (void)dealloc;
- (BOOL)isKindOfClass:(Class)cls;
- (BOOL)isEqual:(id)other;
- (NSUInteger)hash;
- (id)description;
- (id)copy;
- (Class)class;
+ (id)instanceMethodSignatureForSelector:(SEL)sel;
@end

@interface NSString : NSObject
+ (id)stringWithFormat:(NSString*)format, ...;
+ (id)stringWithUTF8String:(const char*)text;
- (NSUInteger)length;
- (unsigned short)characterAtIndex:(NSUInteger)index;
- (const char*)UTF8String;
- (BOOL)isEqualToString:(NSString*)other;
- (NSString*)stringByAppendingString:(NSString*)other;
- (NSRange)rangeOfString:(NSString*)other;
- (NSString*)substringWithRange:(NSRange)range;
- (NSString*)stringByAppendingPathComponent:(NSString*)component;
- (NSString*)lastPathComponent;
- (NSString*)uppercaseString;
- (id)componentsSeparatedByString:(NSString*)separator;
- (int)intValue;
@end

@interface NSMutableString : NSString
+ (id)stringWithCapacity:(NSUInteger)capacity;
+ (id)stringWithString:(NSString*)string;
- (void)appendString:(NSString*)other;
@end

@interface NSNumber : NSObject
+ (NSNumber*)numberWithInt:(int)value;
+ (NSNumber*)numberWithDouble:(double)value;
+ (NSNumber*)numberWithBool:(BOOL)value;
+ (NSNumber*)numberWithUnsignedLongLong:(unsigned long long)value;
- (int)intValue;
- (double)doubleValue;
- (BOOL)boolValue;
- (unsigned long long)unsignedLongLongValue;
@end

typedef struct {
    unsigned long state;
    id* itemsPtr;
    unsigned long* mutationsPtr;
    unsigned long extra[5];
} NSFastEnumerationState;

@interface NSArray : NSObject
+ (id)arrayWithObjects:(const id*)objects count:(NSUInteger)count;
+ (id)arrayWithObjects:(id)first, ...;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
- (id)objectAtIndexedSubscript:(NSUInteger)index;
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState*)state objects:(id*)buffer count:(NSUInteger)len;
@end

@interface NSMutableArray : NSArray
+ (id)array;
- (void)addObject:(id)object;
- (void)removeObjectAtIndex:(NSUInteger)index;
@end

@interface NSDictionary : NSObject
+ (id)dictionaryWithObjects:(const id*)objects forKeys:(const id*)keys count:(NSUInteger)count;
- (NSUInteger)count;
- (id)objectForKey:(id)key;
- (id)objectForKeyedSubscript:(id)key;
@end

@interface NSMutableDictionary : NSDictionary
+ (id)dictionary;
- (void)setObject:(id)object forKey:(id)key;
@end

@interface NSData : NSObject
+ (id)dataWithBytes:(const void*)bytes length:(NSUInteger)length;
- (NSUInteger)length;
- (const void*)bytes;
- (id)base64EncodedStringWithOptions:(NSUInteger)options;
@end

@interface NSCharacterSet : NSObject
+ (id)whitespaceAndNewlineCharacterSet;
@end

@interface NSJSONSerialization : NSObject
+ (id)JSONObjectWithData:(NSData*)data options:(NSUInteger)options error:(id*)error;
+ (NSData*)dataWithJSONObject:(id)object options:(NSUInteger)options error:(id*)error;
@end

@interface NSString (Extra)
- (NSString*)stringByTrimmingCharactersInSet:(id)set;
- (id)dataUsingEncoding:(NSUInteger)encoding;
@end

int probe_string_data(void) {
    NSData* data = [[NSString stringWithUTF8String:"h\xc3\xa9llo"] dataUsingEncoding:4];
    return (int)[data length] * 1000 + ((const unsigned char*)[data bytes])[1];
}

@interface NSUUID : NSObject
+ (id)UUID;
- (id)UUIDString;
@end

@interface NSLock : NSObject
- (void)lock;
- (void)unlock;
- (BOOL)tryLock;
@end

@interface NSAutoreleasePool : NSObject
- (void)drain;
@end

@interface NSMethodSignature : NSObject
+ (id)signatureWithObjCTypes:(const char*)types;
@end

@interface NSInvocation : NSObject
- (void)invokeWithTarget:(id)target;
- (void)setReturnValue:(void*)value;
- (void)getReturnValue:(void*)value;
- (SEL)selector;
- (void)getArgument:(void*)buffer atIndex:(NSInteger)index;
@end

int g_deallocated = 0;

@interface Target : NSObject
- (long)add:(long)a to:(long)b;
- (double)halve:(double)x;
- (struct Triple)triple:(long)n;
@end
@implementation Target
- (long)add:(long)a to:(long)b {
    return a + b;
}
- (double)halve:(double)x {
    return x / 2;
}
- (struct Triple)triple:(long)n {
    struct Triple t = {n, n + 1, n + 2};
    return t;
}
- (void)dealloc {
    g_deallocated++;
    [super dealloc];
}
@end

@protocol Relayed
- (long)add:(long)a to:(long)b;
- (double)halve:(double)x;
- (struct Triple)triple:(long)n;
@end

@interface Relay : NSObject {
    id target;
}
- (id)initWithTarget:(id)t;
@end
@implementation Relay
- (id)initWithTarget:(id)t {
    self = [super init];
    target = [t retain];
    return self;
}
- (id)methodSignatureForSelector:(SEL)sel {
    return [(id)[target class] instanceMethodSignatureForSelector:sel];
}
- (void)forwardInvocation:(NSInvocation*)invocation {
    [invocation invokeWithTarget:target];
}
@end

extern void NSLog(NSString* format, ...);
extern unsigned long strlen(const char*);
extern int memcmp(const void*, const void*, unsigned long);
extern void* objc_autoreleasePoolPush(void);

int probe_string_format(void) {
    NSString* s = [NSString stringWithFormat:@"%d-%s-%@-%.1f-%ld", 42, "ab", @"cd", 1.5, 12345678901L];
    return [s isEqualToString:@"42-ab-cd-1.5-12345678901"];
}

int probe_literal_length(void) { return (int)[@"hello" length] * 10 + (int)[@"héllo\U0001F600" length]; }

int probe_string_operations(void) {
    NSString* path = [@"/usr/lib" stringByAppendingPathComponent:@"libfoo.dylib"];
    NSRange r = [path rangeOfString:@"lib/"];
    NSRange window = {1, 3};
    NSString* part = [path substringWithRange:window];
    return [path isEqualToString:@"/usr/lib/libfoo.dylib"] * 1 +
           [[path lastPathComponent] isEqualToString:@"libfoo.dylib"] * 2 + (r.location == 5) * 4 +
           [part isEqualToString:@"usr"] * 8 + [[@"abc" uppercaseString] isEqualToString:@"ABC"] * 16 +
           ([@"41" intValue] == 41) * 32;
}

int probe_mutable_string(void) {
    NSMutableString* s = [NSMutableString stringWithCapacity:8];
    [s appendString:@"foo"];
    [s appendString:@"bar"];
    return [s isEqualToString:@"foobar"] && [s length] == 6;
}

int probe_number_values(void) {
    NSNumber* a = [NSNumber numberWithInt:-7];
    NSNumber* b = [NSNumber numberWithDouble:2.5];
    NSNumber* c = [NSNumber numberWithBool:YES];
    NSNumber* big = [NSNumber numberWithUnsignedLongLong:18446744073709551615ULL];
    return ([a intValue] == -7) + 2 * ([b doubleValue] == 2.5) + 4 * [c boolValue] +
           8 * ([big unsignedLongLongValue] == 18446744073709551615ULL) + 16 * [a isEqual:[NSNumber numberWithInt:-7]];
}

int probe_number_is_tagged(void) {
    const void* bits = (__bridge const void*)[NSNumber numberWithInt:5];
    return (int)((unsigned long)bits & 1);
}

int probe_literals_and_subscripts(void) {
    NSArray* array = @[ @10, @20, @30 ];
    NSDictionary* dict = @{@"a" : @1, @"b" : @2};
    return (int)[array[1] intValue] + (int)[dict[@"b"] intValue] * 100 + (int)[array count] * 1000;
}

int probe_fast_enumeration(void) {
    NSMutableArray* array = [NSMutableArray array];
    for (int i = 1; i <= 40; ++i) [array addObject:[NSNumber numberWithInt:i]];
    int sum = 0;
    for (NSNumber* n in array) sum += [n intValue];
    return sum;
}

int probe_dictionary(void) {
    NSMutableDictionary* d = [NSMutableDictionary dictionary];
    for (int i = 0; i < 100; ++i)
        [d setObject:[NSNumber numberWithInt:i] forKey:[NSString stringWithFormat:@"key%d", i]];
    [d setObject:[NSNumber numberWithInt:-1] forKey:@"key50"];
    return (int)[d count] * 1000 + (int)[[d objectForKey:@"key50"] intValue] + 1 +
           (int)[[d objectForKey:@"key99"] intValue] * 0;
}

int probe_data_base64(void) {
    NSData* data = [NSData dataWithBytes:"Many hands" length:10];
    return [[data base64EncodedStringWithOptions:0] isEqualToString:@"TWFueSBoYW5kcw=="] + 2 * ([data length] == 10);
}

int probe_uuid(void) { return (int)[[[NSUUID UUID] UUIDString] length]; }

int probe_lock(void) {
    NSLock* lock = [[NSLock alloc] init];
    [lock lock];
    int second = [lock tryLock];
    [lock unlock];
    int third = [lock tryLock];
    [lock unlock];
    [lock release];
    return second * 10 + third;
}

int probe_pool(void) {
    int before = g_deallocated;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    [[[Target alloc] init] autorelease];
    int inside = g_deallocated - before;
    [pool drain];
    return inside * 10 + (g_deallocated - before);
}

int probe_forward_invocation_integer(void) {
    Relay* relay = [[Relay alloc] initWithTarget:[Target new]];
    return (int)[(id<Relayed>)relay add:30 to:12];
}

int probe_forward_invocation_double(void) {
    Relay* relay = [[Relay alloc] initWithTarget:[Target new]];
    return (int)([(id<Relayed>)relay halve:9.0] * 10);
}

int probe_forward_invocation_struct(void) {
    Relay* relay = [[Relay alloc] initWithTarget:[Target new]];
    struct Triple t = [(id<Relayed>)relay triple:10];
    return (int)(t.a + t.b + t.c);
}

int probe_json_parse(void) {
    const char* text = "{\"a\":[1,2.5,true,null],\"b\":\"x\\u00e9\"}";
    id error = nil;
    id object = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:text length:strlen(text)]
                                                options:0
                                                  error:&error];
    if (object == nil) return -1;
    NSArray* a = object[@"a"];
    return (int)[a count] + 10 * ([a[1] doubleValue] == 2.5) + 100 * [a[2] boolValue] +
           1000 * (int)[object[@"b"] length];
}

int probe_json_serialize(void) {
    id error = nil;
    NSData* data = [NSJSONSerialization dataWithJSONObject:@{@"k" : @[ @1, @"s" ]} options:0 error:&error];
    if (data == nil) return -1;
    return memcmp([data bytes], "{\"k\":[1,\"s\"]}", 13) == 0 && [data length] == 13 ? 1 : 100 + (int)[data length];
}

int probe_trim(void) {
    return [[@"  hi \n" stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]
        isEqualToString:@"hi"];
}

typedef const void* CFTypeRef;
typedef long CFIndex;
typedef struct {
    CFIndex location, length;
} CFRange;
extern const void* kCFAllocatorDefault;
extern const void* kCFTypeArrayCallBacks;
extern const void* kCFRunLoopDefaultMode;
extern CFTypeRef CFStringCreateWithCString(const void*, const char*, unsigned);
extern CFIndex CFStringGetLength(CFTypeRef);
extern CFIndex CFStringGetCString(CFTypeRef, char*, CFIndex, unsigned);
extern CFTypeRef CFArrayCreate(const void*, const void**, CFIndex, const void*);
extern CFIndex CFArrayGetCount(CFTypeRef);
extern CFTypeRef CFArrayGetValueAtIndex(CFTypeRef, CFIndex);
extern CFTypeRef CFDictionaryCreateMutable(const void*, CFIndex, const void*, const void*);
extern void CFDictionarySetValue(CFTypeRef, CFTypeRef, CFTypeRef);
extern CFTypeRef CFDictionaryGetValue(CFTypeRef, CFTypeRef);
extern CFTypeRef CFNumberCreate(const void*, CFIndex, const void*);
extern signed char CFNumberGetValue(CFTypeRef, CFIndex, void*);
extern unsigned long CFGetTypeID(CFTypeRef);
extern unsigned long CFStringGetTypeID(void);
extern void CFRelease(CFTypeRef);
extern signed char CFStringFindWithOptions(CFTypeRef, CFTypeRef, CFRange, unsigned long, CFRange*);
extern int CFRunLoopRunInMode(const void*, double, signed char);

int probe_cf_strings(void) {
    CFTypeRef s = CFStringCreateWithCString(0, "h\xc3\xa9llo world", 0x08000100);
    char buffer[32];
    CFIndex ok = CFStringGetCString(s, buffer, sizeof buffer, 0x08000100);
    CFRange found = {0, 0};
    CFTypeRef needle = CFStringCreateWithCString(0, "WORLD", 0x0600);
    CFIndex hit = CFStringFindWithOptions(s, needle, (CFRange){0, CFStringGetLength(s)}, 1, &found);
    int result = (int)CFStringGetLength(s) + 100 * (ok && buffer[1] == (char)0xc3) +
                 1000 * (hit && found.location == 6) + 10000 * (CFGetTypeID(s) == CFStringGetTypeID());
    CFRelease(s);
    CFRelease(needle);
    return result;
}

int probe_cf_collections(void) {
    CFTypeRef a = CFStringCreateWithCString(0, "a", 0x0600), b = CFStringCreateWithCString(0, "b", 0x0600);
    const void* items[2] = {a, b};
    CFTypeRef array = CFArrayCreate(0, items, 2, kCFTypeArrayCallBacks);
    int seven = 7;
    CFTypeRef n = CFNumberCreate(0, 3, &seven);
    CFTypeRef dict = CFDictionaryCreateMutable(0, 0, 0, 0);
    CFDictionarySetValue(dict, a, n);
    int back = 0;
    CFNumberGetValue(CFDictionaryGetValue(dict, a), 3, &back);
    int result = (int)CFArrayGetCount(array) + 10 * (CFArrayGetValueAtIndex(array, 1) == b) + 100 * back;
    CFRelease(dict);
    CFRelease(n);
    CFRelease(array);
    CFRelease(a);
    CFRelease(b);
    return result;
}

int probe_cf_run_loop(void) { return CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0); }

@interface NSURL : NSObject
+ (id)URLWithString:(NSString*)string;
+ (id)URLWithString:(NSString*)string relativeToURL:(NSURL*)base;
+ (id)fileURLWithPath:(NSString*)path;
+ (id)fileURLWithPath:(NSString*)path relativeToURL:(NSURL*)base;
- (NSString*)absoluteString;
- (NSString*)path;
- (NSString*)host;
- (NSString*)query;
- (NSString*)fragment;
- (NSString*)lastPathComponent;
- (NSString*)pathExtension;
- (NSNumber*)port;
- (NSURL*)URLByAppendingPathComponent:(NSString*)component;
- (NSURL*)URLByDeletingLastPathComponent;
@end

@interface NSURLRequest : NSObject
- (NSString*)HTTPMethod;
- (NSString*)valueForHTTPHeaderField:(NSString*)field;
- (NSData*)HTTPBody;
@end

@interface NSMutableURLRequest : NSURLRequest
+ (id)requestWithURL:(NSURL*)url;
- (void)setHTTPMethod:(NSString*)method;
- (void)setValue:(NSString*)value forHTTPHeaderField:(NSString*)field;
- (void)addValue:(NSString*)value forHTTPHeaderField:(NSString*)field;
- (void)setHTTPBody:(NSData*)body;
@end

@interface NSHTTPURLResponse : NSObject
- (NSInteger)statusCode;
- (NSDictionary*)allHeaderFields;
@end

@interface NSURLConnection : NSObject
+ (NSData*)sendSynchronousRequest:(NSURLRequest*)request returningResponse:(id*)response error:(id*)error;
@end

@interface NSDate : NSObject
+ (id)dateWithTimeIntervalSince1970:(double)seconds;
- (id)dateByAddingTimeInterval:(double)seconds;
- (double)timeIntervalSince1970;
@end

int probe_date_adding(void) {
    NSDate* start = [NSDate dateWithTimeIntervalSince1970:1000.0];
    return (int)[[start dateByAddingTimeInterval:234.5] timeIntervalSince1970] +
           ([start timeIntervalSince1970] == 1000.0) * 10000;
}

@interface NSHTTPCookie : NSObject
+ (NSArray*)cookiesWithResponseHeaderFields:(NSDictionary*)fields forURL:(NSURL*)url;
+ (id)cookieWithProperties:(NSDictionary*)properties;
- (BOOL)isSessionOnly;
- (NSString*)name;
- (NSString*)value;
- (NSString*)domain;
- (NSString*)path;
@end

@interface NSHTTPCookieStorage : NSObject
+ (id)sharedHTTPCookieStorage;
- (void)setCookie:(NSHTTPCookie*)cookie;
- (void)deleteCookie:(NSHTTPCookie*)cookie;
- (NSArray*)cookiesForURL:(NSURL*)url;
- (NSUInteger)cookieAcceptPolicy;
- (void)setCookieAcceptPolicy:(NSUInteger)policy;
@end

@interface NSTask : NSObject
+ (id)launchedTaskWithLaunchPath:(NSString*)path arguments:(NSArray*)arguments;
- (void)waitUntilExit;
- (int)terminationStatus;
@end

@interface NSPredicate : NSObject
+ (id)predicateWithBlock:(BOOL (^)(id, id))block;
- (BOOL)evaluateWithObject:(id)object;
@end

@interface NSArray (Filter)
- (NSArray*)filteredArrayUsingPredicate:(NSPredicate*)predicate;
@end

@interface NSKeyedArchiver : NSObject
+ (NSData*)archivedDataWithRootObject:(id)object requiringSecureCoding:(BOOL)secure error:(id*)error;
@end

@interface NSKeyedUnarchiver : NSObject
+ (id)unarchivedObjectOfClass:(Class)cls fromData:(NSData*)data error:(id*)error;
@end

extern char* getenv(const char*);
extern int atoi(const char*);

int probe_url_resolve(void) {
    NSURL* base = [NSURL URLWithString:@"http://a/b/c/d;p?q"];
    int bits = 0;
    bits |= [[[NSURL URLWithString:@"../g" relativeToURL:base] absoluteString] isEqualToString:@"http://a/b/g"] << 0;
    bits |= [[[NSURL URLWithString:@"g?y#s" relativeToURL:base] absoluteString] isEqualToString:@"http://a/b/c/g?y#s"]
            << 1;
    bits |= [[[NSURL URLWithString:@"//g" relativeToURL:base] absoluteString] isEqualToString:@"http://g"] << 2;
    bits |= [[[NSURL URLWithString:@"?y" relativeToURL:base] absoluteString] isEqualToString:@"http://a/b/c/d;p?y"]
            << 3;
    bits |= [[[NSURL URLWithString:@"/./g/../h" relativeToURL:base] absoluteString] isEqualToString:@"http://a/h"] << 4;
    NSURL* full = [NSURL URLWithString:@"https://user@example.com:8443/p/q.txt?x=1#frag"];
    bits |= ([[full host] isEqualToString:@"example.com"] && [[full port] intValue] == 8443) << 5;
    bits |= ([[full query] isEqualToString:@"x=1"] && [[full fragment] isEqualToString:@"frag"]) << 6;
    bits |= ([[full pathExtension] isEqualToString:@"txt"] && [[full lastPathComponent] isEqualToString:@"q.txt"]) << 7;
    bits |= ([NSURL URLWithString:@"has space"] == nil) << 8;
    return bits;
}

@interface NSBundle : NSObject
+ (NSBundle*)mainBundle;
+ (NSBundle*)bundleForClass:(Class)cls;
@end

int probe_bundle_for_class(void) { return [NSBundle bundleForClass:[NSString class]] == [NSBundle mainBundle]; }

int probe_url_file(void) {
    NSURL* url = [NSURL fileURLWithPath:@"/tmp/x y/file.txt"];
    int bits = 0;
    bits |= [[url absoluteString] isEqualToString:@"file:///tmp/x%20y/file.txt"] << 0;
    bits |= [[url path] isEqualToString:@"/tmp/x y/file.txt"] << 1;
    bits |= [[[url URLByDeletingLastPathComponent] path] isEqualToString:@"/tmp/x y"] << 2;
    bits |= [[[[url URLByDeletingLastPathComponent] URLByAppendingPathComponent:@"b.png"] path]
                isEqualToString:@"/tmp/x y/b.png"]
            << 3;
    NSURL* dir = [NSURL fileURLWithPath:@"/tmp/"];
    bits |= [[[NSURL fileURLWithPath:@"sub/c" relativeToURL:dir] path] isEqualToString:@"/tmp/sub/c"] << 4;
    return bits;
}

@interface NSURLComponents : NSObject
+ (id)componentsWithString:(NSString*)string;
- (void)setScheme:(NSString*)scheme;
- (void)setHost:(NSString*)host;
- (void)setPath:(NSString*)path;
- (void)setQuery:(NSString*)query;
- (void)setPort:(NSNumber*)port;
- (NSString*)host;
- (NSString*)path;
- (NSString*)percentEncodedPath;
- (NSArray*)queryItems;
- (NSURL*)URL;
@end

@interface NSURLQueryItem : NSObject
- (NSString*)name;
- (NSString*)value;
@end

// Studio reads its pages' messages this way: the msg items' values.
int probe_url_query_items(void) {
    NSURLComponents* url = [NSURLComponents componentsWithString:@"https://h.example/m?msg0=%7Ba%3D1&x&msg1=&b+c=d=e"];
    NSArray* items = [url queryItems];
    int bits = 0;
    bits |= ([items count] == 4) << 0;
    int at = 0;
    for (NSURLQueryItem* item in items) {
        NSString* name = [item name];
        NSString* value = [item value];
        if (at == 0) bits |= ([name isEqualToString:@"msg0"] && [value isEqualToString:@"{a=1"]) << 1;
        if (at == 1) bits |= ([name isEqualToString:@"x"] && value == nil) << 2;
        if (at == 2) bits |= ([name isEqualToString:@"msg1"] && value != nil && [value length] == 0) << 3;
        if (at == 3) bits |= ([name isEqualToString:@"b+c"] && [value isEqualToString:@"d=e"]) << 4;
        at++;
    }
    bits |= ([[NSURLComponents componentsWithString:@"https://h.example/m"] queryItems] == nil) << 5;
    NSArray* none = [[NSURLComponents componentsWithString:@"https://h.example/m?"] queryItems];
    bits |= (none != nil && [none count] == 0) << 6;
    return bits;
}

// Studio builds its cookie store's key this way; a nil URL fails its start-up.
int probe_url_components(void) {
    NSURLComponents* built = [[NSURLComponents alloc] init];
    [built setScheme:@"https"];
    [built setHost:@"www.roblox.com"];
    [built setPath:@"/a b"];
    [built setQuery:@"x=1"];
    int bits = 0;
    bits |= [[[built URL] absoluteString] isEqualToString:@"https://www.roblox.com/a%20b?x=1"] << 0;
    [built setPort:[NSNumber numberWithInt:8080]];
    bits |= ([[[built URL] port] intValue] == 8080) << 1;
    NSURLComponents* parsed = [NSURLComponents componentsWithString:@"http://h.example/p%2Fq"];
    bits |= [[parsed host] isEqualToString:@"h.example"] << 2;
    bits |= [[parsed percentEncodedPath] isEqualToString:@"/p%2Fq"] << 3;
    bits |= [[parsed path] isEqualToString:@"/p/q"] << 4;
    bits |= ([NSURLComponents componentsWithString:@"http://bad host/"] == nil) << 5;
    return bits;
}

typedef struct {
    double x, y, width, height;
} ProbeRect;

@interface NSValue : NSObject
+ (id)valueWithRect:(ProbeRect)rect;
+ (id)valueWithRange:(NSRange)range;
+ (id)valueWithPointer:(const void*)pointer;
- (ProbeRect)rectValue;
- (NSRange)rangeValue;
- (void*)pointerValue;
- (const char*)objCType;
- (BOOL)isEqual:(id)other;
@end

int probe_values(void) {
    static int target;
    NSValue* rect = [NSValue valueWithRect:(ProbeRect){1, 2, 3, 4}];
    ProbeRect r = [rect rectValue];
    NSRange range = [[NSValue valueWithRange:(NSRange){5, 6}] rangeValue];
    int bits = 0;
    bits |= (r.x == 1 && r.y == 2 && r.width == 3 && r.height == 4) << 0;
    bits |= (range.location == 5 && range.length == 6) << 1;
    bits |= ([[NSValue valueWithPointer:&target] pointerValue] == &target) << 2;
    bits |= [rect isEqual:[NSValue valueWithRect:(ProbeRect){1, 2, 3, 4}]] << 3;
    bits |= ![rect isEqual:[NSValue valueWithRect:(ProbeRect){1, 2, 3, 5}]] << 4;
    bits |= ([rect objCType][0] == '{') << 5;
    return bits;
}

@interface NSString (Contents)
+ (id)stringWithContentsOfFile:(NSString*)path encoding:(NSUInteger)encoding error:(id*)error;
+ (id)stringWithContentsOfURL:(NSURL*)url encoding:(NSUInteger)encoding error:(id*)error;
@end

// `path` holds the text "shader source". Web URLs and missing files give nil.
int probe_string_contents(const char* path) {
    NSString* file = [NSString stringWithUTF8String:path];
    id error = (id)1;
    int bits = 0;
    bits |= [[NSString stringWithContentsOfFile:file encoding:4 error:&error] isEqualToString:@"shader source"] << 0;
    bits |= (error == nil) << 1;
    bits |= [[NSString stringWithContentsOfURL:[NSURL fileURLWithPath:file] encoding:4
                                         error:0] isEqualToString:@"shader source"]
            << 2;
    bits |= ([NSString stringWithContentsOfURL:[NSURL URLWithString:@"http://h/x"] encoding:4 error:&error] == nil)
            << 3;
    bits |=
        ([NSString stringWithContentsOfURL:[NSURL fileURLWithPath:@"/nonexistent/nightcap"] encoding:4 error:0] == nil)
        << 4;
    bits |= ([NSString stringWithContentsOfURL:nil encoding:4 error:0] == nil) << 5;
    return bits;
}

int probe_request(void) {
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@"http://h/"]];
    [request setHTTPMethod:@"POST"];
    [request setValue:@"a" forHTTPHeaderField:@"X-One"];
    [request addValue:@"b" forHTTPHeaderField:@"x-one"];
    [request setHTTPBody:[NSData dataWithBytes:"hi" length:2]];
    return [[request HTTPMethod] isEqualToString:@"POST"] +
           2 * [[request valueForHTTPHeaderField:@"X-ONE"] isEqualToString:@"a,b"] +
           4 * ([[request HTTPBody] length] == 2);
}

int probe_cookies(void) {
    NSURL* url = [NSURL URLWithString:@"https://www.example.com/a/b"];
    NSDictionary* fields = @{@"Set-Cookie" : @"sid=abc; Path=/a; Domain=example.com; Secure"};
    NSArray* cookies = [NSHTTPCookie cookiesWithResponseHeaderFields:fields forURL:url];
    NSHTTPCookie* cookie = [cookies objectAtIndex:0];
    [[NSHTTPCookieStorage sharedHTTPCookieStorage] setCookie:cookie];
    int bits = [[cookie name] isEqualToString:@"sid"] + 2 * [[cookie value] isEqualToString:@"abc"];
    bits |= ([[[NSHTTPCookieStorage sharedHTTPCookieStorage] cookiesForURL:url] count] == 1) << 2;
    bits |= ([[[NSHTTPCookieStorage sharedHTTPCookieStorage]
                 cookiesForURL:[NSURL URLWithString:@"http://www.example.com/a"]] count] == 0)
            << 3;
    bits |= ([[[NSHTTPCookieStorage sharedHTTPCookieStorage] cookiesForURL:[NSURL URLWithString:@"https://other.org/a"]]
                 count] == 0)
            << 4;
    return bits;
}

int probe_cookie_policy(void) {
    NSHTTPCookieStorage* storage = [NSHTTPCookieStorage sharedHTTPCookieStorage];
    NSURL* url = [NSURL URLWithString:@"https://policy.example/"];
    NSDictionary* fields = @{@"Set-Cookie" : @"p=1; Path=/"};
    id cookie = [[NSHTTPCookie cookiesWithResponseHeaderFields:fields forURL:url] objectAtIndex:0];
    int bits = [storage cookieAcceptPolicy] == 0;
    [storage setCookieAcceptPolicy:1];
    [storage setCookie:cookie];
    bits |= ([storage cookieAcceptPolicy] == 1 && [[storage cookiesForURL:url] count] == 0) << 1;
    [storage setCookieAcceptPolicy:0];
    [storage setCookie:cookie];
    bits |= ([[storage cookiesForURL:url] count] == 1) << 2;
    [storage deleteCookie:cookie];
    return bits;
}

int probe_auth_cookie(void) {
    NSURL* url = [NSURL URLWithString:@"https://www.roblox.com/home"];
    NSHTTPCookieStorage* storage = [NSHTTPCookieStorage sharedHTTPCookieStorage];
    NSArray* held = [storage cookiesForURL:url];
    int bits = [held count] == 1 && [[[held objectAtIndex:0] value] isEqualToString:@"_|restored"];
    NSDictionary* fresh = @{
        @"Set-Cookie" :
            @".ROBLOSECURITY=_|fresh; Domain=.roblox.com; Path=/; Secure; Expires=Fri, 01 Jan 2100 00:00:00 GMT"
    };
    [storage setCookie:[[NSHTTPCookie cookiesWithResponseHeaderFields:fresh forURL:url] objectAtIndex:0]];
    NSDictionary* session = @{@"Set-Cookie" : @"RBXSessionTracker=abc; Domain=.roblox.com; Path=/"};
    [storage setCookie:[[NSHTTPCookie cookiesWithResponseHeaderFields:session forURL:url] objectAtIndex:0]];
    held = [storage cookiesForURL:url];
    bits |= ([held count] == 2 && [[[held objectAtIndex:0] value] isEqualToString:@"_|fresh"]) << 1;
    [storage deleteCookie:[held objectAtIndex:1]];
    NSDictionary* gone = @{
        @"Set-Cookie" : @".ROBLOSECURITY=; Domain=.roblox.com; Path=/; Secure; Expires=Thu, 01 Jan 1970 00:00:01 GMT"
    };
    [storage setCookie:[[NSHTTPCookie cookiesWithResponseHeaderFields:gone forURL:url] objectAtIndex:0]];
    bits |= ([[storage cookiesForURL:url] count] == 0) << 2;
    return bits;
}

// The restored sign-in is saved as roblox.com; the server's new one says .roblox.com.
int probe_auth_cookie_other_spelling(void) {
    NSURL* url = [NSURL URLWithString:@"https://www.roblox.com/home"];
    NSHTTPCookieStorage* storage = [NSHTTPCookieStorage sharedHTTPCookieStorage];
    int bits = [[storage cookiesForURL:url] count] == 1;
    NSDictionary* fresh = @{
        @"Set-Cookie" :
            @".ROBLOSECURITY=_|fresh; Domain=.roblox.com; Path=/; Secure; Expires=Fri, 01 Jan 2100 00:00:00 GMT"
    };
    [storage setCookie:[[NSHTTPCookie cookiesWithResponseHeaderFields:fresh forURL:url] objectAtIndex:0]];
    NSArray* held = [storage cookiesForURL:url];
    bits |= ([held count] == 1 && [[[held objectAtIndex:0] value] isEqualToString:@"_|fresh"]) << 1;
    NSHTTPCookie* bare = [NSHTTPCookie
        cookieWithProperties:@{@"Name" : @".ROBLOSECURITY", @"Value" : @"", @"Domain" : @"roblox.com", @"Path" : @"/"}];
    [storage deleteCookie:bare];
    bits |= ([[storage cookiesForURL:url] count] == 0) << 2;
    return bits;
}

// Returns how many sign-in cookies www.roblox.com gets, plus 16 when the first is "_|newer"; then deletes them.
int probe_restored_sign_ins(void) {
    NSURL* url = [NSURL URLWithString:@"https://www.roblox.com/home"];
    NSHTTPCookieStorage* storage = [NSHTTPCookieStorage sharedHTTPCookieStorage];
    NSArray* held = [storage cookiesForURL:url];
    int result = (int)[held count];
    if ([held count] > 0 && [[[held objectAtIndex:0] value] isEqualToString:@"_|newer"]) result += 16;
    for (NSHTTPCookie* cookie in held) [storage deleteCookie:cookie];
    return result;
}

int probe_cookie_expiry(void) {
    NSHTTPCookie* dated = [NSHTTPCookie cookieWithProperties:@{
        @"Name" : @"a",
        @"Value" : @"1",
        @"Domain" : @".roblox.com",
        @"Path" : @"/",
        @"Expires" : [NSDate dateWithTimeIntervalSince1970:4102444800.0]
    }];
    NSHTTPCookie* aged = [NSHTTPCookie cookieWithProperties:@{
        @"Name" : @"b",
        @"Value" : @"2",
        @"Domain" : @".roblox.com",
        @"Path" : @"/",
        @"Max-Age" : @"600"
    }];
    NSHTTPCookie* session = [NSHTTPCookie
        cookieWithProperties:@{@"Name" : @"c", @"Value" : @"3", @"Domain" : @".roblox.com", @"Path" : @"/"}];
    return ![dated isSessionOnly] + 2 * ![aged isSessionOnly] + 4 * [session isSessionOnly];
}

int probe_task(void) {
    NSArray* arguments = [NSArray arrayWithObjects:@"-c", @"exit 3", nil];
    NSTask* task = [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:arguments];
    [task waitUntilExit];
    return [task terminationStatus];
}

int probe_open_command(void) {
    NSTask* show = [NSTask launchedTaskWithLaunchPath:@"/usr/bin/open"
                                            arguments:[NSArray arrayWithObjects:@"-R", @"/a b/c.lua", nil]];
    [show waitUntilExit];
    NSTask* open = [NSTask launchedTaskWithLaunchPath:@"/usr/bin/open"
                                            arguments:[NSArray arrayWithObjects:@"/a b", nil]];
    [open waitUntilExit];
    return [show terminationStatus] | [open terminationStatus] << 1;
}

int probe_relaunch(void) {
    NSArray* arguments = [NSArray arrayWithObjects:@"-protocolString", @"roblox-player:1+launchmode:play", nil];
    NSTask* task = [NSTask launchedTaskWithLaunchPath:@"/nonexistent/RobloxPlayer.app/Contents/MacOS/RobloxPlayer"
                                            arguments:arguments];
    [task waitUntilExit];
    return [task terminationStatus];
}

int probe_predicate(void) {
    NSPredicate* predicate = [NSPredicate predicateWithBlock:^BOOL(id object, id variables) {
      return [object intValue] > 1;
    }];
    NSArray* input = [NSArray arrayWithObjects:@"1", @"2", @"3", nil];
    return (int)[[input filteredArrayUsingPredicate:predicate] count] + 10 * [predicate evaluateWithObject:@"5"];
}

int probe_archive(void) {
    NSDictionary* root = @{@"n" : [NSNumber numberWithInt:7], @"list" : [NSArray arrayWithObjects:@"a", @"b", nil]};
    id error = nil;
    NSData* data = [NSKeyedArchiver archivedDataWithRootObject:root requiringSecureCoding:YES error:&error];
    NSDictionary* back = [NSKeyedUnarchiver unarchivedObjectOfClass:[NSDictionary class] fromData:data error:&error];
    return [[back objectForKey:@"n"] intValue] + 10 * (int)[[back objectForKey:@"list"] count] +
           100 * [[[back objectForKey:@"list"] objectAtIndex:1] isEqualToString:@"b"];
}

int probe_http(void) {
    NSString* text = [NSString stringWithFormat:@"http://127.0.0.1:%s/hello?x=1", getenv("NC_HTTP_PORT")];
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:text]];
    [request setHTTPMethod:@"POST"];
    [request setValue:@"probe" forHTTPHeaderField:@"X-Probe"];
    [request setHTTPBody:[NSData dataWithBytes:"ping" length:4]];
    id response = nil;
    id error = nil;
    NSData* body = [NSURLConnection sendSynchronousRequest:request returningResponse:&response error:&error];
    if (body == nil) return -1;
    int bits = ([response statusCode] == 201) +
               2 * ([[[response allHeaderFields] objectForKey:@"X-Reply"] isEqualToString:@"yes"]);
    bits |= (memcmp([body bytes], "POST /hello?x=1|probe|ping", 26) == 0 && [body length] == 26) << 2;
    return bits;
}

int probe_http_cookies(void) {
  NSString* text = [NSString stringWithFormat:@"http://127.0.0.1:%s/login", getenv("NC_HTTP_PORT")];
  NSURL* url = [NSURL URLWithString:text];
  NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
  id response = nil;
  id error = nil;
  NSData* body = [NSURLConnection sendSynchronousRequest:request returningResponse:&response error:&error];
  if (body == nil) return -1;
  int bits = 0;
  for (NSHTTPCookie* cookie in [[NSHTTPCookieStorage sharedHTTPCookieStorage] cookiesForURL:url]) {
    if ([[cookie name] isEqualToString:@"RBXEventTrackerV2"]) bits |= 1;
    if ([[cookie name] isEqualToString:@".ROBLOSECURITY"] && [[cookie value] isEqualToString:@"_|signed"] &&
        ![cookie isSessionOnly])
      bits |= 2;
  }
  NSArray* parsed = [NSHTTPCookie cookiesWithResponseHeaderFields:[response allHeaderFields] forURL:url];
  bits |= ([parsed count] == 2) << 2;
  return bits;
}

@interface UNNotificationSettings : NSObject
- (NSInteger)authorizationStatus;
@end
@interface UNNotificationContent : NSObject
- (NSString*)title;
@end
@interface UNMutableNotificationContent : UNNotificationContent
- (void)setTitle:(NSString*)title;
- (void)setBody:(NSString*)body;
@end
@interface UNNotificationRequest : NSObject
+ (id)requestWithIdentifier:(NSString*)identifier content:(id)content trigger:(id)trigger;
- (NSString*)identifier;
@end
@interface UNUserNotificationCenter : NSObject
+ (UNUserNotificationCenter*)currentNotificationCenter;
- (void)setDelegate:(id)delegate;
- (id)delegate;
- (void)requestAuthorizationWithOptions:(NSUInteger)options completionHandler:(void (^)(BOOL, id))handler;
- (void)getNotificationSettingsWithCompletionHandler:(void (^)(UNNotificationSettings*))handler;
- (void)addNotificationRequest:(UNNotificationRequest*)request withCompletionHandler:(void (^)(id))handler;
@end

// Granted 1, authorized 2, delegate kept 4, posted with no error 8, title kept 16.
int probe_notification(void) {
    UNUserNotificationCenter* center = [UNUserNotificationCenter currentNotificationCenter];
    id delegate = [NSObject new];
    [center setDelegate:delegate];
    __block int bits = ([center delegate] == delegate) << 2;
    [center requestAuthorizationWithOptions:6
                          completionHandler:^(BOOL granted, id error) {
                            bits |= granted && error == nil;
                          }];
    [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
      bits |= ([settings authorizationStatus] == 2) << 1;
    }];
    UNMutableNotificationContent* content = [UNMutableNotificationContent new];
    [content setTitle:@"Friend request"];
    [content setBody:@"Builderman wants to be friends"];
    UNNotificationRequest* request = [UNNotificationRequest requestWithIdentifier:@"n1" content:content trigger:nil];
    bits |= [[content title] isEqualToString:@"Friend request"] << 4;
    [center addNotificationRequest:request
             withCompletionHandler:^(id error) {
               bits |= (error == nil) << 3;
             }];
    return bits;
}

extern CFTypeRef CFUUIDCreate(const void*);
extern CFTypeRef CFUUIDCreateString(const void*, CFTypeRef);
extern void objc_autoreleasePoolPop(void*);

int probe_cf_create_autoreleases_nothing(void) {
    void* before = objc_autoreleasePoolPush();
    for (int i = 0; i < 10; ++i) {
        CFTypeRef uuid = CFUUIDCreate(kCFAllocatorDefault);
        CFTypeRef text = CFUUIDCreateString(kCFAllocatorDefault, uuid);
        CFRelease(text);
        CFRelease(uuid);
    }
    void* after = objc_autoreleasePoolPush();
    long leftover = (long)((char*)after - (char*)before);
    objc_autoreleasePoolPop(after);
    objc_autoreleasePoolPop(before);
    return (int)leftover;
}

static int is_tagged_object(id object) {
    const void* bits = (__bridge const void*)object;
    return (int)((unsigned long)bits & 1);
}

int probe_short_strings_are_tagged(void) {
    NSString* small = [NSString stringWithUTF8String:"hello"];
    NSString* packed = [NSString stringWithUTF8String:"intercepts"];
    NSString* odd = [NSString stringWithUTF8String:"ZZZZZZZZZZ"];
    NSString* wide = [NSString stringWithUTF8String:"h\xc3\xa9llo"];
    NSString* longer = [NSString stringWithUTF8String:"a string over eleven"];
    NSMutableString* grows = [NSMutableString stringWithString:@"abc"];
    [grows appendString:@"def"];
    int bits = 0;
    bits |= is_tagged_object(small) << 0;
    bits |= is_tagged_object(packed) << 1;
    bits |= !is_tagged_object(odd) << 2;
    bits |= !is_tagged_object(wide) << 3;
    bits |= !is_tagged_object(longer) << 4;
    bits |= (!is_tagged_object(grows) && [grows isEqualToString:@"abcdef"]) << 5;
    bits |= ([small length] == 5 && [small characterAtIndex:4] == 'o') << 6;
    bits |= ([small isEqual:@"hello"] && [@"hello" isEqual:small] && [small hash] == [@"hello" hash]) << 7;
    bits |= ([packed isEqualToString:@"intercepts"] && [packed length] == 10) << 8;
    const char* text = [small UTF8String];
    bits |= (text == [small UTF8String] && memcmp(text, "hello", 6) == 0) << 9;
    NSDictionary* table = @{@"hello" : @1};
    bits |= ([table objectForKey:small] != nil) << 10;
    bits |= ([[small stringByAppendingString:@" world"] isEqualToString:@"hello world"]) << 11;
    return bits;
}

@interface NSFileManager : NSObject
+ (id)defaultManager;
- (BOOL)fileExistsAtPath:(NSString*)path;
- (BOOL)fileExistsAtPath:(NSString*)path isDirectory:(BOOL*)isDirectory;
- (BOOL)trashItemAtURL:(NSURL*)url resultingItemURL:(NSURL**)resulting error:(id*)error;
- (BOOL)getRelationship:(long*)relationship
       ofDirectoryAtURL:(NSURL*)directory
            toItemAtURL:(NSURL*)item
                  error:(id*)error;
@end

@interface NSError : NSObject
- (long)code;
@end

// 1 when it worked, else the error's code.
int probe_trash(void) {
    id error = nil;
    NSURL* moved = [NSURL URLWithString:@"https://unset.example"];
    BOOL ok = [[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:@"/a b/c.lua"]
                                            resultingItemURL:&moved
                                                       error:&error];
    if (moved != nil || ok != (error == nil)) return -1;
    return ok ? 1 : (int)[(NSError*)error code];
}

// Both files exist; `hidden` was handed to set_hidden_files.
int probe_hidden_file(const char* hidden, const char* shown) {
    NSFileManager* manager = [NSFileManager defaultManager];
    BOOL directory = YES;
    int bits = 0;
    bits |= ![manager fileExistsAtPath:[NSString stringWithUTF8String:hidden]] << 0;
    bits |= ![manager fileExistsAtPath:[NSString stringWithUTF8String:hidden] isDirectory:&directory] << 1;
    bits |= [manager fileExistsAtPath:[NSString stringWithUTF8String:shown]] << 2;
    bits |= [manager fileExistsAtPath:[NSString stringWithUTF8String:shown] isDirectory:&directory] << 3;
    bits |= (directory == NO) << 4;
    return bits;
}

@interface NSNotification : NSObject
+ (id)notificationWithName:(NSString*)name object:(id)object;
- (NSString*)name;
- (id)object;
@end
@interface NSOperationQueue : NSObject
+ (id)mainQueue;
@end
@interface NSNotificationCenter : NSObject
+ (NSNotificationCenter*)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(NSString*)name object:(id)object;
- (id)addObserverForName:(NSString*)name object:(id)object queue:(id)queue usingBlock:(void (^)(id))block;
- (void)postNotification:(id)notification;
- (void)postNotificationName:(NSString*)name object:(id)object;
- (void)removeObserver:(id)observer;
- (void)removeObserver:(id)observer name:(NSString*)name object:(id)object;
@end

int g_watched = 0;

@interface Watcher : NSObject
- (void)watch:(id)notification;
@end
@implementation Watcher
- (void)watch:(id)notification {
    g_watched++;
}
@end

// Plain-pointer sender registered and filtered 1, removal honours name 2, freed observer skipped 4,
// block on the main queue runs 8, notificationWithName:object: and copy 16.
int probe_notification_center(void) {
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    // Not an object: macOS only compares the sender, so its first word may be anything.
    static struct {
        unsigned long word;
    } sender = {0xdead00000000beefUL};
    Watcher* watcher = [Watcher new];
    [center addObserver:watcher selector:@selector(watch:) name:@"nc.a" object:(id)&sender];
    [center addObserver:watcher selector:@selector(watch:) name:@"nc.b" object:nil];
    g_watched = 0;
    [center postNotificationName:@"nc.a" object:nil];
    [center postNotificationName:@"nc.a" object:watcher];
    [center postNotificationName:@"nc.b" object:watcher];
    int bits = g_watched == 1;

    [center removeObserver:watcher name:@"nc.a" object:nil];
    g_watched = 0;
    [center postNotificationName:@"nc.b" object:nil];
    bits |= (g_watched == 1) << 1;
    [center removeObserver:watcher];

    Watcher* gone = [Watcher new];
    [center addObserver:gone selector:@selector(watch:) name:@"nc.c" object:nil];
    [gone release];
    g_watched = 0;
    [center postNotificationName:@"nc.c" object:nil];
    bits |= (g_watched == 0) << 2;

    __block int ran = 0;
    id token = [center addObserverForName:@"nc.d"
                                   object:nil
                                    queue:[NSOperationQueue mainQueue]
                               usingBlock:^(id note) {
                                 ran += [[note name] isEqualToString:@"nc.d"];
                               }];
    [center postNotificationName:@"nc.d" object:nil];
    [center removeObserver:token];
    [center postNotificationName:@"nc.d" object:nil];
    bits |= (ran == 1) << 3;

    id note = [NSNotification notificationWithName:@"nc.e" object:watcher];
    id copy = [note copy];
    bits |= (copy == note && [note object] == watcher && [[note name] isEqualToString:@"nc.e"]) << 4;
    [copy release];
    [watcher release];
    return bits;
}

// NSURLRelationship (0 contains, 1 same, 2 other), or minus the NSError code when the call fails.
long probe_relationship(const char* directory, const char* item) {
  long relationship = -1;
  id error = nil;
  NSURL* d = [NSURL fileURLWithPath:[NSString stringWithUTF8String:directory]];
  NSURL* i = [NSURL fileURLWithPath:[NSString stringWithUTF8String:item]];
  if (![[NSFileManager defaultManager] getRelationship:&relationship ofDirectoryAtURL:d toItemAtURL:i error:&error]) {
    return error != nil ? -[(NSError*)error code] : -1;
  }
  return relationship;
}

extern const void* kCFRunLoopCommonModes;
extern const void* CFRunLoopGetCurrent(void);
extern double CFAbsoluteTimeGetCurrent(void);
extern signed char CFEqual(CFTypeRef, CFTypeRef);
extern CFTypeRef CFArrayCreateMutable(const void*, CFIndex, const void*);
extern void CFArrayAppendValue(CFTypeRef, const void*);
extern CFIndex CFDataGetLength(CFTypeRef);
extern const unsigned char* CFDataGetBytePtr(CFTypeRef);
extern CFTypeRef CFPropertyListCreateData(const void*, CFTypeRef, CFIndex, unsigned long, CFTypeRef*);
extern CFTypeRef CFPropertyListCreateWithData(const void*, CFTypeRef, unsigned long, CFIndex*, CFTypeRef*);

// Bit 0/1: binary and XML come back equal; bit 2/3: each reports its format.
int probe_cf_property_list_round_trip(void) {
    CFTypeRef key = CFStringCreateWithCString(0, "n", 0x0600), wide_key = CFStringCreateWithCString(0, "w", 0x0600);
    CFTypeRef wide = CFStringCreateWithCString(0, "h\xc3\xa9llo & <x>", 0x08000100);
    long big = 1L << 40;
    CFTypeRef n = CFNumberCreate(0, 4, &big);
    CFTypeRef items = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
    CFArrayAppendValue(items, wide);
    CFArrayAppendValue(items, n);
    CFTypeRef dict = CFDictionaryCreateMutable(0, 0, 0, 0);
    CFDictionarySetValue(dict, key, items);
    CFDictionarySetValue(dict, wide_key, wide);
    int result = 0;
    const CFIndex formats[2] = {200, 100};
    for (int i = 0; i < 2; ++i) {
        CFTypeRef data = CFPropertyListCreateData(0, dict, formats[i], 0, 0);
        CFIndex format = 0;
        CFTypeRef back = data != 0 ? CFPropertyListCreateWithData(0, data, 0, &format, 0) : 0;
        if (back != 0 && CFEqual(back, dict)) result |= 1 << i;
        if (format == formats[i]) result |= 4 << i;
        if (back != 0) CFRelease(back);
        if (data != 0) CFRelease(data);
    }
    CFRelease(dict);
    CFRelease(items);
    CFRelease(n);
    CFRelease(wide);
    CFRelease(wide_key);
    CFRelease(key);
    return result;
}

typedef struct {
    CFIndex version;
    void* info;
    const void* retain;
    const void* release;
    const void* copy_description;
} CFContext;

extern CFTypeRef CFRunLoopObserverCreate(const void*, unsigned long, signed char, CFIndex,
                                         void (*)(CFTypeRef, unsigned long, void*), CFContext*);
extern void CFRunLoopAddObserver(const void*, CFTypeRef, const void*);
extern signed char CFRunLoopContainsObserver(const void*, CFTypeRef, const void*);
extern void CFRunLoopObserverInvalidate(CFTypeRef);
extern CFTypeRef CFRunLoopTimerCreateWithHandler(const void*, double, double, unsigned long, CFIndex,
                                                 void (^)(CFTypeRef));
extern void CFRunLoopAddTimer(const void*, CFTypeRef, const void*);

static void note_activity(CFTypeRef observer, unsigned long activity, void* info) {
    (void)observer;
    *(unsigned long*)info |= activity;
}

// Activities seen in one run, plus 0x100 when the timer fired and 0x200 when
// the invalidated observer left the loop.
int probe_cf_run_loop_observer(void) {
    unsigned long seen = 0;
    CFContext context = {0, &seen, 0, 0, 0};
    CFTypeRef observer = CFRunLoopObserverCreate(0, 0x0fffffff, 1, 0, note_activity, &context);
    const void* loop = CFRunLoopGetCurrent();
    CFRunLoopAddObserver(loop, observer, kCFRunLoopCommonModes);
    __block int fired = 0;
    CFTypeRef timer = CFRunLoopTimerCreateWithHandler(0, CFAbsoluteTimeGetCurrent() + 0.005, 0, 0, 0,
                                                      ^(CFTypeRef t) {
                                                          (void)t;
                                                          fired = 1;
                                                      });
    CFRunLoopAddTimer(loop, timer, kCFRunLoopCommonModes);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 0);
    CFRunLoopObserverInvalidate(observer);
    int result = (int)seen | (fired ? 0x100 : 0) | (CFRunLoopContainsObserver(loop, observer, kCFRunLoopCommonModes) ? 0 : 0x200);
    CFRelease(timer);
    CFRelease(observer);
    return result;
}

extern CFTypeRef CFRunLoopTimerCreate(const void*, double, double, unsigned long, CFIndex,
                                      void (*)(CFTypeRef, void*), CFContext*);
extern double CFRunLoopTimerGetInterval(CFTypeRef);
extern void CFRunLoopTimerInvalidate(CFTypeRef);

typedef struct {
    int fired, retained, released;
} TimerCounts;

static void count_fire(CFTypeRef timer, void* info) {
    (void)timer;
    ((TimerCounts*)info)->fired++;
}
static const void* count_retain(const void* info) {
    ((TimerCounts*)info)->retained++;
    return info;
}
static void count_release(const void* info) { ((TimerCounts*)info)->released++; }

// 1 the callout ran with its info, 2 the interval reads back, 4 info was
// retained once, 8 and released once the timer was gone.
int probe_cf_callout_timer(void) {
    TimerCounts counts = {0, 0, 0};
    CFContext context = {0, &counts, (const void*)count_retain, (const void*)count_release, 0};
    CFTypeRef timer = CFRunLoopTimerCreate(0, CFAbsoluteTimeGetCurrent() + 0.005, 0.25, 0, 0, count_fire, &context);
    if (timer == 0) return 0;
    CFRunLoopAddTimer(CFRunLoopGetCurrent(), timer, kCFRunLoopCommonModes);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 0);
    int result = (counts.fired == 1 ? 1 : 0) | (CFRunLoopTimerGetInterval(timer) == 0.25 ? 2 : 0) |
                 (counts.retained == 1 ? 4 : 0);
    CFRunLoopTimerInvalidate(timer);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
    CFRelease(timer);
    return result | (counts.released == 1 ? 8 : 0);
}

extern int socketpair(int, int, int, int*);
extern long write(int, const void*, unsigned long);
extern int close(int);
extern CFTypeRef CFSocketCreateWithNative(const void*, int, unsigned long,
                                          void (*)(CFTypeRef, unsigned long, CFTypeRef, const void*, void*),
                                          CFContext*);
extern CFTypeRef CFSocketCreateRunLoopSource(const void*, CFTypeRef, CFIndex);
extern void CFRunLoopAddSource(const void*, CFTypeRef, const void*);
extern void CFSocketInvalidate(CFTypeRef);
extern signed char CFSocketIsValid(CFTypeRef);

static void socket_data(CFTypeRef socket, unsigned long type, CFTypeRef address, const void* data, void* info) {
    (void)socket;
    (void)address;
    if (type == 3 && CFDataGetLength(data) == 2 && memcmp(CFDataGetBytePtr(data), "hi", 2) == 0) *(int*)info = 1;
}

// 1 when the data callback got the bytes, 2 when invalidate took, 4 when it closed the descriptor.
int probe_cf_socket_data(void) {
    int fds[2];
    if (socketpair(1, 1, 0, fds) != 0) return -1;
    int got = 0;
    CFContext context = {0, &got, 0, 0, 0};
    CFTypeRef socket = CFSocketCreateWithNative(0, fds[0], 3, socket_data, &context);
    CFTypeRef source = CFSocketCreateRunLoopSource(0, socket, 0);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    write(fds[1], "hi", 2);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    CFSocketInvalidate(socket);
    int result = got | (CFSocketIsValid(socket) ? 0 : 2) | (close(fds[0]) != 0 ? 4 : 0);
    CFRelease(source);
    CFRelease(socket);
    close(fds[1]);
    return result;
}

typedef struct {
    CFIndex version;
    void* info;
    const void *retain, *release, *copy_description, *equal, *hash, *schedule, *cancel;
    void (*perform)(void*);
} CFSourceContext;

extern CFTypeRef CFRunLoopSourceCreate(const void*, CFIndex, CFSourceContext*);
extern void CFRunLoopSourceSignal(CFTypeRef);
extern void CFRunLoopRemoveSource(const void*, CFTypeRef, const void*);

static void count_perform(void* info) { ++*(int*)info; }

// 1 an empty private mode finishes at once, 2 and runs none of the common work;
// 4 a private source is handled, 8 only in its mode; 16 the common work still runs later.
int probe_cf_private_mode(void) {
    int common = 0, private = 0;
    __block int fired = 0;
    CFTypeRef mode = CFStringCreateWithCString(0, "ProbePrivate", 0x0600);
    const void* loop = CFRunLoopGetCurrent();
    CFSourceContext common_context = {0, &common, 0, 0, 0, 0, 0, 0, 0, count_perform};
    CFSourceContext private_context = {0, &private, 0, 0, 0, 0, 0, 0, 0, count_perform};
    CFTypeRef common_source = CFRunLoopSourceCreate(0, 0, &common_context);
    CFTypeRef private_source = CFRunLoopSourceCreate(0, 0, &private_context);
    CFTypeRef timer = CFRunLoopTimerCreateWithHandler(0, CFAbsoluteTimeGetCurrent() - 1, 0, 0, 0, ^(CFTypeRef t) {
        (void)t;
        fired = 1;
    });
    CFRunLoopAddSource(loop, common_source, kCFRunLoopCommonModes);
    CFRunLoopAddTimer(loop, timer, kCFRunLoopCommonModes);
    CFRunLoopSourceSignal(common_source);

    int result = CFRunLoopRunInMode(mode, 0, 1) == 1 ? 1 : 0;
    CFRunLoopAddSource(loop, private_source, mode);
    CFRunLoopSourceSignal(private_source);
    if (CFRunLoopRunInMode(mode, 0, 1) == 4 && private == 1) result |= 4;
    if (common == 0 && fired == 0) result |= 2;
    CFRunLoopSourceSignal(private_source);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, 0);
    if (private == 1) result |= 8;
    if (common == 1 && fired == 1) result |= 16;

    CFRunLoopRemoveSource(loop, private_source, mode);
    CFRunLoopRemoveSource(loop, common_source, kCFRunLoopCommonModes);
    CFRelease(timer);
    CFRelease(private_source);
    CFRelease(common_source);
    CFRelease(mode);
    return result;
}

extern void CFRunLoopSourceInvalidate(CFTypeRef);

typedef struct {
    int performed, cancelled, released;
} SourceCounts;
static void counts_perform(void* info) { ++((SourceCounts*)info)->performed; }
static void counts_cancel(void* info, const void* loop, CFTypeRef mode) {
    (void)loop;
    (void)mode;
    ++((SourceCounts*)info)->cancelled;
}
static void counts_release(const void* info) { ++((SourceCounts*)info)->released; }

// A source in two of the system's modes: 1 leaving one doesn't cancel it, 2 and it still runs;
// 4 invalidating cancels it once, 8 and the loop lets go of it.
int probe_cf_source_two_common_modes(void) {
    SourceCounts counts = {0, 0, 0};
    const void* loop = CFRunLoopGetCurrent();
    CFTypeRef tracking = CFStringCreateWithCString(0, "NSEventTrackingRunLoopMode", 0x0600);
    CFSourceContext context = {0,        &counts, 0, (const void*)counts_release,
                               0,        0,       0, 0,
                               (const void*)counts_cancel, counts_perform};
    CFTypeRef source = CFRunLoopSourceCreate(0, 0, &context);
    CFRunLoopAddSource(loop, source, kCFRunLoopDefaultMode);
    CFRunLoopAddSource(loop, source, tracking);
    CFRunLoopRemoveSource(loop, source, tracking);
    int result = counts.cancelled == 0 ? 1 : 0;
    CFRunLoopSourceSignal(source);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, 0);
    if (counts.performed == 1) result |= 2;
    CFRunLoopAddSource(loop, source, tracking);
    CFRunLoopSourceInvalidate(source);
    if (counts.cancelled == 1) result |= 4;
    CFRelease(source);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, 0);
    if (counts.released == 1) result |= 8;
    CFRelease(tracking);
    return result;
}

// 1 a run in a private mode waits for its timer and fires it, 2 then finishes with none left;
// 4 the default mode never fires it.
int probe_cf_private_timer(void) {
    __block int fired = 0;
    CFTypeRef mode = CFStringCreateWithCString(0, "ProbePrivateTimer", 0x0600);
    const void* loop = CFRunLoopGetCurrent();
    CFTypeRef timer = CFRunLoopTimerCreateWithHandler(0, CFAbsoluteTimeGetCurrent() + 0.02, 0, 0, 0, ^(CFTypeRef t) {
        (void)t;
        ++fired;
    });
    CFRunLoopAddTimer(loop, timer, mode);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 0);
    int result = fired == 0 ? 4 : 0;
    const int ran = CFRunLoopRunInMode(mode, 1.0, 0);
    if (fired == 1) result |= 1;
    if (ran == 1) result |= 2;
    CFRelease(timer);
    CFRelease(mode);
    return result;
}

// 1 when a socket scheduled in two modes still delivers in one after leaving the other.
int probe_cf_socket_two_modes(void) {
    int fds[2];
    if (socketpair(1, 1, 0, fds) != 0) return -1;
    int got = 0;
    CFContext context = {0, &got, 0, 0, 0};
    CFTypeRef mode = CFStringCreateWithCString(0, "ProbePrivateSocket", 0x0600);
    CFTypeRef socket = CFSocketCreateWithNative(0, fds[0], 3, socket_data, &context);
    CFTypeRef source = CFSocketCreateRunLoopSource(0, socket, 0);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, mode);
    CFRunLoopRemoveSource(CFRunLoopGetCurrent(), source, mode);
    write(fds[1], "hi", 2);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 1);
    CFSocketInvalidate(socket);
    CFRelease(source);
    CFRelease(socket);
    CFRelease(mode);
    close(fds[1]);
    return got;
}

@protocol AttributedProbe
- (NSUInteger)length;
- (id)attributesAtIndex:(NSUInteger)index effectiveRange:(NSRange*)range;
- (NSUInteger)count;
- (id)mutableCopy;
@end

extern CFTypeRef CFAttributedStringCreateMutable(const void*, CFIndex);
extern void CFAttributedStringReplaceString(CFTypeRef, CFRange, CFTypeRef);
extern void CFAttributedStringSetAttribute(CFTypeRef, CFRange, CFTypeRef, CFTypeRef);
extern void CFAttributedStringRemoveAttribute(CFTypeRef, CFRange, CFTypeRef);

// "hello", key on 1..3, removed from 2, then " world" appended: index 3 is
// its own one-character run with the key, and 4..10 one run without.
int probe_cf_attributed_string_runs(void) {
    CFTypeRef text = CFAttributedStringCreateMutable(0, 0);
    CFTypeRef hello = CFStringCreateWithCString(0, "hello", 0x0600), world = CFStringCreateWithCString(0, " world", 0x0600);
    CFTypeRef key = CFStringCreateWithCString(0, "k", 0x0600);
    CFAttributedStringReplaceString(text, (CFRange){0, 0}, hello);
    CFAttributedStringSetAttribute(text, (CFRange){1, 3}, key, hello);
    CFAttributedStringRemoveAttribute(text, (CFRange){2, 1}, key);
    CFAttributedStringReplaceString(text, (CFRange){5, 0}, world);
    id<AttributedProbe> probe = (__bridge id)text;
    NSRange keyed = {0, 0}, plain = {0, 0};
    int result = (int)[probe length];
    result += 100 * (int)[[probe attributesAtIndex:3 effectiveRange:&keyed] count];
    result += 1000 * (keyed.location == 3 && keyed.length == 1);
    result += 10000 * ([[probe attributesAtIndex:6 effectiveRange:&plain] count] == 0 && plain.location == 4 && plain.length == 7);
    id<AttributedProbe> copied = [(id)probe copy], mutated = [(id)probe mutableCopy];
    result += 100000 * ([copied length] == 11 && [mutated length] == 11 && [[copied attributesAtIndex:3 effectiveRange:&keyed] count] == 1);
    CFRelease(key);
    CFRelease(world);
    CFRelease(hello);
    CFRelease(text);
    return result;
}

int main(void) { return 0; }
