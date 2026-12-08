// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <span>
#include <string_view>

#include "nightcap/config/settings.h"

namespace nightcap::config {

struct CrossKeyRule {
    std::string_view id;
    std::span<const std::string_view> keys;
    std::string_view message;
    std::string_view reason;
    bool (*holds)(const Settings& settings);

    bool involves(std::string_view key) const;
};

std::span<const CrossKeyRule> CrossKeyRules();

const CrossKeyRule* BrokenCrossKeyRule(const Settings& settings);

}
