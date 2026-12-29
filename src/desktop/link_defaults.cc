// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "link_defaults.h"
#include "nightcap/desktop/link_handler.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <system_error>

#include "nightcap/identity.h"
#include "text_lines.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSchemes[] = {
    "x-scheme-handler/roblox-player", "x-scheme-handler/roblox", "x-scheme-handler/roblox-studio-auth",
    "x-scheme-handler/roblox-studio", kPlaceType};
constexpr std::string_view kDefaults = "[Default Applications]";
constexpr std::size_t kListLimit = 1024 * 1024;

std::span<const std::string_view> schemes_of(LinkKind kind) {
    const std::span all(kSchemes);
    switch (kind) {
    case LinkKind::kJoin: return all.first(2);
    case LinkKind::kStudio: return all.subspan(2, 2);
    case LinkKind::kPlaceFiles: return all.subspan(4);
    }
    return {};
}

std::string join(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) text += line + "\n";
    return text;
}

// The [Default Applications] lines of a mimeapps.list, as indexes into `lines`.
std::vector<std::size_t> default_lines(const std::vector<std::string>& lines) {
    std::vector<std::size_t> found;
    bool in_section = false;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string_view line = trim(lines[i]);
        if (line.starts_with('[')) {
            in_section = line == kDefaults;
        } else if (in_section && line.find('=') != std::string_view::npos) {
            found.push_back(i);
        }
    }
    return found;
}

std::string_view key_of(std::string_view line) { return trim(line.substr(0, line.find('='))); }
std::string_view value_of(std::string_view line) { return trim(line.substr(line.find('=') + 1)); }

bool installed(const std::vector<fs::path>& application_dirs, std::string_view entry) {
    if (application_dirs.empty()) return true;
    if (fs::path(entry).filename() != fs::path(entry)) return false;
    return std::ranges::any_of(application_dirs, [&](const fs::path& dir) {
        std::error_code error;
        return fs::is_regular_file(dir / entry, error);
    });
}

// The first app the first list names for `scheme`, or empty. With
// `application_dirs`, apps not installed there are skipped, as the spec says.
std::string default_app(const std::vector<fs::path>& files, std::string_view scheme,
                        const std::vector<fs::path>& application_dirs = {}) {
    for (const fs::path& file : files) {
        const std::vector<std::string> lines = read_lines(file, kListLimit);
        for (const std::size_t i : default_lines(lines)) {
            if (key_of(lines[i]) != scheme) continue;
            for (const std::string& app : split(value_of(lines[i]), ';')) {
                const std::string_view id = trim(app);
                if (!id.empty() && installed(application_dirs, id)) return std::string(id);
            }
        }
    }
    return {};
}

bool has_default(const std::vector<fs::path>& files, std::string_view scheme) {
    return !default_app(files, scheme).empty();
}

// Takes `entry` out of the lines for `schemes`, dropping a line it leaves empty.
Result<void> remove_default(const fs::path& user_file, std::string_view entry,
                            std::span<const std::string_view> schemes) {
    std::vector<std::string> lines = read_lines(user_file, kListLimit);
    bool changed = false;
    std::vector<std::size_t> emptied;
    for (const std::size_t i : default_lines(lines)) {
        const std::string_view key = key_of(lines[i]);
        if (std::ranges::find(schemes, key) == schemes.end()) continue;
        std::string kept;
        for (const std::string& raw : split(value_of(lines[i]), ';')) {
            const std::string_view app = trim(raw);
            if (app.empty()) continue;
            if (app == entry) {
                changed = true;
                continue;
            }
            kept += std::string(app) + ";";
        }
        if (kept.empty()) {
            emptied.push_back(i);
        } else {
            lines[i] = std::string(key) + "=" + kept;
        }
    }
    if (!changed) return {};
    for (auto i = emptied.rbegin(); i != emptied.rend(); ++i)
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(*i));
    return write_file(user_file, join(lines));
}

}

Result<bool> take_roblox_links(const std::vector<fs::path>& lookup, const fs::path& user_file, std::string_view entry) {
    std::vector<std::string> missing;
    for (const std::string_view scheme : schemes_of(LinkKind::kJoin)) {
        if (!has_default(lookup, scheme)) missing.push_back(std::string(scheme) + "=" + std::string(entry));
    }
    if (missing.empty()) return false;
    std::vector<std::string> lines = read_lines(user_file, kListLimit);
    const auto header = std::ranges::find_if(lines, [](const std::string& line) { return trim(line) == kDefaults; });
    if (header == lines.end()) {
        if (!lines.empty()) lines.emplace_back();
        lines.emplace_back(kDefaults);
        lines.insert(lines.end(), missing.begin(), missing.end());
    } else {
        lines.insert(header + 1, missing.begin(), missing.end());
    }
    NIGHTCAP_TRY_VOID(write_file(user_file, join(lines)));
    return true;
}

RobloxLinkDefaults roblox_link_defaults(const std::vector<fs::path>& lookup,
                                        const std::vector<fs::path>& application_dirs) {
    return {
        default_app(lookup, kSchemes[0], application_dirs), default_app(lookup, kSchemes[1], application_dirs),
        default_app(lookup, kSchemes[2], application_dirs), default_app(lookup, kSchemes[3], application_dirs),
        default_app(lookup, kSchemes[4], application_dirs)};
}

Result<void> set_roblox_link_default(const fs::path& user_file, std::string_view entry, LinkKind kind) {
    std::vector<std::string> lines = read_lines(user_file, kListLimit);
    auto header = std::ranges::find_if(lines, [](const std::string& line) { return trim(line) == kDefaults; });
    if (header == lines.end()) {
        if (!lines.empty()) lines.emplace_back();
        lines.emplace_back(kDefaults);
        header = lines.end() - 1;
    }
    const auto at = static_cast<std::size_t>(header - lines.begin());
    std::vector<std::string> missing;
    const std::vector<std::size_t> found = default_lines(lines);
    for (const std::string_view scheme : schemes_of(kind)) {
        std::string line = std::string(scheme) + "=" + std::string(entry) + ";";
        const auto same = std::ranges::find_if(found, [&](std::size_t i) { return key_of(lines[i]) == scheme; });
        if (same != found.end()) {
            // The apps it named stay after ours, so clearing ours gives links back to them.
            for (const std::string& app : split(value_of(lines[*same]), ';')) {
                const std::string_view id = trim(app);
                if (!id.empty() && id != entry) line += std::string(id) + ";";
            }
            lines[*same] = line;
        } else {
            missing.push_back(line);
        }
    }
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at) + 1, missing.begin(), missing.end());
    return write_file(user_file, join(lines));
}

Result<void> clear_roblox_link_default(const fs::path& user_file, std::string_view entry, LinkKind kind) {
    return remove_default(user_file, entry, schemes_of(kind));
}

fs::path flatpak_shared_link_list(const runtime::Environment& environment, const fs::path& home) {
    if (!environment.HasNonEmpty("FLATPAK_ID")) return {};
    const fs::path named(environment.GetOr("HOST_XDG_CONFIG_HOME", ""));
    const fs::path list = (named.is_absolute() ? named : home / ".config") / "mimeapps.list";
    std::error_code error;
    return fs::is_regular_file(list, error) ? list : fs::path();
}

std::string desktop_entry_name(const std::vector<fs::path>& application_dirs, std::string_view entry) {
    if (entry.empty() || fs::path(entry).filename() != fs::path(entry)) return {};
    for (const fs::path& dir : application_dirs) {
        const std::vector<std::string> lines = read_lines(dir / entry, 64 * 1024);
        bool in_entry = false;
        for (const std::string& raw : lines) {
            const std::string_view line = trim(raw);
            if (line.starts_with('[')) {
                in_entry = line == "[Desktop Entry]";
            } else if (in_entry && key_of(line) == "Name" && line.find('=') != std::string_view::npos) {
                return std::string(value_of(line));
            }
        }
        if (!lines.empty()) return {};
    }
    return {};
}

Result<void> release_roblox_links(const fs::path& user_file, std::string_view entry) {
    return remove_default(user_file, entry, kSchemes);
}

}
