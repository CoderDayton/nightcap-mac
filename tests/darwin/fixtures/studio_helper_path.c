// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Looks for its folder as Studio does, once for StudioMCP and once for something else.

#include <stdint.h>

extern int printf(const char*, ...);
extern int access(const char*, int);
extern char* strrchr(const char*, int);
extern char* strcpy(char*, const char*);
extern int _NSGetExecutablePath(char*, uint32_t*);

static char g_path[1024];
static volatile uint64_t g_name[2];

__attribute__((noinline)) static char* folder_end(void) {
    uint32_t size = sizeof g_path;
    if (_NSGetExecutablePath(g_path, &size) != 0) return g_path;
    return strrchr(g_path, '/') + 1;
}

__attribute__((noinline)) static void find_helper(void) {
    char* end = folder_end();
    g_name[0] = 0x434d6f6964757453;  // "StudioMC", as one constant
    g_name[1] = 'P';
    strcpy(end, (const char*)g_name);
}

int main(void) {
    find_helper();
    printf("helper=%s found=%d\n", g_path, access(g_path, 0) == 0);
    strcpy(folder_end(), "content");
    printf("other=%s\n", g_path);
    return 0;
}
