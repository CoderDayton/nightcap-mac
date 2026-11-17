// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SESSION_SERVER_INFO_OVERLAY_H_
#define NIGHTCAP_SESSION_SERVER_INFO_OVERLAY_H_

#include <sys/socket.h>
#include <sys/types.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include "nightcap/config/settings.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/session/client_log.h"

namespace nightcap::session {

class ServerInfoOverlay final : public graphics::OverlaySource {
 public:
  ServerInfoOverlay(config::OverlaySettings config, std::filesystem::path config_file,
                    std::filesystem::path font_folder = {});
  ~ServerInfoOverlay() override;
  ServerInfoOverlay(const ServerInfoOverlay&) = delete;
  ServerInfoOverlay& operator=(const ServerInfoOverlay&) = delete;

  void Start();
  void Stop();

  static void OnGameEvent(const GameEvent& event);
  static void ObserveDatagram(bool outgoing, const sockaddr* peer, socklen_t peer_length, ssize_t bytes);
  static void ObserveQuicRtt(std::uintptr_t connection, std::uint64_t smoothed_ns);

  void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float scale) override;
  bool Visible() const override;
  bool Take(std::uint64_t have, graphics::OverlayImage* image) override;

 private:
  struct Content {
    bool visible = false;
    bool show_popup = false;
    bool show_hud = false;
    int popup_alpha = 0;
    int hud_alpha = 0;
    std::string place;
    int ping_ms = -1;
    int fps = -1;
    bool show_fps = false;
    bool show_ping = false;
    config::OverlayPosition position = config::OverlayPosition::kBottomLeft;
    int location_offset = 12;
    int pixel_width = 0;
    int pixel_height = 0;
    float scale = 1.0F;
    bool operator==(const Content& other) const;
  };

  void Run();
  void Hide(const Content& content);

  config::OverlaySettings config_;
  std::filesystem::path config_file_;
  std::filesystem::path font_folder_;
  std::thread worker_;
  std::mutex wait_mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  bool started_ = false;
  std::atomic<bool> cancel_lookup_{false};

  std::atomic<std::uint32_t> view_width_{0};
  std::atomic<std::uint32_t> view_height_{0};
  std::atomic<float> view_scale_{1.0F};
  std::atomic<std::uint64_t> presented_{0};
  std::atomic<bool> visible_{false};

  std::mutex frame_mutex_;
  Content shown_;
  graphics::OverlayImage image_;
};

}

#endif
