// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/socket.h>
#include <sys/types.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/network/http_client.h"
#include "nightcap/session/client_log.h"
#include "nightcap/session/join_log.h"

namespace nightcap::session {

// What a game's events change in the client that runs it. Any may be empty. All but `observe_datagrams` are called on
// the log's thread.
struct GameWatchHooks {
    std::function<void(std::string link)> open_link;
    std::function<void(bool in_game)> in_game;
    std::function<void()> playing;
    std::function<void()> close_after_leaving;
    std::function<void(void (*observer)(bool outgoing, const sockaddr* peer, socklen_t length, ssize_t bytes))>
        observe_datagrams;
};

struct GameWatchOptions {
    config::Settings settings;
    std::filesystem::path config_file;
    std::filesystem::path state_root;
    std::filesystem::path cache_root;
    std::filesystem::path log_folder;
    std::filesystem::path font_folder;
    bool overlays = true;  // off for a client without a window
    network::HttpOptions http;
    // Hears of links from before the watch starts, so it outlives it.
    JoinLog* joins = nullptr;
    GameWatchHooks hooks;
};

// Follows the client's log: Discord status, the overlays' server info, the server history and the time played.
class GameWatch {
public:
    static std::unique_ptr<GameWatch> Start(GameWatchOptions options);
    ~GameWatch();
    GameWatch(const GameWatch&) = delete;
    GameWatch& operator=(const GameWatch&) = delete;

    void Apply(const config::Settings& before, const config::Settings& after);
    void On(const GameEvent& event);

    // Saves the time played when the client ends the process itself, which runs no destructor.
    static void SavePlayTime();

private:
    struct State;
    explicit GameWatch(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}
