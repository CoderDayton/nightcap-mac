// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Starts a copy of itself and closes, as Studio does to open another place. The copy outlives it, then does the same.
// Each prints whether it finds Studio's settings.

typedef unsigned long size_t;

extern int printf(const char*, ...);
extern int snprintf(char*, size_t, const char*, ...);
extern int fflush(void*);
extern char* strrchr(const char*, int);
extern char* strstr(const char*, const char*);
extern int open(const char*, int, ...);
extern long read(int, void*, size_t);
extern int close(int);
extern int posix_spawn(int*, const char*, const void*, const void*, char* const*, char* const*);
extern int waitpid(int, int*, int);
extern int usleep(unsigned int);

int main(int argc, char** argv, char** envp) {
    char path[4096], text[4096] = {0};
    const char* const slash = strrchr(argv[0], '/');
    snprintf(path, sizeof path, "%.*s/ClientSettings/ClientAppSettings.json", (int)(slash - argv[0]), argv[0]);
    const int file = open(path, 0);
    if (file >= 0) {
        read(file, text, sizeof text - 1);
        close(file);
    }
    const char* const name = argc > 1 ? argv[1] : "first";
    printf("%s: menus=%d.\n", name, strstr(text, "FFlagDebugForceSystemMenuToShowOnMac") != 0);
    fflush(0);
    if (name[0] == 't') return 0;
    const int first = name[0] == 'f';
    if (!first) {
        for (int i = 0; i < 40; ++i) usleep(100000);
        printf("second: still open.\n");
        fflush(0);
    }
    char* copy[] = {argv[0], first ? "second" : "third", 0};
    int pid = 0, status = 0;
    if (posix_spawn(&pid, argv[0], 0, 0, copy, envp) != 0) return 1;
    if (first) {
        for (int i = 0; i < 5; ++i) usleep(100000);
    } else {
        waitpid(pid, &status, 0);
    }
    return status;
}
