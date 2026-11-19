// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/environment.h"

#include <cstdlib>
#include <utility>

namespace nightcap::runtime {

bool Environment::HasNonEmpty(std::string_view name) const {
  const std::optional<std::string> value = Get(name);
  return value && !value->empty();
}

std::string Environment::GetOr(std::string_view name, std::string_view fallback) const {
  std::optional<std::string> value = Get(name);
  if (!value || value->empty()) return std::string(fallback);
  return std::move(*value);
}

std::optional<std::string> ProcessEnvironment::Get(std::string_view name) const {
  const std::string key(name);
  if (key.find('\0') != std::string::npos) return std::nullopt;
  const char* value = std::getenv(key.c_str());
  if (value == nullptr) return std::nullopt;
  return std::string(value);
}

bool enabled(std::optional<std::string_view> value) { return value && !value->empty() && *value != "0"; }

bool enabled(const Environment& environment, std::string_view name) {
  const std::optional<std::string> value = environment.Get(name);
  return value ? enabled(std::optional<std::string_view>(*value)) : false;
}

}
