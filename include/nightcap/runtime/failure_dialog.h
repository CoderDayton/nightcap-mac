// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_FAILURE_DIALOG_H_
#define NIGHTCAP_RUNTIME_FAILURE_DIALOG_H_

#include <filesystem>
#include <string_view>

#include "nightcap/runtime/environment.h"

namespace nightcap {
namespace runtime {

// Canaries and headless sessions remain non-interactive.
bool FailureDialogsEnabled(const Environment& environment);

bool ShowFailureDialog(const Environment& environment,
                       std::string_view message);
bool ShowWarningDialog(const Environment& environment,
                       std::string_view message);

// The helper starts before the client's threads: a process that has crashed
// cannot show its own dialog.
class FailureDialogMonitor final {
 public:
  FailureDialogMonitor() = default;
  ~FailureDialogMonitor();

  FailureDialogMonitor(const FailureDialogMonitor&) = delete;
  FailureDialogMonitor& operator=(const FailureDialogMonitor&) = delete;
  FailureDialogMonitor(FailureDialogMonitor&& other) noexcept;
  FailureDialogMonitor& operator=(FailureDialogMonitor&& other) noexcept;

  static FailureDialogMonitor Start(const Environment& environment,
                                    std::string_view initial_message);

  bool active() const { return socket_ >= 0; }
  void SetMessage(std::string_view message);
  // Adds a button to the failure dialog that opens this folder.
  void SetLogFolder(const std::filesystem::path& folder);
  void MarkSuccessful();

 private:
  FailureDialogMonitor(int socket, int helper_pid);
  void Send(char kind, std::string_view payload);
  void Finish(char disposition);

  int socket_ = -1;
  int helper_pid_ = -1;
};

}  // namespace runtime
}  // namespace nightcap

#endif  // NIGHTCAP_RUNTIME_FAILURE_DIALOG_H_
