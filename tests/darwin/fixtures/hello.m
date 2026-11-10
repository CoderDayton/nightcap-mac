// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Hello world through nightcap-run: libSystem output, then Foundation.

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

int main(int argc, char** argv) {
  printf("hello from Mach-O, argc=%d\n", argc);
  NSString* text = [NSString stringWithFormat:@"hello from Foundation, %d", 42];
  printf("%s\n", [text UTF8String]);
  return 7;
}
