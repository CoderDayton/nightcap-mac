// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#pragma once

#include <sys/socket.h>
#include <sys/types.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "nightcap/config/settings.h"
#include "nightcap/overlay/controls.h"
#include "nightcap/overlay/stack.h"
#include "nightcap/session/client_log.h"
#include "nightcap/session/geo.h"

namespace nightcap::session {

using DatagramHook = void (*)(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes);

struct OverlayOptions {
    std::shared_ptr<overlay::Stack> stack;  // required
    config::OverlaySettings settings;
    std::filesystem::path config_file;
    std::filesystem::path font_folder;
    std::filesystem::path geo_cache_file;
    std::string last_place{};  // of the last server played on, for edit mode outside a game
    GeoFetch fetch;
    // The settings now in use, at the start and after each change.
    std::function<void(const config::OverlaySettings&)> on_settings;
    std::function<void(DatagramHook)> install_datagram_hook;
    // The current server's location once found, off the lookup's thread.
    std::function<void(const std::string& place)> on_place;
};

class ServerInfoOverlay {
public:
    explicit ServerInfoOverlay(OverlayOptions options);
    ~ServerInfoOverlay();
    ServerInfoOverlay(const ServerInfoOverlay&) = delete;
    ServerInfoOverlay& operator=(const ServerInfoOverlay&) = delete;

    void Start();
    void Stop();
    void Apply(const config::OverlaySettings& settings);
    // For edit mode: what is switched there is applied here and saved to the config file.
    overlay::Controls Controls();
    void OnGameEvent(const GameEvent& event);

    bool worker_running() const;
    bool hooks_installed() const;

    static void ObserveDatagram(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
