// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Reads the flags file beside itself, as Studio does, and prints it.

#include <stdint.h>

extern int printf(const char*, ...);
extern void* fopen(const char*, const char*);
extern unsigned long fread(void*, unsigned long, unsigned long, void*);
extern int fclose(void*);
extern char* strrchr(const char*, int);
extern char* strcpy(char*, const char*);
extern int _NSGetExecutablePath(char*, uint32_t*);

static char g_path[1024];
static char g_flags[65536];

int main(void) {
    uint32_t size = sizeof g_path;
    if (_NSGetExecutablePath(g_path, &size) != 0) return 1;
    strcpy(strrchr(g_path, '/') + 1, "ClientSettings/ClientAppSettings.json");
    void* file = fopen(g_path, "r");
    if (!file) {
        printf("flags=missing\n");
        return 1;
    }
    g_flags[fread(g_flags, 1, sizeof g_flags - 1, file)] = 0;
    fclose(file);
    printf("flags=%s\n", g_flags);
    return 0;
}
