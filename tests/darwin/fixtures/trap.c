// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Ends as Roblox does when one of its own checks fails.
__attribute__((noinline)) int failed_check(void) {
    __asm__ volatile("int3");
    return 1;
}

int main(void) { return failed_check() + 1; }
