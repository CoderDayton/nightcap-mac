// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Carbon's keyboard calls as Mach-O code uses them, built without an SDK.

typedef struct objc_class* Class;
typedef struct objc_object* id;
typedef signed char BOOL;
typedef unsigned long NSUInteger;
typedef const void* CFTypeRef;
typedef const struct __TISInputSource* TISInputSourceRef;
typedef const struct __CFString* CFStringRef;
#define nil ((id)0)

@interface NSObject {
    Class isa;
}
- (BOOL)isEqual:(id)other;
@end
@interface NSArray : NSObject
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
@end
@interface NSData : NSObject
- (NSUInteger)length;
@end

extern CFStringRef kTISPropertyInputSourceLanguages;
extern CFStringRef kTISPropertyUnicodeKeyLayoutData;
extern CFStringRef kTISNotifySelectedKeyboardInputSourceChanged;
extern TISInputSourceRef TISCopyCurrentKeyboardInputSource(void);
extern TISInputSourceRef TISCopyCurrentKeyboardLayoutInputSource(void);
extern void* TISGetInputSourceProperty(TISInputSourceRef source, CFStringRef key);
extern unsigned char LMGetKbdType(void);
extern unsigned char LMGetKbdLast(void);
extern int KBGetLayoutType(short keyboardType);
extern void CFRelease(CFTypeRef object);

int probe_language_is_english(void) {
    TISInputSourceRef source = TISCopyCurrentKeyboardInputSource();
    NSArray* languages = (NSArray*)TISGetInputSourceProperty(source, kTISPropertyInputSourceLanguages);
    int ok = [languages count] == 1 && [[languages objectAtIndex:0] isEqual:@"en"];
    CFRelease(source);
    return ok;
}

int probe_layout_data_length(void) {
    TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
    NSData* data = (NSData*)TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData);
    int length = (int)[data length];
    CFRelease(source);
    return length;
}

int probe_missing_source_property(void) { return TISGetInputSourceProperty(0, kTISPropertyInputSourceLanguages) == 0; }

int probe_notification_name_set(void) { return kTISNotifySelectedKeyboardInputSourceChanged != 0; }

int probe_keyboard_type(void) { return LMGetKbdType() * 1000 + LMGetKbdLast(); }

int probe_layout_type_ansi(void) { return KBGetLayoutType(LMGetKbdType()) == 0x414e5349; }

int probe_layout_type_iso(void) { return KBGetLayoutType(41) == 0x49534f20; }

int probe_layout_type_jis(void) { return KBGetLayoutType(42) == 0x4a495320; }

int main(void) { return 0; }
