// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <spawn.h>
#include <sys/types.h>

#include <chrono>
#include <optional>

#include "nightcap/base/result.h"
#include "nightcap/base/scoped_file_descriptor.h"

namespace nightcap::diagnostics {

Result<ScopedFileDescriptor> SpareCopy(int fd);

class SpawnActions {
 public:
  SpawnActions();
  SpawnActions(const SpawnActions&) = delete;
  SpawnActions& operator=(const SpawnActions&) = delete;
  ~SpawnActions();

  bool Dup2(int from, int to);
  bool OpenNull(int to, int flags);
  bool CloseFrom(int fd);
  const posix_spawn_file_actions_t* get() const { return &actions_; }

 private:
  posix_spawn_file_actions_t actions_{};
  bool ready_ = false;
};

class DefaultSignals {
 public:
  DefaultSignals();
  DefaultSignals(const DefaultSignals&) = delete;
  DefaultSignals& operator=(const DefaultSignals&) = delete;
  ~DefaultSignals();

  const posix_spawnattr_t* get() const { return ready_ ? &attributes_ : nullptr; }

 private:
  posix_spawnattr_t attributes_{};
  bool ready_ = false;
};

std::optional<int> WaitWithin(pid_t pid, std::chrono::milliseconds grace);

int Reap(pid_t pid, std::chrono::milliseconds grace);

}
