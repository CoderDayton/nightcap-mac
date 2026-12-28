// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFBundle as Qt's startup uses it, built without an SDK.

typedef const struct __CFString* CFStringRef;
typedef const struct __CFURL* CFURLRef;
typedef const struct __CFArray* CFArrayRef;
typedef const struct __CFDictionary* CFDictionaryRef;
typedef struct __CFBundle* CFBundleRef;
typedef const void* CFTypeRef;
typedef unsigned char Boolean;
typedef long CFIndex;

extern CFStringRef CFStringCreateWithCString(const void* allocator, const char* text, unsigned encoding);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);
extern CFURLRef CFURLCreateWithFileSystemPath(const void* allocator, CFStringRef path, CFIndex style,
                                              Boolean directory);
extern Boolean CFURLGetFileSystemRepresentation(CFURLRef url, Boolean resolve, char* buffer, CFIndex size);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern const void* CFDictionaryGetValue(CFDictionaryRef dictionary, const void* key);
extern void CFRelease(CFTypeRef object);

extern CFBundleRef CFBundleGetMainBundle(void);
extern CFBundleRef CFBundleCreate(const void* allocator, CFURLRef url);
extern CFURLRef CFBundleCopyExecutableURL(CFBundleRef bundle);
extern CFURLRef CFBundleCopyBundleURL(CFBundleRef bundle);
extern CFURLRef CFBundleCopyBuiltInPlugInsURL(CFBundleRef bundle);
extern CFURLRef CFBundleCopyResourceURL(CFBundleRef bundle, CFStringRef name, CFStringRef type, CFStringRef directory);
extern CFTypeRef CFBundleGetValueForInfoDictionaryKey(CFBundleRef bundle, CFStringRef key);
extern CFDictionaryRef CFBundleCopyInfoDictionaryForURL(CFURLRef url);
extern CFArrayRef CFBundleGetAllBundles(void);
extern CFBundleRef CFBundleGetBundleWithIdentifier(CFStringRef identifier);
extern Boolean CFBundleGetPackageInfoInDirectory(CFURLRef url, unsigned* type, unsigned* creator);

typedef struct objc_object* id;
typedef struct objc_selector* SEL;
extern id objc_getClass(const char* name);
extern SEL sel_registerName(const char* name);
extern void objc_msgSend(void);

static const unsigned kUtf8 = 0x08000100;

static CFStringRef text(const char* value) { return value ? CFStringCreateWithCString(0, value, kUtf8) : 0; }

// Writes the URL's path and releases it; 0 when there is no URL.
static int take_path(CFURLRef url, char* out, long size) {
    if (url == 0) return 0;
    const Boolean ok = CFURLGetFileSystemRepresentation(url, 1, out, size);
    CFRelease(url);
    return ok ? 1 : 0;
}

int probe_bundle_url(char* out, long size) {
    return take_path(CFBundleCopyBundleURL(CFBundleGetMainBundle()), out, size);
}

int probe_plugins_url(char* out, long size) {
    return take_path(CFBundleCopyBuiltInPlugInsURL(CFBundleGetMainBundle()), out, size);
}

int probe_resource_url(const char* name, const char* type, const char* directory, char* out, long size) {
    return take_path(CFBundleCopyResourceURL(CFBundleGetMainBundle(), text(name), text(type), text(directory)), out,
                     size);
}

int probe_info_value(const char* key, char* out, long size) {
    CFTypeRef value = CFBundleGetValueForInfoDictionaryKey(CFBundleGetMainBundle(), text(key));
    return value != 0 && CFStringGetCString((CFStringRef)value, out, size, kUtf8) ? 1 : 0;
}

int probe_info_for_url(const char* path, const char* key, char* out, long size) {
    CFURLRef url = CFURLCreateWithFileSystemPath(0, text(path), 0, 1);
    CFDictionaryRef info = CFBundleCopyInfoDictionaryForURL(url);
    CFRelease(url);
    if (info == 0) return 0;
    CFStringRef value = (CFStringRef)CFDictionaryGetValue(info, text(key));
    const int ok = value != 0 && CFStringGetCString(value, out, size, kUtf8) ? 1 : 0;
    CFRelease(info);
    return ok;
}

long probe_bundle_count(void) { return CFArrayGetCount(CFBundleGetAllBundles()); }

int probe_bundle_with_identifier(const char* identifier, char* out, long size) {
    CFBundleRef bundle = CFBundleGetBundleWithIdentifier(text(identifier));
    return bundle == 0 ? 0 : take_path(CFBundleCopyBundleURL(bundle), out, size);
}

int probe_package_info(const char* path, unsigned* type, unsigned* creator) {
    CFURLRef url = CFURLCreateWithFileSystemPath(0, text(path), 0, 1);
    const Boolean found = CFBundleGetPackageInfoInDirectory(url, type, creator);
    CFRelease(url);
    return found ? 1 : 0;
}

// 1 when making a bundle for a folder gives the same object the identifier lookup does.
int probe_same_bundle(const char* path, const char* identifier) {
    CFURLRef url = CFURLCreateWithFileSystemPath(0, text(path), 0, 1);
    CFBundleRef made = CFBundleCreate(0, url);
    CFRelease(url);
    const int same = made != 0 && made == CFBundleGetBundleWithIdentifier(text(identifier));
    if (made != 0) CFRelease(made);
    return same;
}

// What Qt does when dlopen fails: 0 no bundle, 1 a bundle without an executable, 2 one with an executable.
int probe_bundle_executable(const char* path) {
    CFURLRef url = CFURLCreateWithFileSystemPath(0, text(path), 0, 0);
    CFBundleRef bundle = CFBundleCreate(0, url);
    CFRelease(url);
    if (bundle == 0) return 0;
    CFURLRef executable = CFBundleCopyExecutableURL(bundle);
    CFRelease(bundle);
    if (executable == 0) return 1;
    CFRelease(executable);
    return 2;
}

// 1 when [[NSBundle alloc] initWithPath:] gives a bundle for `path`.
int probe_init_with_path(const char* path) {
    id (*send)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
    id (*send_path)(id, SEL, CFStringRef) = (id (*)(id, SEL, CFStringRef))objc_msgSend;
    CFStringRef string = text(path);
    id bundle = send_path(send(objc_getClass("NSBundle"), sel_registerName("alloc")), sel_registerName("initWithPath:"),
                          string);
    CFRelease(string);
    if (bundle == 0) return 0;
    send(bundle, sel_registerName("release"));
    return 1;
}

int main(void) { return 0; }
