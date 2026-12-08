// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/fflags.h"
#include "nightcap/settings/fflags/preset.h"

namespace nightcap::settings::fflags_internal {

struct PresetsFile {
    PresetState state;
    std::optional<std::string> fflags_hash;
};

Result<PresetsFile> ParsePresetsFile(std::string_view text);
std::string PresetsFileText(const PresetState& state, std::string_view fflags_hash);
std::string TextHash(std::string_view text);
bool IsUtf8Text(std::string_view text);

std::expected<std::vector<PresetFlag>, config::FflagsFault> FlagsInText(std::string_view text);
bool HoldsFlags(const Preset& preset, const std::vector<PresetFlag>& flags);
void TakeIn(Preset& preset, const std::vector<PresetFlag>& flags);
void Reconcile(PresetState& state, const std::vector<PresetFlag>& flags);

}
