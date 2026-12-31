// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/runtime/env.h"

namespace nightcap::run {

// The client's alerts, colour picker and file windows open as the desktop's own.
void install_dialogs(const runtime::Environment& environment);
// Its notifications, links and, for Studio, files go to the desktop.
void install_desktop_handlers(bool studio);

}
