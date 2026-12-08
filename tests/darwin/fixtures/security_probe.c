// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Keychain and CoreText calls as Mach-O code makes them, built without an SDK.

typedef unsigned long size_t;
extern size_t strlen(const char* text);
extern void* memcpy(void* to, const void* from, size_t size);

typedef const void* CFTypeRef;
typedef const struct __CFString* CFStringRef;
typedef const struct __CFData* CFDataRef;
typedef const struct __CFDictionary* CFDictionaryRef;
typedef unsigned long CFTypeID;
typedef long CFIndex;
typedef int OSStatus;
typedef unsigned char Boolean;

extern const void* kCFTypeDictionaryKeyCallBacks;
extern const void* kCFTypeDictionaryValueCallBacks;
extern const CFTypeRef kCFBooleanTrue;
extern const CFTypeRef kSecClass;
extern const CFTypeRef kSecClassGenericPassword;
extern const CFTypeRef kSecAttrAccount;
extern const CFTypeRef kSecAttrAccessible;
extern const CFTypeRef kSecAttrAccessibleAfterFirstUnlock;
extern const CFTypeRef kSecReturnData;
extern const CFTypeRef kSecValueData;

extern CFDictionaryRef CFDictionaryCreate(CFTypeRef allocator, const void** keys, const void** values, CFIndex count,
                                          const void* key_callbacks, const void* value_callbacks);
extern CFStringRef CFStringCreateWithCString(CFTypeRef allocator, const char* text, unsigned encoding);
extern CFDataRef CFDataCreate(CFTypeRef allocator, const unsigned char* bytes, CFIndex length);
extern const unsigned char* CFDataGetBytePtr(CFDataRef data);
extern CFIndex CFDataGetLength(CFDataRef data);
extern void CFRelease(CFTypeRef object);
extern CFTypeID CFGetTypeID(CFTypeRef object);
extern CFTypeID CFStringGetTypeID(void);
extern CFTypeID CFDictionaryGetTypeID(void);
extern CFTypeID CTFontGetTypeID(void);
extern CFTypeID CTRunGetTypeID(void);

extern OSStatus SecItemAdd(CFDictionaryRef attributes, CFTypeRef* result);
extern OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef* result);
extern OSStatus SecItemDelete(CFDictionaryRef query);

enum { kUtf8 = 0x08000100 };

OSStatus probe_add(const char* account, const char* secret, int with_accessible) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    CFDataRef data = CFDataCreate(0, (const unsigned char*)secret, (CFIndex)strlen(secret));
    const void* keys[4] = {kSecClass, kSecAttrAccount, kSecValueData, kSecAttrAccessible};
    const void* values[4] = {kSecClassGenericPassword, name, data, kSecAttrAccessibleAfterFirstUnlock};
    CFDictionaryRef attributes = CFDictionaryCreate(0, keys, values, with_accessible ? 4 : 3,
                                                    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemAdd(attributes, 0);
    CFRelease(attributes);
    CFRelease(data);
    CFRelease(name);
    return status;
}

// Copies the secret into out; returns the status, or -1 when the result is not data.
OSStatus probe_read(const char* account, char* out, int capacity, int want_data) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    const void* keys[3] = {kSecClass, kSecAttrAccount, kSecReturnData};
    const void* values[3] = {kSecClassGenericPassword, name, kCFBooleanTrue};
    CFDictionaryRef query = CFDictionaryCreate(0, keys, values, want_data ? 3 : 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFTypeRef result = 0;
    OSStatus status = SecItemCopyMatching(query, &result);
    if (status == 0 && want_data) {
        if (result == 0) {
            status = -1;
        } else {
            const CFIndex length = CFDataGetLength((CFDataRef)result);
            if (length >= capacity) {
                status = -1;
            } else {
                memcpy(out, CFDataGetBytePtr((CFDataRef)result), (size_t)length);
                out[length] = 0;
            }
            CFRelease(result);
        }
    } else if (status == 0 && result != 0) {
        status = -1;
    }
    CFRelease(query);
    CFRelease(name);
    return status;
}

OSStatus probe_delete(const char* account) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    const void* keys[2] = {kSecClass, kSecAttrAccount};
    const void* values[2] = {kSecClassGenericPassword, name};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    CFRelease(name);
    return status;
}

// A class other than a generic password is not supported.
OSStatus probe_other_class(void) {
    CFStringRef name = CFStringCreateWithCString(0, "a", kUtf8);
    CFStringRef other = CFStringCreateWithCString(0, "inet", kUtf8);
    const void* keys[2] = {kSecClass, kSecAttrAccount};
    const void* values[2] = {other, name};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    CFRelease(other);
    CFRelease(name);
    return status;
}

OSStatus probe_missing_account(void) {
    const void* keys[1] = {kSecClass};
    const void* values[1] = {kSecClassGenericPassword};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    return status;
}

// 1 when the two CoreText IDs differ from each other and from every type created here.
int probe_coretext_ids(void) {
    CFStringRef text = CFStringCreateWithCString(0, "x", kUtf8);
    const CFTypeID string_id = CFGetTypeID(text);
    CFRelease(text);
    const CFTypeID font = CTFontGetTypeID(), run = CTRunGetTypeID();
    return font != run && font != string_id && run != string_id && font != CFDictionaryGetTypeID() &&
           run != CFDictionaryGetTypeID() && font == CTFontGetTypeID();
}

int main(void) { return 0; }
