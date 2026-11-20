// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "nightcap/base/result.h"
#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::update {

class UpdaterOutput {
 public:
  void feed(std::string_view bytes);
  void finish();
  const std::string& failure() const { return failure_; }

 private:
  void complete_line();

  std::string line_;
  bool overflow_ = false;
  std::string failure_;
};

std::string_view utf8_prefix(std::string_view text, std::size_t max_bytes);
std::string exit_details(int wait_status, std::string_view reported);
std::string describe_update_failure(std::string_view details);
Result<bool> run_startup_update(const runtime::Environment& environment, const runtime::Paths& paths);
std::filesystem::path active_client_executable(const runtime::Paths& paths);
std::optional<std::filesystem::path> find_updater(const runtime::Environment& environment);

struct BackgroundSchedule {
  std::chrono::milliseconds first{std::chrono::minutes(2)};
  std::chrono::milliseconds every{std::chrono::minutes(30)};
};

class BackgroundUpdate {
 public:
  BackgroundUpdate() = default;
  BackgroundUpdate(const BackgroundUpdate&) = delete;
  BackgroundUpdate& operator=(const BackgroundUpdate&) = delete;
  ~BackgroundUpdate();

  void start(const runtime::Environment& environment, const runtime::Paths& paths, BackgroundSchedule schedule = {});
  void stop();
  int runs() const { return runs_.load(std::memory_order_acquire); }

 private:
  std::mutex mutex_;
  std::thread worker_;
  int wake_ = -1;
  std::atomic<int> runs_{0};
};

}
