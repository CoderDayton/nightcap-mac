// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "app/arguments.h"
#include "app/dialog_session.h"

namespace nightcap::ui::testing {

void SeedSettings(const std::filesystem::path& root);
Arguments DialogArguments(Mode mode);
void FeedDialog(DialogSession& session, Mode mode);

}
