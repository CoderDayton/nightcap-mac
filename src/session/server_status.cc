// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_status.h"

#include <nlohmann/json.hpp>

#include <cctype>

namespace nightcap::session {
namespace {

using json = nlohmann::json;

constexpr std::size_t kCursorMax = 2048;

int Count(const json& entry, const char* key) {
    const auto found = entry.find(key);
    if (found == entry.end() || !found->is_number_integer()) return 0;
    const auto value = found->get<std::int64_t>();
    return value < 0 || value > 1'000'000 ? 0 : static_cast<int>(value);
}

bool UrlSafe(std::string_view cursor) {
    for (const char raw : cursor) {
        const auto c = static_cast<unsigned char>(raw);
        if (std::isalnum(c) == 0 && c != '-' && c != '_' && c != '.' && c != '~' && c != '=' && c != '+' && c != '/') {
            return false;
        }
    }
    return true;
}

std::string Encode(std::string_view cursor) {
    std::string out;
    for (const char c : cursor) {
        if (c == '+')
            out += "%2B";
        else if (c == '/')
            out += "%2F";
        else if (c == '=')
            out += "%3D";
        else
            out += c;
    }
    return out;
}

}

std::optional<ServerPage> ParseServerPage(std::string_view body) {
    const json document = json::parse(body, nullptr, false);
    if (!document.is_object()) return std::nullopt;
    const auto data = document.find("data");
    if (data == document.end() || !data->is_array()) return std::nullopt;
    ServerPage page;
    for (const json& entry : *data) {
        if (!entry.is_object()) continue;
        const auto id = entry.find("id");
        if (id == entry.end() || !id->is_string()) continue;
        page.servers[id->get<std::string>()] = {
            ServerState::kOpen, Count(entry, "playing"), Count(entry, "maxPlayers")};
    }
    const auto next = document.find("nextPageCursor");
    if (next != document.end() && next->is_string()) {
        std::string cursor = next->get<std::string>();
        // A cursor that can't go back into a URL ends the walk as if more pages were left.
        if (cursor.size() > kCursorMax || !UrlSafe(cursor)) {
            page.cursor_unusable = true;
        } else {
            page.next_cursor = std::move(cursor);
        }
    }
    return page;
}

std::string ServerPageUrl(std::int64_t place_id, std::string_view cursor) {
    std::string url = "https://games.roblox.com/v1/games/" + std::to_string(place_id) +
                      "/servers/Public?sortOrder=Desc&excludeFullGames=false&limit=100";
    if (!cursor.empty()) url += "&cursor=" + Encode(cursor);
    return url;
}

std::map<std::string, ServerStatus> CheckServers(std::int64_t place_id, const std::set<std::string>& job_ids,
                                                 const FetchText& fetch, const std::atomic<bool>& cancel,
                                                 int max_pages) {
    std::map<std::string, ServerStatus> found;
    if (job_ids.empty()) return found;
    std::string cursor;
    bool read_all = false;
    for (int page = 0; page < max_pages && !cancel.load(); ++page) {
        const Result<std::string> body = fetch(ServerPageUrl(place_id, cursor), cancel);
        if (!body) break;
        const std::optional<ServerPage> parsed = ParseServerPage(*body);
        if (!parsed) break;
        for (const auto& [id, status] : parsed->servers) {
            if (job_ids.contains(id)) found[id] = status;
        }
        if (found.size() == job_ids.size()) return found;
        if (parsed->cursor_unusable) break;
        if (parsed->next_cursor.empty()) {
            read_all = true;
            break;
        }
        cursor = parsed->next_cursor;
    }
    if (read_all) {
        for (const std::string& id : job_ids) found.try_emplace(id, ServerStatus{ServerState::kClosed});
    }
    return found;
}

}
