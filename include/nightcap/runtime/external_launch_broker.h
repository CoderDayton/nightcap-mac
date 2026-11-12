// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_EXTERNAL_LAUNCH_BROKER_H_
#define NIGHTCAP_RUNTIME_EXTERNAL_LAUNCH_BROKER_H_

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "nightcap/base/status.h"

namespace nightcap::runtime {

inline constexpr std::size_t kMaximumLaunchLinkBytes = 64 * 1024;
inline constexpr std::size_t kMaximumPendingExternalLaunches = 8;

bool IsRobloxLaunchLink(std::string_view link);
std::string RedactRobloxLaunchLinks(std::string_view text);

struct ExternalLaunchBrokerOptions {
  std::filesystem::path socket_path;
  std::size_t maximum_pending_launches = kMaximumPendingExternalLaunches;
  int forwarding_timeout_ms = 30000;
};

using DispatchExternalLaunchFn = Status (*)(void* context, const std::string& link);

struct ExternalLaunchSink {
  void* context = nullptr;
  DispatchExternalLaunchFn dispatch = nullptr;

  bool valid() const { return dispatch != nullptr; }
};

Status ResolveExternalLaunchSocketPath(bool owner, std::filesystem::path* socket_path);

class ExternalLaunchBroker final {
 public:
  ~ExternalLaunchBroker();

  ExternalLaunchBroker(const ExternalLaunchBroker&) = delete;
  ExternalLaunchBroker& operator=(const ExternalLaunchBroker&) = delete;
  ExternalLaunchBroker(ExternalLaunchBroker&&) = delete;
  ExternalLaunchBroker& operator=(ExternalLaunchBroker&&) = delete;

  static Status StartOwnerAfterLockAcquired(ExternalLaunchBrokerOptions options,
                                            std::shared_ptr<ExternalLaunchBroker>* broker,
                                            const std::string* initial_link = nullptr);

  static Status ForwardToOwner(const ExternalLaunchBrokerOptions& options, const std::string& link);

  Status QueueInitialRequest(std::string link);

  Status Drain(const ExternalLaunchSink& sink, std::size_t maximum_requests);

  Status Shutdown();
  std::size_t pending_launch_count() const;
  const std::filesystem::path& socket_path() const;

 private:
  class Impl;
  explicit ExternalLaunchBroker(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> impl_;
};

Status InstallActiveExternalLaunchBroker(const std::shared_ptr<ExternalLaunchBroker>& broker);
void ClearActiveExternalLaunchBroker(const ExternalLaunchBroker* broker);
std::shared_ptr<ExternalLaunchBroker> GetActiveExternalLaunchBroker();
Status DrainActiveExternalLaunchRequests(const ExternalLaunchSink& sink, std::size_t maximum_requests);

}

#endif
