// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SESSION_SERVER_INFO_H_
#define NIGHTCAP_SESSION_SERVER_INFO_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

#include "nightcap/config/settings.h"

namespace nightcap::session {

struct GameServerEndpoint {
  std::string address;
  std::uint16_t port = 0;
};

std::optional<GameServerEndpoint> ParseGameServerLog(std::string_view message);

std::string ParseIpInfoPlace(const nlohmann::json& document);

class AckPingEstimator {
 public:
  static constexpr std::size_t kAckBytes = 54;

  void OnSend(std::int64_t now_us);
  void OnReceive(std::int64_t now_us, std::size_t bytes);
  std::optional<int> EstimateMs(std::int64_t now_us) const;
  void Reset();

 private:
  static constexpr int kBinMs = 2;
  static constexpr int kBins = 200;
  static constexpr int kWindowSeconds = 3;
  static constexpr std::size_t kSendHistory = 128;
  static constexpr int kMinimumPeak = 12;

  struct Second {
    std::int64_t index = -1;
    std::array<std::uint16_t, kBins> bins{};
  };

  mutable std::mutex mutex_;
  std::array<std::int64_t, kSendHistory> sends_{};
  std::size_t send_count_ = 0;
  std::size_t send_next_ = 0;
  std::array<Second, kWindowSeconds> seconds_{};
};

class QuicRttTracker {
 public:
  void OnSample(std::uintptr_t connection, std::uint64_t smoothed_ns, std::int64_t now_us);
  std::optional<int> EstimateMs(std::int64_t now_us) const;
  void Reset();

 private:
  static constexpr std::size_t kConnections = 4;
  static constexpr std::int64_t kStaleUs = 2'000'000;
  static constexpr std::uint64_t kMaximumNs = 10'000'000'000;

  struct Connection {
    std::uintptr_t id = 0;
    std::uint64_t smoothed_ns = 0;
    std::int64_t last_us = 0;
    std::uint32_t samples = 0;
  };

  mutable std::mutex mutex_;
  std::array<Connection, kConnections> connections_{};
};

enum class PingRating { kGood, kFair, kPoor };
PingRating RatePing(int ping_ms);

struct OverlayPoint {
  int x = 0;
  int y = 0;
  bool operator==(const OverlayPoint& other) const {
    return x == other.x && y == other.y;
  }
};

OverlayPoint PlaceOverlay(config::OverlayPosition position, int view_width,
                          int view_height, int width, int height,
                          int top_margin, int margin);

struct OverlaySize {
  int width = 0;
  int height = 0;
};

struct OverlayRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  bool operator==(const OverlayRect& other) const {
    return x == other.x && y == other.y && width == other.width &&
           height == other.height;
  }
};

struct OverlayLayout {
  OverlayRect popup;
  OverlayRect hud;
  OverlayRect bounds;
};

OverlayLayout LayOutOverlay(config::OverlayPosition hud_position, int view_width,
                            int view_height, OverlaySize popup,
                            OverlaySize hud, float scale,
                            float popup_presence = 1.0F, int popup_top = 12);

// Moves a bubble's opacity toward 1 when it should show and toward 0 when it
// should not, covering the full range in fade_us.
float StepFade(float opacity, bool shown, std::int64_t elapsed_us,
               std::int64_t fade_us);

class OverlayConfigReloader final {
 public:
  struct Stamp {
    std::int64_t seconds = 0;
    std::int64_t nanoseconds = 0;
    std::int64_t size = -1;
    std::uint64_t inode = 0;
    bool operator==(const Stamp& other) const {
      return seconds == other.seconds && nanoseconds == other.nanoseconds &&
             size == other.size && inode == other.inode;
    }
  };

  OverlayConfigReloader(std::filesystem::path file,
                        const config::OverlaySettings& launched);

  std::optional<config::OverlaySettings> Reload(const config::OverlaySettings& current,
                                      std::string* error);

 private:
  std::optional<config::OverlaySettings> Read(std::string* error);

  std::filesystem::path file_;
  Stamp written_;
  config::OverlaySettings seen_;
};

}

#endif
