// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "launch/session.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

// The client reads its FFlags and assets from its bundle; Nightcap's are laid
// over them there, so the installed client stays as the updater left it.
bool prepare_client_files(const runtime::Environment& environment, const runtime::Paths& paths, const Session& session,
                          const std::filesystem::path& bundle, bool headless);

}
