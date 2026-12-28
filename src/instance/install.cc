// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/install.h"

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <system_error>

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;

fs::path resolved(const fs::path& path) {
    std::error_code error;
    fs::path canonical = fs::canonical(path, error);
    if (error) return path.lexically_normal();
    return canonical;
}

bool inside(const fs::path& child, const fs::path& parent) {
    auto c = child.begin();
    for (auto p = parent.begin(); p != parent.end(); ++p, ++c) {
        if (p->empty()) continue;
        if (c == child.end() || *c != *p) return false;
    }
    return true;
}

std::optional<fs::path> absolute_variable(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] != '/') return std::nullopt;
    return fs::path(value);
}

std::string hex64(std::uint64_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kDigits[value & 0xf];
        value >>= 4;
    }
    return text;
}

std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char byte : bytes) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

}

fs::path install_identity() {
    std::error_code error;
    const fs::path link = fs::read_symlink("/proc/self/exe", error);
    if (error || link.empty()) return "nightcap";
    const fs::path exe = resolved(link);
    const std::optional<fs::path> appimage = absolute_variable("APPIMAGE");
    const std::optional<fs::path> appdir = absolute_variable("APPDIR");
    if (appimage && appdir) {
        std::error_code status;
        if (fs::is_directory(*appdir, status)) {
            std::error_code canonical_error;
            const fs::path root = fs::canonical(*appdir, canonical_error);
            if (!canonical_error && inside(exe, root)) return resolved(*appimage);
        }
    }
    return exe;
}

std::string path_key(const fs::path& path) { return hex64(fnv1a(path.string())); }

std::string install_key() {
    static const std::string key = path_key(install_identity());
    return key;
}

}
