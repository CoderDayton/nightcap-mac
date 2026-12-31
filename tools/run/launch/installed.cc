// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/installed.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/macho_program.h"
#include "nightcap/update/client.h"

namespace nightcap::run {

std::filesystem::path installed_client(const nightcap::runtime::Environment& environment,
                                       const nightcap::runtime::Paths& paths, bool update) {
    const nightcap::Result<bool> updated =
        update ? nightcap::update::run_startup_update(environment, paths)
               : nightcap::Result<bool>(nightcap::update::find_updater(environment).has_value());
    if (!updated) {
        const std::string reason = nightcap::update::describe_update_failure(updated.error().message);
        std::fprintf(stderr, "nightcap: Roblox update preflight failed: %s\n", reason.c_str());
        (void)nightcap::desktop::ShowFailureDialog(
            environment, "Nightcap could not update or verify the Roblox installation.\n\n" + reason);
        return {};
    }
    std::filesystem::path executable = nightcap::update::active_client_executable(paths);
    // Payloads unpacked before programs kept their execute bits; Crashpad checks for them.
    if (!executable.empty()) nightcap::runtime::MarkMachOPrograms(executable.parent_path());
    if (executable.empty()) {
        std::fprintf(stderr, "nightcap: no Roblox client is installed%s\n",
                     *updated ? "" : ", and nightcap-updater was not found to install one");
    }
    return executable;
}

std::filesystem::path installed_studio(const nightcap::runtime::Paths& paths) {
    std::filesystem::path executable = nightcap::update::active_studio_executable(paths);
    if (executable.empty()) {
        std::fputs(
            "nightcap: Roblox Studio isn't installed; install it from the launcher or with "
            "nightcap-updater update --product studio\n",
            stderr);
    } else {
        nightcap::runtime::MarkMachOPrograms(executable.parent_path());
    }
    return executable;
}

std::filesystem::path installed_system_root() {
    const char* root = std::getenv("NIGHTCAP_SYSTEM_ROOT");
    if (root != nullptr && root[0] != '\0') return root;
    const std::filesystem::path installed_root = nightcap::runtime::InstalledSystemRoot();
    return installed_root.empty() ? std::filesystem::path(NIGHTCAP_DEFAULT_SYSTEM_ROOT) : installed_root;
}

}
