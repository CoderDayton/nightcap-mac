// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Needs libgone.dylib, which is built away from every search path.

extern int plugin_dep_value(void);

int broken_value(void) { return plugin_dep_value(); }
