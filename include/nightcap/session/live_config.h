// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/settings.h"

namespace nightcap::session {

bool FollowsLive(std::string_view key);
bool SameLive(const config::Settings& a, const config::Settings& b);

// `current` with each live setting that `read` changed from `seen`, the file's
// last reading. A key in `rejected` keeps its value: the file got it wrong.
config::Settings FollowLive(config::Settings current, const config::Settings& seen, const config::Settings& read,
                            const std::vector<std::string>& rejected);

// Follows config.yaml on its own thread and calls `apply` once the live settings change.
class LiveConfig {
 public:
  using Apply = std::function<void(const config::Settings& before, const config::Settings& after)>;

  static Result<std::unique_ptr<LiveConfig>> Start(std::filesystem::path file, const config::Settings& launched,
                                                   Apply apply);
  ~LiveConfig();
  LiveConfig(const LiveConfig&) = delete;
  LiveConfig& operator=(const LiveConfig&) = delete;

  struct State;

 private:
  explicit LiveConfig(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};

}
