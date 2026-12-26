// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/app_cache.h"

#include <unistd.h>

#include <cstdio>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "nightcap/instance/spawn.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;

// Run from the host's own folders: the AppImage's copy of PATH leads into it.
void run_host_tool(const char* name, std::vector<std::string> arguments) {
    for (const char* dir : {"/usr/local/bin", "/usr/bin", "/bin"}) {
        const fs::path program = fs::path(dir) / name;
        if (::access(program.c_str(), X_OK) != 0) continue;
        arguments.insert(arguments.begin(), program.string());
        const Result<void> started =
            spawn_detached({program, std::move(arguments), {"PATH=/usr/local/bin:/usr/bin:/bin"}, {}});
        if (!started) std::fprintf(stderr, "[nightcap] app menu: %s\n", started.error().message.c_str());
        return;
    }
}

}

void refresh_app_cache(const fs::path& applications) {
    run_host_tool("update-desktop-database", {"-q", applications.string()});
    const fs::path types = applications.parent_path() / "mime";
    std::error_code error;
    if (fs::is_directory(types / "packages", error)) run_host_tool("update-mime-database", {types.string()});
}

}
