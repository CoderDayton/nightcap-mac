// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CoreServices as Mach-O code uses it, built without an SDK.

typedef const struct __CFString* CFStringRef;
typedef const struct __CFArray* CFArrayRef;
typedef const struct __CFData* CFDataRef;
typedef const void* CFTypeRef;
typedef const struct __TISInputSource* TISInputSourceRef;
typedef struct FSEventStream* FSEventStreamRef;
typedef unsigned char Boolean;
typedef long CFIndex;
typedef unsigned short UniChar;
typedef void* dispatch_queue_t;
typedef void* dispatch_semaphore_t;

extern CFStringRef kUTTagClassFilenameExtension;
extern CFStringRef kUTTypeImage;
extern CFStringRef kUTTypeMovie;
extern Boolean UTTypeConformsTo(CFStringRef type, CFStringRef conformsTo);
extern CFStringRef UTTypeCreatePreferredIdentifierForTag(CFStringRef tagClass, CFStringRef tag,
                                                         CFStringRef conformingTo);

extern int UCKeyTranslate(const void* layout, unsigned short key, unsigned short action, unsigned modifiers,
                          unsigned type, unsigned options, unsigned* deadKeyState, unsigned long maxLength,
                          unsigned long* actualLength, UniChar* output);

typedef void (*FSEventStreamCallback)(FSEventStreamRef, void*, unsigned long, void*, const unsigned*,
                                      const unsigned long long*);
extern FSEventStreamRef FSEventStreamCreate(const void* allocator, FSEventStreamCallback callback, void* context,
                                            CFArrayRef paths, unsigned long long since, double latency, unsigned flags);
extern void FSEventStreamSetDispatchQueue(FSEventStreamRef stream, dispatch_queue_t queue);
extern Boolean FSEventStreamStart(FSEventStreamRef stream);
extern void FSEventStreamFlushSync(FSEventStreamRef stream);
extern void FSEventStreamStop(FSEventStreamRef stream);
extern void FSEventStreamInvalidate(FSEventStreamRef stream);
extern void FSEventStreamRelease(FSEventStreamRef stream);

extern TISInputSourceRef TISCopyCurrentKeyboardLayoutInputSource(void);
extern void* TISGetInputSourceProperty(TISInputSourceRef source, CFStringRef key);
extern CFStringRef kTISPropertyUnicodeKeyLayoutData;
extern const unsigned char* CFDataGetBytePtr(CFDataRef data);
extern CFStringRef CFStringCreateWithCString(const void* allocator, const char* text, unsigned encoding);
extern CFArrayRef CFArrayCreate(const void* allocator, const void** values, CFIndex count, const void* callbacks);
extern const void* kCFTypeArrayCallBacks;
extern void CFRelease(CFTypeRef object);

extern dispatch_queue_t dispatch_queue_create(const char* label, const void* attr);
extern dispatch_semaphore_t dispatch_semaphore_create(long value);
extern long dispatch_semaphore_signal(dispatch_semaphore_t semaphore);
extern long dispatch_semaphore_wait(dispatch_semaphore_t semaphore, unsigned long long timeout);
extern unsigned long long dispatch_time(unsigned long long when, long long delta);

extern char* mkdtemp(char* pattern);
extern int open(const char* path, int flags, ...);
extern int close(int fd);
extern int unlink(const char* path);
extern int rmdir(const char* path);
extern unsigned long strlen(const char* text);
extern int strcmp(const char* a, const char* b);

static CFStringRef extension_type(const char* extension) {
    CFStringRef tag = CFStringCreateWithCString(0, extension, 0x08000100);
    CFStringRef type = UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, tag, 0);
    CFRelease(tag);
    return type;
}

static int extension_conforms(const char* extension, CFStringRef parent) {
    CFStringRef type = extension_type(extension);
    int ok = type != 0 && UTTypeConformsTo(type, parent);
    if (type != 0) CFRelease(type);
    return ok;
}

int probe_jpeg_is_image(void) {
    return extension_conforms("JPG", kUTTypeImage) && !extension_conforms("JPG", kUTTypeMovie);
}

int probe_mp4_is_movie(void) {
    return extension_conforms("mp4", kUTTypeMovie) && !extension_conforms("mp4", kUTTypeImage);
}

int probe_unknown_extension_conforms_to_nothing(void) {
    return !extension_conforms("zzzz", kUTTypeImage) && !extension_conforms("zzzz", kUTTypeMovie);
}

int probe_wrong_tag_class_gives_null(void) {
    return UTTypeCreatePreferredIdentifierForTag(kUTTypeImage, kUTTypeImage, 0) == 0;
}

// UTType is looked up at run time, so the probe needs no UniformTypeIdentifiers stub.
extern void* objc_getClass(const char* name);
extern void* sel_registerName(const char* name);
extern void objc_msgSend(void);

static void* uttype_with(const char* selector, const char* text) {
    void* cls = objc_getClass("UTType");
    if (cls == 0) return 0;
    CFStringRef argument = CFStringCreateWithCString(0, text, 0x08000100);
    void* type = ((void* (*)(void*, void*, CFStringRef))objc_msgSend)(cls, sel_registerName(selector), argument);
    CFRelease(argument);
    return type;
}

static int mime_conforms(const char* mime, const char* parent) {
    void* type = uttype_with("typeWithMIMEType:", mime);
    void* parent_type = uttype_with("typeWithIdentifier:", parent);
    return type != 0 && parent_type != 0 &&
           ((signed char (*)(void*, void*, void*))objc_msgSend)(type, sel_registerName("conformsToType:"),
                                                                parent_type) != 0;
}

int probe_mime_image_is_image(void) {
    return mime_conforms("image/PNG", "public.image") && !mime_conforms("image/png", "public.movie");
}

int probe_mime_video_is_movie(void) {
    return mime_conforms("video/mp4", "public.movie") && !mime_conforms("video/mp4", "public.image");
}

static int url_type_conforms(const char* path, const char* parent) {
    CFStringRef text = CFStringCreateWithCString(0, path, 0x08000100);
    CFStringRef key = CFStringCreateWithCString(0, "NSURLContentTypeKey", 0x08000100);
    void* url = ((void* (*)(void*, void*, CFStringRef))objc_msgSend)(objc_getClass("NSURL"),
                                                                    sel_registerName("fileURLWithPath:"), text);
    void* type = 0;
    signed char found = ((signed char (*)(void*, void*, void**, CFStringRef, void**))objc_msgSend)(
        url, sel_registerName("getResourceValue:forKey:error:"), &type, key, 0);
    void* parent_type = uttype_with("typeWithIdentifier:", parent);
    int result = found && type != 0 && parent_type != 0 &&
                 ((signed char (*)(void*, void*, void*))objc_msgSend)(type, sel_registerName("conformsToType:"),
                                                                      parent_type) != 0;
    CFRelease(key);
    CFRelease(text);
    return result;
}

static void create_file(const char* directory, const char* name);
static void remove_file(const char* directory, const char* name);

static void join_path(char out[128], const char* directory, const char* name) {
    unsigned long n = 0;
    for (const char* c = directory; *c; c++) out[n++] = *c;
    out[n++] = '/';
    for (const char* c = name; *c; c++) out[n++] = *c;
    out[n] = 0;
}

// Content types come only for files that exist, as on a Mac.
int probe_url_content_type_is_a_uttype(void) {
    char directory[] = "/tmp/nightcap-uttype-XXXXXX";
    if (!mkdtemp(directory)) return -1;
    create_file(directory, "x.PNG");
    char image[128], missing[128];
    join_path(image, directory, "x.PNG");
    join_path(missing, directory, "y.png");
    int ok = url_type_conforms(image, "public.image") && !url_type_conforms(image, "public.movie") &&
             !url_type_conforms(missing, "public.image") && url_type_conforms("/", "public.folder");
    remove_file(directory, "x.PNG");
    rmdir(directory);
    return ok;
}

static int is_dynamic(void* type) {
    return type != 0 && ((signed char (*)(void*, void*))objc_msgSend)(type, sel_registerName("isDynamic")) != 0;
}

int probe_only_unknown_types_are_dynamic(void) {
    return is_dynamic(uttype_with("typeWithMIMEType:", "application/x-zzzz")) &&
           is_dynamic(uttype_with("typeWithFilenameExtension:", "zzzz")) &&
           !is_dynamic(uttype_with("typeWithMIMEType:", "image/png")) &&
           !is_dynamic(uttype_with("typeWithIdentifier:", "public.image"));
}

int probe_unknown_mime_gives_type_that_conforms_to_nothing(void) {
    return uttype_with("typeWithMIMEType:", "application/x-zzzz") != 0 &&
           !mime_conforms("application/x-zzzz", "public.image");
}

static const void* layout_bytes(TISInputSourceRef* source) {
    *source = TISCopyCurrentKeyboardLayoutInputSource();
    return CFDataGetBytePtr((CFDataRef)TISGetInputSourceProperty(*source, kTISPropertyUnicodeKeyLayoutData));
}

static int translate(unsigned short key, unsigned modifiers) {
    TISInputSourceRef source;
    const void* layout = layout_bytes(&source);
    unsigned dead = 7;
    unsigned long length = 99;
    UniChar out[4] = {0, 0, 0, 0};
    int status = UCKeyTranslate(layout, key, 3, modifiers, 40, 0, &dead, 4, &length, out);
    CFRelease(source);
    if (status != 0 || dead != 0) return -1;
    return length == 1 ? out[0] : -2;
}

int probe_translate_letter(void) { return translate(0, 0); }
int probe_translate_shifted_letter(void) { return translate(0, 0x02); }
int probe_translate_caps_lock_letter(void) { return translate(0, 0x04); }
int probe_translate_control_letter(void) { return translate(0, 0x10); }
int probe_translate_shifted_digit(void) { return translate(18, 0x02); }
int probe_translate_return(void) { return translate(36, 0); }
int probe_translate_arrow_up(void) { return translate(126, 0); }
int probe_translate_function_key_types_nothing(void) { return translate(122, 0) == -2; }
int probe_translate_key(int key) { return translate((unsigned short)key, 0); }
int probe_translate_shifted_key(int key) { return translate((unsigned short)key, 0x02); }

int probe_translate_rejects_foreign_layout(void) {
    UniChar out[2];
    unsigned long length = 0;
    unsigned dead = 0;
    char junk[16] = {0};
    return UCKeyTranslate(junk, 0, 3, 0, 40, 0, &dead, 2, &length, out) == -50;
}

int probe_translate_needs_room(void) {
    TISInputSourceRef source;
    const void* layout = layout_bytes(&source);
    unsigned dead = 0;
    unsigned long length = 0;
    UniChar out[1];
    int status = UCKeyTranslate(layout, 0, 3, 0, 40, 0, &dead, 0, &length, out);
    CFRelease(source);
    return status == -25340;
}

static dispatch_semaphore_t g_created;
static int g_flush_calls;
static int g_flush_saw_created_file;
static int g_flush_saw_directory;

static int ends_with(const char* text, const char* suffix) {
    unsigned long a = strlen(text), b = strlen(suffix);
    return a >= b && strcmp(text + a - b, suffix) == 0;
}

static void on_events(FSEventStreamRef stream, void* info, unsigned long count, void* paths, const unsigned* flags,
                      const unsigned long long* ids) {
    char** names = (char**)paths;
    for (unsigned long i = 0; i < count; i++) {
        if (ends_with(names[i], "/hello.txt") && (flags[i] & 0x100) && (flags[i] & 0x10000) && ids[i] != 0) {
            if (info != 0) {
                g_flush_saw_created_file = 1;
            } else {
                dispatch_semaphore_signal(g_created);
            }
        }
        if (info != 0 && (flags[i] & 0x20000)) g_flush_saw_directory = 1;
    }
    g_flush_calls++;
}

static FSEventStreamRef watch(const char* directory, double latency, void* info) {
    CFStringRef path = CFStringCreateWithCString(0, directory, 0x08000100);
    const void* values[1] = {path};
    CFArrayRef paths = CFArrayCreate(0, values, 1, kCFTypeArrayCallBacks);
    struct {
        long version;
        void* info;
        const void* retain;
        const void* release;
        const void* describe;
    } context = {0, info, 0, 0, 0};
    FSEventStreamRef stream = FSEventStreamCreate(0, on_events, &context, paths, ~0ULL, latency, 0x10);
    CFRelease(paths);
    CFRelease(path);
    return stream;
}

static void create_file(const char* directory, const char* name) {
    char path[128];
    unsigned long n = 0;
    for (const char* c = directory; *c; c++) path[n++] = *c;
    path[n++] = '/';
    for (const char* c = name; *c; c++) path[n++] = *c;
    path[n] = 0;
    close(open(path, 0x0201, 0644));
}

static void remove_file(const char* directory, const char* name) {
    char path[128];
    unsigned long n = 0;
    for (const char* c = directory; *c; c++) path[n++] = *c;
    path[n++] = '/';
    for (const char* c = name; *c; c++) path[n++] = *c;
    path[n] = 0;
    unlink(path);
}

int probe_fsevents_dispatch_queue_delivery(void) {
    char directory[] = "/tmp/nightcap-fsevents-XXXXXX";
    if (!mkdtemp(directory)) return -1;
    g_created = dispatch_semaphore_create(0);
    FSEventStreamRef stream = watch(directory, 0.05, 0);
    if (!stream) return -2;
    FSEventStreamSetDispatchQueue(stream, dispatch_queue_create("fsevents.test", 0));
    if (!FSEventStreamStart(stream)) return -3;
    create_file(directory, "hello.txt");
    int arrived = dispatch_semaphore_wait(g_created, dispatch_time(0, 3000000000LL)) == 0;
    FSEventStreamStop(stream);
    FSEventStreamInvalidate(stream);
    FSEventStreamRelease(stream);
    remove_file(directory, "hello.txt");
    rmdir(directory);
    return arrived;
}

int probe_fsevents_flush_sync_delivers_inline(void) {
    char directory[] = "/tmp/nightcap-fsevents-XXXXXX";
    if (!mkdtemp(directory)) return -1;
    g_flush_calls = g_flush_saw_created_file = g_flush_saw_directory = 0;
    int marker;
    FSEventStreamRef stream = watch(directory, 60.0, &marker);
    if (!stream) return -2;
    FSEventStreamSetDispatchQueue(stream, dispatch_queue_create("fsevents.flush", 0));
    if (!FSEventStreamStart(stream)) return -3;
    create_file(directory, "hello.txt");
    create_file(directory, "other.txt");
    FSEventStreamFlushSync(stream);
    int ok = g_flush_calls == 1 && g_flush_saw_created_file;
    FSEventStreamStop(stream);
    FSEventStreamInvalidate(stream);
    FSEventStreamRelease(stream);
    remove_file(directory, "hello.txt");
    remove_file(directory, "other.txt");
    rmdir(directory);
    return ok;
}

int probe_fsevents_stop_silences_the_stream(void) {
    char directory[] = "/tmp/nightcap-fsevents-XXXXXX";
    if (!mkdtemp(directory)) return -1;
    g_created = dispatch_semaphore_create(0);
    FSEventStreamRef stream = watch(directory, 0.05, 0);
    if (!stream) return -2;
    FSEventStreamSetDispatchQueue(stream, dispatch_queue_create("fsevents.stop", 0));
    FSEventStreamStart(stream);
    FSEventStreamStop(stream);
    create_file(directory, "hello.txt");
    int silent = dispatch_semaphore_wait(g_created, dispatch_time(0, 300000000LL)) != 0;
    FSEventStreamInvalidate(stream);
    FSEventStreamRelease(stream);
    remove_file(directory, "hello.txt");
    rmdir(directory);
    return silent;
}

int main(void) { return 0; }
