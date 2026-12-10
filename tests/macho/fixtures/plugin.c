// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Loaded only at runtime. Its weak fixture_weak loses to the executable's earlier copy.

extern int fixture_add(int, int);
extern int plugin_dep_value(void);

__attribute__((weak)) int fixture_weak(void) { return 3; }

__thread int plugin_tls = 9;

static int loaded_value;

__attribute__((constructor)) static void plugin_init(void) { loaded_value = fixture_add(1, 1) + plugin_dep_value(); }

int plugin_value(void) { return loaded_value; }
int plugin_weak(void) { return fixture_weak(); }
int plugin_tls_bump(void) { return ++plugin_tls; }
