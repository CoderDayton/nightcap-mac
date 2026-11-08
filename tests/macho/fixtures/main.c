// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Mach-O test executable covering each fixup kind RobloxPlayer uses: rebase,
// bind (two-level and flat weak import), lazy bind, weak bind, and an
// initializer in __mod_init_func.

extern int fixture_value;
extern int fixture_add(int, int);
extern int missing_weak(void) __attribute__((weak_import));

__attribute__((weak)) int fixture_weak(void) { return 2; }

int* value_ptr = &fixture_value;
int (*weak_ptr)(void) = &fixture_weak;

static int local_data = 7;
int* local_ptr = &local_data;

// Calls out so the optimizer cannot fold the constructor into local_data.
__attribute__((constructor)) static void init_hook(void) { local_data = fixture_add(4, 4); }

int main(void) {
  return fixture_add(1, 2) + (missing_weak ? 1 : 0) + *local_ptr + weak_ptr();
}
