// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_RUNTIME_BUILD_INFO_H_
#define NIGHTCAP_RUNTIME_BUILD_INFO_H_

#include <string>

namespace nightcap::runtime {

// What CMake learned about this build; "unknown" for anything it could not.
struct BuildInfo {
    std::string version;
    // Commits since the latest release tag.
    std::string revision;
    std::string git_commit;
    std::string git_dirty;
    std::string build_type;
    std::string compiler;
    std::string target;
};

BuildInfo CurrentBuildInfo();

// "1.0.0 r54 (8bb1521)": version, revision and short commit. Leaves out what
// the build could not learn, and marks an uncommitted tree as modified.
std::string FormatBuildVersion(const BuildInfo& build);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_BUILD_INFO_H_
