// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFString and CFCharacterSet as Qt and Studio's text code use them, built without an SDK.

typedef const struct __CFString* CFStringRef;
typedef const struct __CFCharacterSet* CFCharacterSetRef;
typedef const struct __CFAllocator* CFAllocatorRef;
typedef const void* CFTypeRef;
typedef unsigned char Boolean;
typedef long CFIndex;
typedef unsigned short UniChar;
typedef struct {
    CFIndex location;
    CFIndex length;
} CFRange;
typedef struct {
    CFIndex version;
    void* info;
    void* retain;
    void* release;
    void* describe;
    void* (*allocate)(CFIndex size, unsigned long hint, void* info);
    void* reallocate;
    void (*deallocate)(void* pointer, void* info);
    void* preferred_size;
} CFAllocatorContext;

extern const CFAllocatorRef kCFAllocatorNull;
extern const CFStringRef kCFPreferencesAnyHost;
extern CFAllocatorRef CFAllocatorCreate(CFAllocatorRef allocator, CFAllocatorContext* context);
extern CFStringRef CFStringCreateWithCString(const void* allocator, const char* text, unsigned encoding);
extern CFIndex CFStringGetLength(CFStringRef string);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);
extern void CFRelease(CFTypeRef object);

extern const UniChar* CFStringGetCharactersPtr(CFStringRef string);
extern void CFStringGetCharacters(CFStringRef string, CFRange range, UniChar* buffer);
extern UniChar CFStringGetCharacterAtIndex(CFStringRef string, CFIndex index);
extern Boolean CFStringHasSuffix(CFStringRef string, CFStringRef suffix);
extern Boolean CFStringFindWithOptionsAndLocale(CFStringRef string, CFStringRef find, CFRange range,
                                                unsigned long options, const void* locale, CFRange* result);
extern CFStringRef CFStringCreateWithCharactersNoCopy(const void* allocator, const UniChar* chars, CFIndex count,
                                                      CFAllocatorRef deallocator);
extern CFStringRef CFStringCreateWithCStringNoCopy(const void* allocator, const char* text, unsigned encoding,
                                                   CFAllocatorRef deallocator);
extern CFStringRef CFStringCreateWithFileSystemRepresentation(const void* allocator, const char* path);
extern Boolean CFStringGetFileSystemRepresentation(CFStringRef string, char* buffer, CFIndex size);
extern CFIndex CFStringGetMaximumSizeOfFileSystemRepresentation(CFStringRef string);
extern CFRange CFStringGetRangeOfComposedCharactersAtIndex(CFStringRef string, CFIndex index);
extern CFCharacterSetRef CFCharacterSetGetPredefined(CFIndex which);
extern Boolean CFCharacterSetIsCharacterMember(CFCharacterSetRef set, UniChar c);

static const unsigned kUtf8 = 0x08000100;

static CFStringRef text(const char* value) { return CFStringCreateWithCString(0, value, kUtf8); }

// Reads every character through the direct pointer, through the copy and one at a time; 1 when all agree.
const void* probe_any_host(void) { return kCFPreferencesAnyHost; }

// Qt's QSettings releases kCFPreferencesAnyHost once per instance without retaining it.
int probe_release_any_host(int times, char* out, long size) {
    for (int i = 0; i < times; ++i) CFRelease(kCFPreferencesAnyHost);
    return CFStringGetCString(kCFPreferencesAnyHost, out, size, kUtf8);
}

int probe_characters(const char* value) {
    CFStringRef string = text(value);
    const CFIndex length = CFStringGetLength(string);
    const UniChar* direct = CFStringGetCharactersPtr(string);
    UniChar copy[64] = {0};
    CFStringGetCharacters(string, (CFRange){0, length}, copy);
    int same = direct != 0 && length < 64;
    for (CFIndex i = 0; same && i < length; ++i) {
        same = direct[i] == copy[i] && copy[i] == CFStringGetCharacterAtIndex(string, i);
    }
    CFRelease(string);
    return same;
}

int probe_middle_characters(UniChar* out) {
    CFStringRef string = text("abcdef");
    CFStringGetCharacters(string, (CFRange){2, 3}, out);
    CFRelease(string);
    return 1;
}

int probe_has_suffix(const char* value, const char* suffix) { return CFStringHasSuffix(text(value), text(suffix)); }

long probe_find_folded(const char* value, const char* needle) {
    CFStringRef string = text(value);
    CFRange found = {-1, 0};
    const Boolean hit =
        CFStringFindWithOptionsAndLocale(string, text(needle), (CFRange){0, CFStringGetLength(string)}, 1, 0, &found);
    return hit ? found.location : -1;
}

static int g_freed;
static void* g_freed_pointer;
static void count_free(void* pointer, void* info) {
    (void)info;
    ++g_freed;
    g_freed_pointer = pointer;
}

// The string's text, and how many times the custom deallocator ran on the right buffer.
int probe_no_copy(char* out, long size) {
    static UniChar chars[] = {'S', 't', 'u', 'd', 'i', 'o'};
    CFAllocatorContext context = {0};
    context.deallocate = count_free;
    CFAllocatorRef owner = CFAllocatorCreate(0, &context);
    g_freed = 0;
    g_freed_pointer = 0;
    CFStringRef string = CFStringCreateWithCharactersNoCopy(0, chars, 6, owner);
    CFStringGetCString(string, out, size, kUtf8);
    CFRelease(string);
    CFRelease(owner);
    return g_freed_pointer == chars ? g_freed : -1;
}

// kCFAllocatorNull leaves the buffer to its owner: still readable after the string is gone.
int probe_no_copy_null(char* out, long size) {
    static char bytes[] = "plugins";
    CFStringRef string = CFStringCreateWithCStringNoCopy(0, bytes, kUtf8, kCFAllocatorNull);
    const Boolean ok = CFStringGetCString(string, out, size, kUtf8);
    CFRelease(string);
    return ok && bytes[0] == 'p';
}

int probe_file_system(const char* path, char* out, long size) {
    CFStringRef string = CFStringCreateWithFileSystemRepresentation(0, path);
    if (CFStringGetMaximumSizeOfFileSystemRepresentation(string) < size) {
        if (!CFStringGetFileSystemRepresentation(string, out, size)) return -1;
    }
    const Boolean small = CFStringGetFileSystemRepresentation(string, out, 2);
    CFRelease(string);
    return small ? 0 : 1;
}

CFRange probe_composed(const char* value, CFIndex index) {
    CFStringRef string = text(value);
    const CFRange range = CFStringGetRangeOfComposedCharactersAtIndex(string, index);
    CFRelease(string);
    return range;
}

int probe_member(CFIndex which, UniChar c) {
    CFCharacterSetRef set = CFCharacterSetGetPredefined(which);
    if (set == 0) return -1;
    if (CFCharacterSetGetPredefined(which) != set) return -2;
    return CFCharacterSetIsCharacterMember(set, c);
}

int main(void) { return 0; }
