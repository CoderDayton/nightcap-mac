// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace nightcap::loader::detail {

struct PathRoots {
  std::filesystem::path executable_dir;
  std::filesystem::path loader_dir;  // directory of the image naming the path
  std::optional<std::filesystem::path> system_root;
};

// Paths built from the system root must stay inside it, also after the
// loader follows symlinks; app-relative paths have no such limit.
struct SearchPath {
  std::filesystem::path path;
  bool in_system_root = false;
};

// Resolves a dependency path or an LC_RPATH entry that is not @rpath-relative:
// @executable_path/ and @loader_path/ prefixes, and absolute paths under the
// system root. Returns nullopt for anything else, including relative paths
// and absolute paths when there is no system root.
std::optional<SearchPath> resolve_path(std::string_view path, const PathRoots& roots);

// `rpaths` are already resolved, nearest image first.
std::vector<SearchPath> candidate_paths(std::string_view install_name, const PathRoots& roots,
                                        const std::vector<SearchPath>& rpaths);

// Lexical: `path` and `root` must already be normalized or canonical.
bool is_within(const std::filesystem::path& path, const std::filesystem::path& root);

}
