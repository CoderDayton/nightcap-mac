// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/nightcap_updates.h"

#include <sys/wait.h>

#include <nlohmann/json.hpp>
#include <utility>

#include "settings/services/updater_process.h"

namespace nightcap::settings {

Result<NightcapUpdate> CheckNightcapUpdate(const std::filesystem::path& updater, bool force, std::stop_token stop,
                                           std::chrono::milliseconds timeout) {
    std::vector<std::string> args = {"check-latest", "--product", "nightcap"};
    if (force) args.emplace_back("--force");
    NIGHTCAP_TRY(finished, RunHelper(updater, args, std::move(stop), timeout));
    if (!WIFEXITED(finished.status) || WEXITSTATUS(finished.status) != 0) {
        const std::string reason = LastLine(finished.err);
        return fail(reason.empty() ? "the updater could not check for a new Nightcap" : reason);
    }
    const nlohmann::json json = nlohmann::json::parse(finished.out, nullptr, false);
    if (!json.is_object()) return fail("the updater gave an answer the launcher cannot read");
    NightcapUpdate update;
    const auto text = [&json](const char* key) {
        const auto it = json.find(key);
        return it != json.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    update.installed = text("installed");
    if (const auto latest = json.find("latest"); latest != json.end() && latest->is_string()) {
        update.latest = latest->get<std::string>();
    }
    update.page = text("page");
    update.kind = text("kind");
    update.package = text("package");
    update.command = text("command");
    update.note = text("note");
    const auto flag = [&json](const char* key) {
        const auto it = json.find(key);
        return it != json.end() && it->is_boolean() && it->get<bool>();
    };
    if (const auto checked = json.find("checked_at"); checked != json.end() && checked->is_number_integer()) {
        update.checked_at = checked->get<std::int64_t>();
    }
    update.newer = flag("newer");
    update.can_install = flag("can_install");
    return update;
}

}
