// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Mach-O test dylib: a data export, a function export, a weak definition and
// a thread-local variable.

int fixture_value = 42;
__thread int fixture_tls = 5;

__attribute__((weak)) int fixture_weak(void) { return 1; }

int fixture_add(int a, int b) { return a + b + fixture_value + fixture_weak(); }

int fixture_tls_bump(void) { return ++fixture_tls; }
