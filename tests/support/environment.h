// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "nightcap/runtime/env.h"

namespace nightcap::test_support {

class MapEnvironment final : public runtime::Environment {
public:
    using Values = std::map<std::string, std::string, std::less<>>;

    MapEnvironment() = default;
    explicit MapEnvironment(Values values) : values_(std::move(values)) {}

    void Set(std::string name, std::string value) { values_.insert_or_assign(std::move(name), std::move(value)); }

    std::optional<std::string> Get(std::string_view name) const override {
        if (const auto entry = values_.find(name); entry != values_.end()) return entry->second;
        return std::nullopt;
    }

private:
    Values values_;
};

}
