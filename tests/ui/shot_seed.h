// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "app/arguments.h"
#include "app/dialog_session.h"
#include "bridge/experiences_controller.h"

namespace nightcap::ui::testing {

void SeedSettings(const std::filesystem::path& root);
// Studio's preferences listing `files` place files that exist.
void SeedStudioFiles(const std::filesystem::path& root, int files);
// Stand-ins for Roblox: `mine` experiences of the user's own, and a group with one.
void SeedExperiences(ExperiencesController& experiences, int mine);
Arguments DialogArguments(Mode mode);
void FeedDialog(DialogSession& session, Mode mode);

}
