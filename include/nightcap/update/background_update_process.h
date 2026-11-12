// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_UPDATE_BACKGROUND_UPDATE_PROCESS_H_
#define NIGHTCAP_UPDATE_BACKGROUND_UPDATE_PROCESS_H_

#include <sys/types.h>

namespace nightcap::update {

// For the download-only updater that runs while Roblox plays: drops to the
// lowest CPU priority (and so the lowest disk priority), and when `parent` is
// set, ends with SIGTERM once that process exits. False when `parent` is
// already gone.
bool EnterBackgroundUpdateMode(pid_t parent);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_BACKGROUND_UPDATE_PROCESS_H_
