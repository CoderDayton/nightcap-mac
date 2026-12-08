// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "path_resolution.h"

namespace nightcap::loader::detail {
namespace {

using std::filesystem::path;

constexpr std::string_view kRpathPrefix = "@rpath/";

// "@token" alone or "@token/rest". A longer name such as "@tokenX" is not a match.
std::optional<path> expand_token(std::string_view text, std::string_view token, const path& base) {
    if (!text.starts_with(token)) return std::nullopt;
    const std::string_view rest = text.substr(token.size());
    if (rest.empty()) return base.lexically_normal();
    if (rest.front() != '/') return std::nullopt;
    return (base / path(rest.substr(1))).lexically_normal();
}

}

bool is_within(const path& candidate, const path& root) {
    const path relative = candidate.lexically_relative(root);
    return !relative.empty() && *relative.begin() != "..";
}

std::optional<SearchPath> resolve_path(std::string_view text, const PathRoots& roots) {
    if (text.empty()) return std::nullopt;
    if (text.front() == '@') {
        if (auto p = expand_token(text, "@executable_path", roots.executable_dir)) return SearchPath{*p};
        if (auto p = expand_token(text, "@loader_path", roots.loader_dir)) return SearchPath{*p};
        return std::nullopt;
    }
    if (text.front() != '/' || !roots.system_root) return std::nullopt;
    const path root = roots.system_root->lexically_normal();
    const path resolved = (root / path(text).relative_path()).lexically_normal();
    if (!is_within(resolved, root)) return std::nullopt;
    return SearchPath{resolved, true};
}

std::vector<SearchPath> candidate_paths(std::string_view install_name, const PathRoots& roots,
                                        const std::vector<SearchPath>& rpaths) {
    std::vector<SearchPath> out;
    if (install_name.starts_with(kRpathPrefix)) {
        const path rest(install_name.substr(kRpathPrefix.size()));
        for (const SearchPath& rpath : rpaths) {
            path candidate = (rpath.path / rest).lexically_normal();
            if (rpath.in_system_root &&
                (!roots.system_root || !is_within(candidate, roots.system_root->lexically_normal()))) {
                continue;
            }
            out.push_back(SearchPath{std::move(candidate), rpath.in_system_root});
        }
        return out;
    }
    if (auto p = resolve_path(install_name, roots)) out.push_back(std::move(*p));
    return out;
}

}
