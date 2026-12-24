// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Hello world through nightcap: libSystem output, then Foundation, then the locale and the temporary directory the
// program starts with.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef unsigned long NSUInteger;

@interface NSObject {
    Class isa;
}
@end

@interface NSString : NSObject
+ (id)stringWithFormat:(NSString*)format, ...;
- (const char*)UTF8String;
@end

extern int printf(const char*, ...);
extern char* setlocale(int, const char*);
extern char* getenv(const char*);
NSString* NSTemporaryDirectory(void);

int main(int argc, char** argv) {
    printf("hello from Mach-O, argc=%d\n", argc);
    NSString* text = [NSString stringWithFormat:@"hello from Foundation, %d", 42];
    printf("%s\n", [text UTF8String]);
    printf("locale=%s.\n", setlocale(0, 0));
    const char* temporary = getenv("TMPDIR");
    printf("TMPDIR=%s.\n", temporary != 0 ? temporary : "");
    printf("NSTemporaryDirectory=%s.\n", [NSTemporaryDirectory() UTF8String]);
    return 7;
}
