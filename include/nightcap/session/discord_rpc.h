// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SESSION_DISCORD_RPC_H_
#define NIGHTCAP_SESSION_DISCORD_RPC_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "nightcap/config/settings.h"

namespace nightcap::session {

enum class PresencePhase {
  kBrowsing,
  kJoining,
  kPlaying,
};

struct LaunchRequest {
  int64_t place_id = 0;
  std::string game_instance_id;
  std::string reserved_server_access_code;
  std::string access_code;
  std::string link_code;
};

struct DiscordRpcActivity {
  std::string name;
  std::string details;
  std::string state;
  std::optional<int64_t> start_timestamp;
  std::string large_image;
  std::string large_text;
  std::string small_image;
  std::string small_text;
  std::string button_label;
  std::string button_url;
};

bool IsPublicDiscordJoin(const LaunchRequest& request);
std::string BuildDiscordJoinUrl(const LaunchRequest& request);
DiscordRpcActivity BuildDiscordRpcActivity(const config::DiscordRpcSettings& config, PresencePhase phase,
                                           const LaunchRequest* request, std::string place_name,
                                           int64_t session_started_at, std::string place_icon_url = {},
                                           std::string creator_name = {});

class DiscordRpcSession final {
 public:
  explicit DiscordRpcSession(config::DiscordRpcSettings config);
  ~DiscordRpcSession();
  DiscordRpcSession(const DiscordRpcSession&) = delete;
  DiscordRpcSession& operator=(const DiscordRpcSession&) = delete;

  bool Start(std::string* detail = nullptr);
  void Stop();
  void Notify(PresencePhase phase, const LaunchRequest* request);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
