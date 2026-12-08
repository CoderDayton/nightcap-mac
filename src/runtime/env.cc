// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/env.h"

#include <cstdlib>
#include <utility>

namespace nightcap::runtime {
namespace {

constexpr std::string_view kClientSettings = "NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON=";

}

std::string Environment::GetOr(std::string_view name, std::string_view fallback) const {
    std::optional<std::string> value = Get(name);
    return value && !value->empty() ? std::move(*value) : std::string(fallback);
}

bool Environment::HasNonEmpty(std::string_view name) const {
    const std::optional<std::string> value = Get(name);
    return value && !value->empty();
}

std::optional<std::string> ProcessEnvironment::Get(std::string_view name) const {
    if (name.contains('\0')) return std::nullopt;
    const std::string terminated(name);
    if (const char* value = std::getenv(terminated.c_str())) return std::string(value);
    return std::nullopt;
}

bool enabled(std::optional<std::string_view> value) { return value && !value->empty() && *value != "0"; }

bool enabled(const Environment& environment, std::string_view name) {
    const std::optional<std::string> value = environment.Get(name);
    return value && enabled(std::optional<std::string_view>(*value));
}

std::vector<char*> HelperEnvironment(char* const* inherited) {
    std::vector<char*> environment;
    if (inherited != nullptr) {
        for (; *inherited != nullptr; ++inherited) {
            if (!std::string_view(*inherited).starts_with(kClientSettings)) environment.push_back(*inherited);
        }
    }
    environment.push_back(nullptr);
    return environment;
}

}
