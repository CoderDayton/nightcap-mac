// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// IOKit platform queries as Mach-O code makes them, built without an SDK.

typedef const void* CFTypeRef;
typedef unsigned io_object_t;

extern unsigned kIOMasterPortDefault;
extern CFTypeRef IOServiceMatching(const char* name);
extern io_object_t IOServiceGetMatchingService(unsigned port, CFTypeRef matching);
extern io_object_t IORegistryEntryFromPath(unsigned port, const char* path);
extern CFTypeRef IORegistryEntryCreateCFProperty(io_object_t entry, CFTypeRef key, CFTypeRef allocator,
                                                 unsigned options);
extern int IORegistryEntryCreateCFProperties(io_object_t entry, CFTypeRef* out, CFTypeRef allocator, unsigned options);
extern int IOObjectRelease(io_object_t object);
extern CFTypeRef CFStringCreateWithCString(CFTypeRef allocator, const char* text, unsigned encoding);
extern unsigned char CFStringGetCString(CFTypeRef string, char* buffer, long size, unsigned encoding);
extern long CFDataGetLength(CFTypeRef data);
extern const unsigned char* CFDataGetBytePtr(CFTypeRef data);
extern CFTypeRef CFDictionaryGetValue(CFTypeRef dictionary, CFTypeRef key);
extern void CFRelease(CFTypeRef object);

enum { kUtf8 = 0x08000100 };

static io_object_t platform(int by_path) {
    return by_path ? IORegistryEntryFromPath(kIOMasterPortDefault, "IOService:/")
                   : IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOPlatformExpertDevice"));
}

// Copies the platform expert's string property into out; returns its length or -1.
int probe_platform_string(const char* key, int by_path, char* out, int size) {
    io_object_t entry = platform(by_path);
    if (entry == 0) return -1;
    CFTypeRef name = CFStringCreateWithCString(0, key, kUtf8);
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, name, 0, 0);
    CFRelease(name);
    IOObjectRelease(entry);
    if (value == 0) return -1;
    int ok = CFStringGetCString(value, out, size, kUtf8);
    CFRelease(value);
    if (!ok) return -1;
    int length = 0;
    while (out[length] != 0) ++length;
    return length;
}

// Model and manufacturer are data, NUL-terminated, as on a Mac.
int probe_platform_data(const char* key, char* out, int size) {
    io_object_t entry = platform(0);
    CFTypeRef name = CFStringCreateWithCString(0, key, kUtf8);
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, name, 0, 0);
    CFRelease(name);
    IOObjectRelease(entry);
    if (value == 0) return -1;
    long length = CFDataGetLength(value);
    const unsigned char* bytes = CFDataGetBytePtr(value);
    for (long i = 0; i < length && i < size; ++i) out[i] = (char)bytes[i];
    CFRelease(value);
    return (int)length;
}

// Other services and paths find nothing instead of failing.
int probe_unknown_lookups(void) {
    int score = 0;
    if (IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOEthernetInterface")) == 0) score |= 1;
    if (IORegistryEntryFromPath(kIOMasterPortDefault, "IOService:/AppleACPIPlatformExpert") == 0) score |= 2;
    io_object_t entry = platform(0);
    CFTypeRef name = CFStringCreateWithCString(0, "no-such-key", kUtf8);
    if (IORegistryEntryCreateCFProperty(entry, name, 0, 0) == 0) score |= 4;
    if (IORegistryEntryCreateCFProperty(0, name, 0, 0) == 0) score |= 8;
    CFRelease(name);
    CFTypeRef all = 0;
    if (IORegistryEntryCreateCFProperties(entry, &all, 0, 0) == 0 && all != 0) {
        CFTypeRef key = CFStringCreateWithCString(0, "IOPlatformUUID", kUtf8);
        if (CFDictionaryGetValue(all, key) != 0) score |= 16;
        CFRelease(key);
        CFRelease(all);
    }
    return score;
}

extern unsigned char CFDictionaryGetValueIfPresent(CFTypeRef dictionary, CFTypeRef key, CFTypeRef* value);
extern unsigned char CFNumberGetValue(CFTypeRef number, long type, void* out);

// As the client's OpenGL path reads VRAM: MiB, 64 when the key is missing, -1 on failure.
long long probe_display_memory(io_object_t entry) {
    CFTypeRef all = 0;
    if (IORegistryEntryCreateCFProperties(entry, &all, 0, 0) != 0 || all == 0) return -1;
    long long bytes = 0x4000000;
    CFTypeRef key = CFStringCreateWithCString(0, "IOFBMemorySize", kUtf8);
    CFTypeRef value = 0;
    if (CFDictionaryGetValueIfPresent(all, key, &value)) CFNumberGetValue(value, 4, &bytes);
    CFRelease(key);
    CFRelease(all);
    return bytes >> 20;
}

int main(void) { return 0; }
