// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "nightcap/runtime/environment.h"

namespace nightcap::test_support {

class MapEnvironment final : public runtime::Environment {
 public:
  using Values = std::map<std::string, std::string, std::less<>>;

  MapEnvironment() = default;
  explicit MapEnvironment(Values values) : values_(std::move(values)) {}

  std::optional<std::string> Get(std::string_view name) const override {
    const auto found = values_.find(name);
    if (found == values_.end()) return std::nullopt;
    return found->second;
  }

  void Set(std::string name, std::string value) { values_[std::move(name)] = std::move(value); }

 private:
  Values values_;
};

}
