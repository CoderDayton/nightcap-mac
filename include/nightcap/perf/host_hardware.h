// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace nightcap::perf {

struct GraphicsHardware {
    std::string devices = "unknown";
    std::string drivers = "unknown";
};

struct HostHardware {
    std::string cpu_model = "unknown";
    std::uint64_t memory_bytes = 0;
    GraphicsHardware graphics;
    std::string memory_text() const;
};

HostHardware read_host_hardware(const std::filesystem::path& root = "/");
const HostHardware& host_hardware();
std::uint64_t host_memory_bytes();
std::uint64_t texture_budget_bytes(std::uint64_t host_memory_bytes);

}
