// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sched.h>

#include <functional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::perf {

enum class GameModePolicy { kAuto, kOff };

enum class GameModeState {
    kDisabled,
    kUnavailable,
    kRequestFailed,
    kDeclinedCorePinning,
    kAlreadyActive,
    kActive,
    kStopped,
    kStopFailed
};

std::string_view game_mode_state_name(GameModeState state);

struct GameModeClient {
    std::function<int()> request_start;
    std::function<int()> request_end;
    std::function<int()> query_status;
    std::function<std::string()> last_error;
};

struct CpuAffinity {
    std::function<bool(cpu_set_t&)> read;
    std::function<bool(const cpu_set_t&)> apply_to_all_threads;
};

CpuAffinity host_cpu_affinity();
bool affinity_changed(const cpu_set_t& before, const cpu_set_t& after);

class GameModeSession {
public:
    static GameModeSession start(GameModePolicy policy);
    static GameModeSession start_with(GameModePolicy policy, GameModeClient client, CpuAffinity affinity = {});

    GameModeSession(GameModeSession&& other) noexcept;
    GameModeSession(const GameModeSession&) = delete;
    GameModeSession& operator=(const GameModeSession&) = delete;
    ~GameModeSession();

    GameModeState state() const { return state_; }
    const std::string& detail() const { return detail_; }
    bool active() const { return state_ == GameModeState::kActive || state_ == GameModeState::kAlreadyActive; }
    bool owns_request() const { return owns_request_; }
    Result<void> stop();

private:
    GameModeSession() = default;
    static GameModeSession begin(GameModePolicy policy, GameModeClient client, CpuAffinity affinity, void* library);
    void unload();
    std::string error_or(std::string_view fallback) const;

    GameModeState state_ = GameModeState::kStopped;
    std::string detail_;
    GameModeClient client_;
    void* library_ = nullptr;
    bool owns_request_ = false;
};

}
