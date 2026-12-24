// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Switches to the user's locale before main, as the AppImage's preloaded anylinux.so does.

#include <clocale>

[[gnu::constructor]] static void use_host_locale() { std::setlocale(LC_ALL, ""); }
