// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::runtime {

class Environment {
public:
    virtual ~Environment() = default;

    virtual std::optional<std::string> Get(std::string_view name) const = 0;

    std::string GetOr(std::string_view name, std::string_view fallback) const;
    bool HasNonEmpty(std::string_view name) const;
};

class ProcessEnvironment final : public Environment {
public:
    std::optional<std::string> Get(std::string_view name) const override;
};

bool enabled(std::optional<std::string_view> value);
bool enabled(const Environment& environment, std::string_view name);

std::vector<char*> HelperEnvironment(char* const* inherited);

// Set for Studio, whose web helper keeps its cookies and storage apart from the Player's.
inline constexpr const char* kStudioWebProfileVariable = "NIGHTCAP_STUDIO_WEB_PROFILE";

}
