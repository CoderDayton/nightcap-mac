// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Signs in, then starts itself twice as Studio does to restart; each copy prints the cookies it finds.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef unsigned long NSUInteger;

@interface NSObject {
    Class isa;
}
@end

@interface NSString : NSObject
+ (id)stringWithUTF8String:(const char*)text;
- (const char*)UTF8String;
@end

@interface NSArray : NSObject
+ (id)arrayWithObject:(id)object;
- (id)objectAtIndex:(NSUInteger)index;
- (NSUInteger)count;
@end

@interface NSDictionary : NSObject
+ (id)dictionaryWithObject:(id)object forKey:(id)key;
@end

@interface NSURL : NSObject
+ (id)URLWithString:(NSString*)text;
@end

@interface NSHTTPCookie : NSObject
+ (NSArray*)cookiesWithResponseHeaderFields:(NSDictionary*)fields forURL:(NSURL*)url;
- (NSString*)name;
- (NSString*)value;
@end

@interface NSHTTPCookieStorage : NSObject
+ (id)sharedHTTPCookieStorage;
- (void)setCookie:(NSHTTPCookie*)cookie;
- (NSArray*)cookiesForURL:(NSURL*)url;
@end

@interface NSTask : NSObject
+ (id)launchedTaskWithLaunchPath:(NSString*)path arguments:(NSArray*)arguments;
- (void)waitUntilExit;
@end

extern int printf(const char*, ...);
extern int fflush(void*);
extern int strcmp(const char*, const char*);
extern int usleep(unsigned int);

static NSURL* site(void) { return [NSURL URLWithString:@"https://www.roblox.com/home"]; }

static void save(const char* header) {
    NSDictionary* fields = [NSDictionary dictionaryWithObject:[NSString stringWithUTF8String:header]
                                                       forKey:@"Set-Cookie"];
    [[NSHTTPCookieStorage sharedHTTPCookieStorage]
        setCookie:[[NSHTTPCookie cookiesWithResponseHeaderFields:fields forURL:site()] objectAtIndex:0]];
}

static const char* find(const char* name) {
    NSArray* cookies = [[NSHTTPCookieStorage sharedHTTPCookieStorage] cookiesForURL:site()];
    for (NSUInteger i = 0; i < [cookies count]; ++i) {
        NSHTTPCookie* cookie = [cookies objectAtIndex:i];
        if (strcmp([[cookie name] UTF8String], name) == 0) return [[cookie value] UTF8String];
    }
    return "missing";
}

static void start_copy(const char* program, const char* name) {
    [[NSTask launchedTaskWithLaunchPath:[NSString stringWithUTF8String:program]
                              arguments:[NSArray arrayWithObject:[NSString stringWithUTF8String:name]]] waitUntilExit];
}

#define LATER "; Domain=.roblox.com; Path=/; Secure; Expires=Fri, 01 Jan 2100 00:00:00 GMT"

int main(int argc, char** argv) {
    if (argc > 1) {
        printf("%s: sign-in=%s copy=%s later=%s.\n", argv[1], find(".ROBLOSECURITY"), find("copy"), find("later"));
        fflush(0);
        if (strcmp(argv[1], "first") == 0) save("copy=1" LATER);
        return 0;
    }
    save(".ROBLOSECURITY=fake" LATER);
    usleep(500000);
    start_copy(argv[0], "first");
    save("later=1" LATER);
    usleep(500000);
    start_copy(argv[0], "second");
    return 0;
}
