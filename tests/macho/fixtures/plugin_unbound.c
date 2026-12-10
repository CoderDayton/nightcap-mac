// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Imports a function nothing defines, looked up by name at load.

extern int plugin_absent(void);

int plugin_calls_absent(void) { return plugin_absent(); }
