// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_status.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

#include <nlohmann/json.hpp>

namespace nightcap::session {
namespace {

using Json = nlohmann::json;

constexpr std::string_view kMarker = "[BloxstrapRPC] ";
constexpr std::string_view kAssetPrefix = "rbxassetid://";
constexpr std::size_t kTextMax = 128;

const Json* member(const Json& object, const char* key) {
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

StatusField<std::string> text(const Json* value) {
    if (value == nullptr || !value->is_string()) return {};
    std::string s = value->get<std::string>();
    if (s == "<reset>") return {Change::kRestore, {}};
    if (s.empty()) return {Change::kClear, {}};
    if (std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; })) {
        return {};
    }
    if (s.size() > kTextMax) {
        std::size_t end = kTextMax;
        while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) --end;
        s.resize(end);
    }
    return {Change::kSet, std::move(s)};
}

std::optional<std::int64_t> whole(const Json& value) {
    if (value.is_number_integer()) {
        if (value.is_number_unsigned()) {
            const auto u = value.get<std::uint64_t>();
            if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return std::nullopt;
            return static_cast<std::int64_t>(u);
        }
        return value.get<std::int64_t>();
    }
    if (value.is_number_float()) {
        const double d = value.get<double>();
        if (!std::isfinite(d) || d < 0 || d >= 9.2e18) return std::nullopt;
        return static_cast<std::int64_t>(d);
    }
    return std::nullopt;
}

StatusField<std::int64_t> time(const Json* value) {
    if (value == nullptr) return {};
    const std::optional<std::int64_t> seconds = whole(*value);
    if (!seconds || *seconds < 0) return {};
    if (*seconds == 0) return {Change::kClear, 0};
    return {Change::kSet, *seconds};
}

StatusField<std::int64_t> asset(const Json* value) {
    if (value == nullptr) return {};
    std::optional<std::int64_t> id;
    if (value->is_string()) {
        std::string_view s = value->get_ref<const std::string&>();
        if (s.starts_with(kAssetPrefix)) s.remove_prefix(kAssetPrefix.size());
        std::int64_t parsed = 0;
        const auto [end, failure] = std::from_chars(s.data(), s.data() + s.size(), parsed);
        if (failure == std::errc() && end == s.data() + s.size()) id = parsed;
    } else {
        id = whole(*value);
    }
    if (!id || *id <= 0) return {};
    return {Change::kSet, *id};
}

StatusImage image(const Json* value) {
    if (value == nullptr || !value->is_object()) return {};
    const auto flag = [value](const char* key) {
        const Json* f = member(*value, key);
        return f != nullptr && f->is_boolean() && f->get<bool>();
    };
    if (flag("reset")) return {{Change::kRestore, 0}, {Change::kRestore, {}}};
    if (flag("clear")) return {{Change::kClear, 0}, {Change::kClear, {}}};
    return {asset(member(*value, "assetId")), text(member(*value, "hoverText"))};
}

template <class T>
bool fold(StatusField<T>& held, const StatusField<T>& update) {
    if (update.change == Change::kKeep) return false;
    StatusField<T> next = update.change == Change::kRestore ? StatusField<T>{} : update;
    if (next == held) return false;
    held = std::move(next);
    return true;
}

}

std::optional<GameStatus> ParseGameStatus(std::string_view line) {
    const std::size_t at = line.find(kMarker);
    if (at == std::string_view::npos) return std::nullopt;
    const Json message = Json::parse(line.substr(at + kMarker.size()), nullptr, false);
    if (!message.is_object()) return std::nullopt;
    const Json* command = member(message, "command");
    if (command == nullptr || !command->is_string() || command->get_ref<const std::string&>() != "SetRichPresence") {
        return std::nullopt;
    }
    const Json* data = member(message, "data");
    if (data == nullptr || !data->is_object()) return std::nullopt;
    GameStatus status;
    status.details = text(member(*data, "details"));
    status.state = text(member(*data, "state"));
    status.start = time(member(*data, "timeStart"));
    status.end = time(member(*data, "timeEnd"));
    status.large = image(member(*data, "largeImage"));
    status.small = image(member(*data, "smallImage"));
    return status;
}

bool Merge(GameStatus& held, const GameStatus& update) {
    bool changed = fold(held.details, update.details);
    changed |= fold(held.state, update.state);
    changed |= fold(held.start, update.start);
    changed |= fold(held.end, update.end);
    changed |= fold(held.large.asset, update.large.asset);
    changed |= fold(held.large.text, update.large.text);
    changed |= fold(held.small.asset, update.small.asset);
    changed |= fold(held.small.text, update.small.text);
    return changed;
}

}
