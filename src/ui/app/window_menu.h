// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QWindow;

namespace nightcap::ui {

// Opens the desktop's own window menu at the pointer. False where the desktop has none to offer (X11, or a
// Wayland compositor without it), so the caller shows its own.
bool ShowWindowMenu(QWindow& window);

}
