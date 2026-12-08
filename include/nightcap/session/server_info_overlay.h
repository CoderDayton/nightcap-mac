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
#include "nightcap/session/client_log.h"
#include "nightcap/session/geo.h"

namespace nightcap::session {

using DatagramHook = void (*)(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes);
using QuicRttHook = void (*)(std::uintptr_t connection, std::uint64_t smoothed_ns);

struct OverlayOptions {
    config::OverlaySettings settings;
    std::filesystem::path config_file;
    std::filesystem::path font_folder;
    std::filesystem::path geo_cache_file;
    GeoFetch fetch;
    std::function<void(DatagramHook)> install_datagram_hook;
    std::function<void(QuicRttHook)> install_quic_hook;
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
    void OnGameEvent(const GameEvent& event);

    bool worker_running() const;
    bool hooks_installed() const;

    static void ObserveDatagram(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes);
    static void ObserveQuicRtt(std::uintptr_t connection, std::uint64_t smoothed_ns);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
