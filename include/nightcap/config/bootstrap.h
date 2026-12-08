// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::config {

struct BootstrapResult {
    bool created = false;
    bool imported = false;
    std::string error;
    std::string warning;

    explicit operator bool() const { return error.empty(); }
};

std::string_view DefaultConfigYaml();

std::optional<std::string_view> DefaultSettingText(std::string_view key);

BootstrapResult EnsureConfigFile(const std::filesystem::path& config_file, const std::filesystem::path& from_0x = {});

}
