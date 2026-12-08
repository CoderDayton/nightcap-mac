// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SESSION_GAME_STATUS_H_
#define NIGHTCAP_SESSION_GAME_STATUS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::session {

// A game sets its Discord status by printing "[BloxstrapRPC] " and a SetRichPresence
// JSON message to the client's log. kKeep: field not sent; kRestore: "<reset>", ours again.
enum class Change { kKeep, kRestore, kClear, kSet };

template <class T>
struct StatusField {
    Change change = Change::kKeep;
    T value{};
    friend bool operator==(const StatusField&, const StatusField&) = default;
};

struct StatusImage {
    StatusField<std::int64_t> asset;
    StatusField<std::string> text;
    friend bool operator==(const StatusImage&, const StatusImage&) = default;
};

struct GameStatus {
    StatusField<std::string> details;
    StatusField<std::string> state;
    StatusField<std::int64_t> start;
    StatusField<std::int64_t> end;
    StatusImage large;
    StatusImage small;
    friend bool operator==(const GameStatus&, const GameStatus&) = default;
};

std::optional<GameStatus> ParseGameStatus(std::string_view line);

// Folds `update` into `held`; a restored field goes back to kKeep. False when nothing changed.
bool Merge(GameStatus& held, const GameStatus& update);

}

#endif
