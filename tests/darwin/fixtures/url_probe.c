// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFURL as Qt's file engine uses it, built without an SDK.

typedef const struct __CFString* CFStringRef;
typedef const struct __CFURL* CFURLRef;
typedef const struct __CFArray* CFArrayRef;
typedef const struct __CFDictionary* CFDictionaryRef;
typedef const struct __CFNumber* CFNumberRef;
typedef const struct __CFBoolean* CFBooleanRef;
typedef const void* CFTypeRef;
typedef unsigned char Boolean;
typedef long CFIndex;

extern const CFBooleanRef kCFBooleanTrue;
extern const CFBooleanRef kCFBooleanFalse;
extern const int kCFTypeArrayCallBacks;
extern const CFStringRef kCFURLNameKey;
extern const CFStringRef kCFURLIsHiddenKey;
extern const CFStringRef kCFURLIsPackageKey;
extern const CFStringRef kCFURLIsAliasFileKey;
extern const CFStringRef kCFURLVolumeURLKey;
extern const CFStringRef kCFURLVolumeTotalCapacityKey;
extern const CFStringRef kCFURLVolumeAvailableCapacityKey;

extern CFStringRef CFStringCreateWithCString(const void* allocator, const char* text, unsigned encoding);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);
extern CFArrayRef CFArrayCreate(const void* allocator, const void** values, CFIndex count, const void* callbacks);
extern CFIndex CFDictionaryGetCount(CFDictionaryRef dictionary);
extern Boolean CFNumberGetValue(CFNumberRef number, CFIndex type, void* out);
extern void CFRelease(CFTypeRef object);

extern CFURLRef CFURLCreateWithFileSystemPath(const void* allocator, CFStringRef path, CFIndex style,
                                              Boolean directory);
extern CFURLRef CFURLCreateFromFileSystemRepresentation(const void* allocator, const unsigned char* buffer,
                                                        CFIndex length, Boolean directory);
extern CFURLRef CFURLCreateWithString(const void* allocator, CFStringRef text, CFURLRef base);
extern CFURLRef CFURLCreateWithBytes(const void* allocator, const unsigned char* bytes, CFIndex length,
                                     unsigned encoding, CFURLRef base);
extern CFURLRef CFURLCopyAbsoluteURL(CFURLRef url);
extern CFStringRef CFURLCopyFileSystemPath(CFURLRef url, CFIndex style);
extern CFStringRef CFURLGetString(CFURLRef url);
extern CFURLRef CFURLCreateCopyDeletingLastPathComponent(const void* allocator, CFURLRef url);
extern Boolean CFURLGetFileSystemRepresentation(CFURLRef url, Boolean resolve, unsigned char* buffer, CFIndex size);
extern Boolean CFURLCopyResourcePropertyForKey(CFURLRef url, CFStringRef key, void* value, void* error);
extern CFDictionaryRef CFURLCopyResourcePropertiesForKeys(CFURLRef url, CFArrayRef keys, void* error);
typedef const struct __CFError* CFErrorRef;
extern CFIndex CFErrorGetCode(CFErrorRef error);
extern CFStringRef CFErrorGetDomain(CFErrorRef error);
extern CFStringRef CFErrorCopyDescription(CFErrorRef error);

static const unsigned kUtf8 = 0x08000100;
static const CFIndex kLongLong = 11;

static unsigned long length(const char* text) {
    unsigned long n = 0;
    while (text[n] != 0) ++n;
    return n;
}

static CFURLRef file_url(const char* path) {
    return CFURLCreateFromFileSystemRepresentation(0, (const unsigned char*)path, (CFIndex)length(path), 0);
}

static int take_string(CFStringRef text, char* out, long size) {
    if (text == 0) return 0;
    const Boolean ok = CFStringGetCString(text, out, size, kUtf8);
    CFRelease(text);
    return ok ? 1 : 0;
}

// A relative URL against a folder, made absolute, as a path.
int probe_absolute_path(const char* folder, const char* relative, char* out, long size) {
    CFURLRef base = CFURLCreateWithFileSystemPath(0, CFStringCreateWithCString(0, folder, kUtf8), 0, 1);
    CFURLRef url = CFURLCreateWithString(0, CFStringCreateWithCString(0, relative, kUtf8), base);
    if (url == 0) return 0;
    CFURLRef absolute = CFURLCopyAbsoluteURL(url);
    const int ok = take_string(CFURLCopyFileSystemPath(absolute, 0), out, size);
    CFRelease(absolute);
    CFRelease(url);
    CFRelease(base);
    return ok;
}

int probe_string_from_bytes(const char* text, char* out, long size) {
    CFURLRef url = CFURLCreateWithBytes(0, (const unsigned char*)text, (CFIndex)length(text), kUtf8, 0);
    if (url == 0) return 0;
    const Boolean ok = CFStringGetCString(CFURLGetString(url), out, size, kUtf8);
    CFRelease(url);
    return ok ? 1 : 0;
}

// 1 when the URL hands out one string for its whole life.
int probe_string_is_kept(const char* text) {
    CFURLRef url = CFURLCreateWithBytes(0, (const unsigned char*)text, (CFIndex)length(text), kUtf8, 0);
    const int kept = url != 0 && CFURLGetString(url) == CFURLGetString(url);
    CFRelease(url);
    return kept;
}

// The failed lookup's error code, its domain in out, and whether it had a description; -1 if none came back.
long probe_error(const char* url_text, char* out, long size, int* described) {
    CFURLRef url = CFURLCreateWithBytes(0, (const unsigned char*)url_text, (CFIndex)length(url_text), kUtf8, 0);
    CFStringRef name = 0;
    CFErrorRef error = 0;
    const Boolean ok = CFURLCopyResourcePropertyForKey(url, kCFURLNameKey, &name, &error);
    CFRelease(url);
    if (ok || error == 0) return -1;
    CFStringGetCString(CFErrorGetDomain(error), out, size, kUtf8);
    CFStringRef text = CFErrorCopyDescription(error);
    *described = text != 0;
    if (text != 0) CFRelease(text);
    const long code = CFErrorGetCode(error);
    CFRelease(error);
    return code;
}

int probe_parent(const char* path, char* out, long size) {
    CFURLRef url = file_url(path);
    CFURLRef parent = CFURLCreateCopyDeletingLastPathComponent(0, url);
    const Boolean ok = CFURLGetFileSystemRepresentation(parent, 1, (unsigned char*)out, size);
    CFRelease(parent);
    CFRelease(url);
    return ok ? 1 : 0;
}

// 1 or 0 for kCFBooleanTrue or kCFBooleanFalse by address, as Qt compares them; -1 for anything else, -2 on failure.
int probe_flag(const char* path, int which) {
    const CFStringRef keys[] = {kCFURLIsHiddenKey, kCFURLIsPackageKey, kCFURLIsAliasFileKey};
    CFURLRef url = file_url(path);
    CFBooleanRef value = 0;
    const Boolean ok = CFURLCopyResourcePropertyForKey(url, keys[which], &value, 0);
    CFRelease(url);
    if (!ok) return -2;
    const int result = value == kCFBooleanTrue ? 1 : value == kCFBooleanFalse ? 0 : -1;
    if (value != 0) CFRelease(value);
    return result;
}

int probe_name(const char* path, char* out, long size) {
    CFURLRef url = file_url(path);
    CFStringRef name = 0;
    const Boolean ok = CFURLCopyResourcePropertyForKey(url, kCFURLNameKey, &name, 0);
    CFRelease(url);
    return ok ? take_string(name, out, size) : 0;
}

int probe_volume(const char* path, char* out, long size) {
    CFURLRef url = file_url(path);
    CFURLRef volume = 0;
    const Boolean ok = CFURLCopyResourcePropertyForKey(url, kCFURLVolumeURLKey, &volume, 0);
    CFRelease(url);
    if (!ok || volume == 0) return 0;
    const Boolean written = CFURLGetFileSystemRepresentation(volume, 1, (unsigned char*)out, size);
    CFRelease(volume);
    return written ? 1 : 0;
}

long long probe_capacity(const char* path, int available) {
    CFURLRef url = file_url(path);
    CFNumberRef number = 0;
    const Boolean ok = CFURLCopyResourcePropertyForKey(
        url, available ? kCFURLVolumeAvailableCapacityKey : kCFURLVolumeTotalCapacityKey, &number, 0);
    CFRelease(url);
    long long bytes = -1;
    if (ok && number != 0) {
        CFNumberGetValue(number, kLongLong, &bytes);
        CFRelease(number);
    }
    return bytes;
}

// How many of name and hidden come back together; -1 when the call fails.
long probe_properties(const char* path) {
    const void* keys[] = {kCFURLNameKey, kCFURLIsHiddenKey};
    CFArrayRef list = CFArrayCreate(0, keys, 2, &kCFTypeArrayCallBacks);
    CFURLRef url = file_url(path);
    CFDictionaryRef values = CFURLCopyResourcePropertiesForKeys(url, list, 0);
    CFRelease(url);
    CFRelease(list);
    if (values == 0) return -1;
    const long count = CFDictionaryGetCount(values);
    CFRelease(values);
    return count;
}

int main(void) { return 0; }
