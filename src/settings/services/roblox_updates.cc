// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/roblox_updates.h"

#include <nlohmann/json.hpp>
#include <charconv>
#include <sstream>
#include <utility>
#include <vector>

#include "nightcap/runtime/text_file.h"
#include "settings/services/updater_process.h"

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kStateLimit = 1u << 20;

std::optional<RobloxBuild> BuildFrom(const nlohmann::json& value) {
    if (!value.is_object()) return std::nullopt;
    const auto name = value.find("version_name");
    const auto client = value.find("client_version");
    if (name == value.end() || client == value.end() || !name->is_string() || !client->is_string()) return std::nullopt;
    RobloxBuild build{name->get<std::string>(), client->get<std::string>()};
    if (build.version_name.empty() && build.client_version.empty()) return std::nullopt;
    return build;
}

Result<std::optional<nlohmann::json>> ReadJson(const fs::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, kStateLimit);
    if (!read) return fail(read.error);
    if (read.missing) return std::optional<nlohmann::json>();
    nlohmann::json value = nlohmann::json::parse(read.text, nullptr, false);
    if (value.is_discarded()) return fail(file.string() + " is not valid JSON");
    return std::optional<nlohmann::json>(std::move(value));
}

}

Result<RobloxUpdates> ReadRobloxUpdates(const fs::path& data_root) {
    RobloxUpdates updates;
    NIGHTCAP_TRY(current, ReadJson(data_root / "current.json"));
    if (current) updates.installed = BuildFrom(*current);
    NIGHTCAP_TRY(state, ReadJson(data_root / "update.json"));
    if (state && state->is_object()) {
        if (const auto seen = state->find("latest_seen"); seen != state->end()) updates.latest_seen = BuildFrom(*seen);
        if (const auto checked = state->find("checked_at"); checked != state->end() && checked->is_number_integer()) {
            updates.checked_at = checked->get<std::int64_t>();
        }
    }
    return updates;
}

Result<RobloxBuild> CheckLatestRoblox(const fs::path& updater, std::stop_token stop,
                                      std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY(finished, RunHelper(updater, {"check-latest"}, std::move(stop), timeout));
    if (!WIFEXITED(finished.status) || WEXITSTATUS(finished.status) != 0) {
        const std::string reason = LastLine(finished.err);
        return fail(reason.empty() ? "the updater could not check for a new Roblox" : reason);
    }
    const std::string line = LastLine(finished.out);
    const std::size_t space = line.find(' ');
    if (space == std::string::npos || space == 0 || space + 1 >= line.size()) {
        return fail("the updater gave an answer Settings cannot read");
    }
    return RobloxBuild{line.substr(0, space), line.substr(space + 1)};
}

Result<RobloxAssessment> AssessInstalledRoblox(const fs::path& updater, bool online, std::stop_token stop,
                                               RobloxApp app, std::chrono::milliseconds timeout) {
    std::vector<std::string> arguments{"assess"};
    if (app == RobloxApp::kStudio) arguments.insert(arguments.end(), {"--product", "studio"});
    if (!online) arguments.emplace_back("--offline");
    NIGHTCAP_TRY(finished, RunHelper(updater, arguments, std::move(stop), timeout));
    if (!WIFEXITED(finished.status) || WEXITSTATUS(finished.status) != 0) {
        const std::string reason = LastLine(finished.err);
        return fail(reason.empty() ? "the updater could not check Roblox" : reason);
    }
    std::istringstream words(LastLine(finished.out));
    RobloxAssessment assessment;
    words >> assessment.state >> assessment.installed >> assessment.newest;
    for (std::string flag; words >> flag;) {
        if (flag == "stale") assessment.stale = true;
        if (flag.starts_with("size=")) {
            std::uint64_t bytes = 0;
            const char* first = flag.data() + 5;
            const char* last = flag.data() + flag.size();
            const auto [end, error] = std::from_chars(first, last, bytes);
            if (error == std::errc() && end == last && end != first) assessment.download_bytes = bytes;
        }
    }
    const bool known = assessment.state == "missing" || assessment.state == "current" ||
                       assessment.state == "available" || assessment.state == "required";
    if (!known || assessment.installed.empty() || assessment.newest.empty()) {
        return fail("the updater gave an answer Settings cannot read");
    }
    if (assessment.installed == "-") assessment.installed.clear();
    if (assessment.newest == "-") assessment.newest.clear();
    return assessment;
}

}
