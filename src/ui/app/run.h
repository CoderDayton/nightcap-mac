// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "app/arguments.h"

namespace nightcap::ui {

int RunDialog(const Arguments& arguments, int& argc, char** argv);
int RunColorPicker(int& argc, char** argv);
int RunFileWindow(int& argc, char** argv);
int RunLauncher(const Arguments& arguments, int& argc, char** argv);
// `nightcap_launcher --list-gpus`, run by Settings; kExitFailed where the GPU list isn't built.
int RunGpuList();

}
