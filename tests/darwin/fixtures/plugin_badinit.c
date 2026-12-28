// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// A library whose initializer list is 4 bytes, which the loader refuses to run.

__asm__(".section __DATA,__mod_init_func,mod_init_funcs\n.long 0\n");

int plugin_badinit_value(void) { return 5; }
