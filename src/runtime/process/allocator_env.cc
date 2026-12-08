// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <strings.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "steps.h"

extern char** environ;

namespace nightcap::runtime {
namespace {

constexpr std::string_view kMimallocPrefix = "MIMALLOC_";

std::vector<std::string> MimallocVariables() {
    std::vector<std::string> names;
    if (environ == nullptr) return names;
    for (char** entry = environ; *entry != nullptr; ++entry) {
        const std::string_view name(*entry, std::strcspn(*entry, "="));
        if (name.size() > kMimallocPrefix.size() &&
            ::strncasecmp(name.data(), kMimallocPrefix.data(), kMimallocPrefix.size()) == 0) {
            names.emplace_back(name);
        }
    }
    return names;
}

}

std::vector<std::string> ClearMimallocEnvironment(std::string* error) {
    if (error != nullptr) error->clear();
    const char* keep = std::getenv(kKeepMimallocVariable.data());
    if (keep != nullptr && std::string_view(keep) == "1") return {};
    std::vector<std::string> cleared;
    for (std::string& name : MimallocVariables()) {
        if (::unsetenv(name.c_str()) != 0) {
            if (error != nullptr) *error = "cannot clear " + name + ": " + ErrnoText(errno);
            break;
        }
        cleared.push_back(std::move(name));
    }
    return cleared;
}

}
