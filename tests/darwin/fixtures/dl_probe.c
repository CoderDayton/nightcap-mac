// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thin Mach-O callers of the dl functions; the host test checks the results.

typedef struct {
    const char* dli_fname;
    void* dli_fbase;
    const char* dli_sname;
    void* dli_saddr;
} Dl_info;

void* dlopen(const char*, int);
int dlclose(void*);
void* dlsym(void*, const char*);
char* dlerror(void);
int dladdr(const void*, Dl_info*);
int getpid(void);
unsigned _dyld_image_count(void);

int probe_marker = 7;

unsigned probe_image_count(void) { return _dyld_image_count(); }

void* probe_dlopen(const char* path, int mode) { return dlopen(path, mode); }
int probe_dlclose(void* handle) { return dlclose(handle); }
// Not a tail call: RTLD_NEXT goes by the return address.
void* probe_dlsym(void* handle, const char* name) {
    void* found = dlsym(handle, name);
    __asm__ volatile("" : : "r"(found) : "memory");
    return found;
}
const char* probe_dlerror(void) { return dlerror(); }
int probe_dladdr(const void* address, Dl_info* info) { return dladdr(address, info); }
void* probe_getpid_address(void) { return (void*)&getpid; }
void* probe_dlopen_address(void) { return (void*)&probe_dlopen; }

int main(void) { return 0; }
