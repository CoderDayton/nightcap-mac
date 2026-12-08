// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace nightcap::loader {

// A library Nightcap implements itself instead of loading from a Mach-O
// file, such as libSystem. It is matched against dependencies by install
// name. Symbol names are Mach-O names, with the leading underscore.
class HostLibrary {
public:
    explicit HostLibrary(std::string install_name) : install_name_(std::move(install_name)) {}

    const std::string& install_name() const { return install_name_; }

    HostLibrary& define(std::string symbol, const void* address) {
        symbols_.insert_or_assign(std::move(symbol), reinterpret_cast<std::uintptr_t>(address));
        return *this;
    }

    std::optional<std::uintptr_t> find(std::string_view symbol) const {
        const auto it = symbols_.find(symbol);
        if (it == symbols_.end()) return std::nullopt;
        return it->second;
    }

    std::size_t size() const { return symbols_.size(); }
    const std::map<std::string, std::uintptr_t, std::less<>>& symbols() const { return symbols_; }

private:
    std::string install_name_;
    std::map<std::string, std::uintptr_t, std::less<>> symbols_;
};

}
