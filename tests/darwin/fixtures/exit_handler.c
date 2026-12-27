// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Returns from main with a handler registered, as a C++ program with static destructors does.
int __cxa_atexit(void (*handler)(void*), void* argument, void* image);
long write(int file, const void* bytes, unsigned long size);

static void clean_up(void* text) { write(1, text, 13); }

int main(void) { return __cxa_atexit(clean_up, "clean-up ran\n", 0); }
