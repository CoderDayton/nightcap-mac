// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/settings/fflags/catalogue.h"
#include "nightcap/settings/fflags/preset.h"

namespace nightcap::settings {

struct SearchHit {
    std::string name;
    const CatalogFlag* catalog = nullptr;
    bool in_preset = false;
    int score = 0;
};

std::vector<SearchHit> SearchFlags(std::string_view query, std::optional<FlagGroup> group, const Preset* preset);

}
