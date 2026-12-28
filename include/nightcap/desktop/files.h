// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace nightcap::desktop {

// These two take an existing file or folder and don't wait for the program that shows it.
bool OpenLocalFile(const std::string& path);
bool ShowInFolder(const std::string& path);

bool MoveToTrash(const std::string& path);

}
