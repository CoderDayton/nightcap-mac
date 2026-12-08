// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include <pthread.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BLOCKS 1000
#define BLOCK_SIZE 1000

static void* worker(void* arg) {
    (void)arg;
    void* held[200];
    for (int i = 0; i < 200; ++i) {
        held[i] = malloc(64);
        *(volatile char*)held[i] = 1;
    }
    for (int i = 0; i < 200; ++i) free(held[i]);
    return NULL;
}

int main(void) {
    static void* blocks[BLOCKS];
    for (int i = 0; i < BLOCKS; ++i) {
        blocks[i] = malloc(BLOCK_SIZE);
        if (!blocks[i]) return 1;
        *(volatile char*)blocks[i] = 1;
    }
    void* zeroed = calloc(10, 100);
    zeroed = realloc(zeroed, 4000);
    void* aligned = NULL;
    if (posix_memalign(&aligned, 64, 256) != 0) return 1;
    free(aligned);
    free(zeroed);

    pthread_t threads[4];
    for (int i = 0; i < 4; ++i) pthread_create(&threads[i], NULL, worker, NULL);
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);

    pid_t child = fork();
    if (child == 0) {
        free(malloc(32));
        exit(0);
    }
    int status = 0;
    if (waitpid(child, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return 2;

    struct timespec pause = {.tv_sec = 0, .tv_nsec = 350 * 1000000L};
    nanosleep(&pause, NULL);

    for (int i = 0; i < BLOCKS; ++i) free(blocks[i]);
    return 0;
}
