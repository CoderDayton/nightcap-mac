// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/build_info.h"

#include "git_build_info.h"

#ifndef NIGHTCAP_PROJECT_VERSION
#define NIGHTCAP_PROJECT_VERSION "unknown"
#endif
#ifndef NIGHTCAP_BUILD_REVISION
#define NIGHTCAP_BUILD_REVISION "unknown"
#endif
#ifndef NIGHTCAP_BUILD_GIT_COMMIT
#define NIGHTCAP_BUILD_GIT_COMMIT "unknown"
#endif
#ifndef NIGHTCAP_BUILD_GIT_DIRTY
#define NIGHTCAP_BUILD_GIT_DIRTY "unknown"
#endif
#ifndef NIGHTCAP_BUILD_TYPE
#define NIGHTCAP_BUILD_TYPE "unknown"
#endif
#ifndef NIGHTCAP_BUILD_COMPILER
#define NIGHTCAP_BUILD_COMPILER "unknown"
#endif
#ifndef NIGHTCAP_BUILD_TARGET
#define NIGHTCAP_BUILD_TARGET "unknown"
#endif

namespace nightcap::runtime {

BuildInfo CurrentBuildInfo() {
    return BuildInfo{NIGHTCAP_PROJECT_VERSION, NIGHTCAP_BUILD_REVISION, NIGHTCAP_BUILD_GIT_COMMIT,
                     NIGHTCAP_BUILD_GIT_DIRTY, NIGHTCAP_BUILD_TYPE,     NIGHTCAP_BUILD_COMPILER,
                     NIGHTCAP_BUILD_TARGET};
}

std::string FormatBuildVersion(const BuildInfo& build) {
    std::string text = build.version;
    if (build.revision != "unknown" && build.revision != "0") text += " r" + build.revision;
    if (build.git_commit != "unknown") {
        text += " (" + build.git_commit.substr(0, 7);
        if (build.git_dirty == "true") text += ", modified";
        text += ')';
    }
    return text;
}

}  // namespace nightcap::runtime
