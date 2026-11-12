// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_PAYLOAD_UPDATE_PREFLIGHT_H_
#define NIGHTCAP_RUNTIME_PAYLOAD_UPDATE_PREFLIGHT_H_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::runtime {

struct PayloadUpdatePreflightResult {
  bool attempted = false;
  std::string error;
  // Last failure the updater reported on its own stderr. Empty when the
  // updater never ran or never explained itself.
  std::string details;

  explicit operator bool() const { return error.empty(); }
};

PayloadUpdatePreflightResult RunPayloadUpdatePreflight(
    const Environment& environment, const Paths& paths,
    bool force_run_latest = false);

// Turns the updater's failure into dialog text: its FAQ hint as a sentence
// first, then the underlying error without the updater's internal prefixes.
std::string DescribeUpdateFailure(std::string_view details);

// The installed Roblox client's executable, as the updater last left it.
// Empty when none is installed.
std::filesystem::path ActiveClientExecutable(const Paths& paths);

// Whether the active client version is current: "Required" or "Recommended"
// when it needs an update, anything else when it does not.
using UpgradeActionQuery = std::function<std::string(
    const std::string& version_name, const std::atomic<bool>* cancel)>;

class BackgroundPayloadUpdate final {
 public:
  ~BackgroundPayloadUpdate();
  // When `ask_roblox` says the active version needs an update, the first
  // check runs right away instead of after the startup delay.
  void Start(const Environment& environment, const Paths& paths,
             std::chrono::milliseconds interval = std::chrono::minutes(30),
             UpgradeActionQuery ask_roblox = {});
  void Stop();

 private:
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread worker_;
  bool stopped_ = false;
  std::atomic<bool> cancel_{false};
  int child_ = -1;
};

}  // namespace nightcap::runtime

#endif
