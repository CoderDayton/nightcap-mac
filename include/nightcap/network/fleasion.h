// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"
#include "nightcap/runtime/environment.h"

namespace nightcap::network {

std::filesystem::path fleasion_certificate_path(const runtime::Environment& environment,
                                                const std::filesystem::path& home);
Result<int> build_fleasion_bundle(const std::filesystem::path& certificate, const std::filesystem::path& base_bundle,
                                  const std::filesystem::path& bundle, std::time_t now);
Result<std::string> merge_fleasion_flags(std::string_view base_json);
bool accepts_connections(int port, std::chrono::milliseconds timeout);
std::optional<bool> sober_installed(const runtime::Environment& environment, const std::filesystem::path& home,
                                    const std::filesystem::path& system_flatpak = "/var/lib/flatpak");

}
