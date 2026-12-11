// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// EVFILT_MACHPORT: a message arriving at a watched receive right or port set writes its eventfd.

#include <memory>

#include "mach.h"

namespace nightcap::darwin::ipc {

// Drop the handle before closing the eventfd. Null when the name can't be
// watched, with error set as xnu's filt_machportattach sets it: ENOENT for
// no right, ENOTSUP for a right that can't be received on.
std::shared_ptr<void> watch(mach::Name name, int eventfd, int& error);

// The watched right was destroyed or moved out of this space.
bool vanished(const std::shared_ptr<void>& watch);

// The port with a message queued (name itself, or a set's member), else 0.
mach::Name ready(mach::Name name);

namespace link {
// Applies what the hub already sent this child process. Call before a check
// that doesn't wait, without holding the space lock: on xnu a message is queued
// by the time its sender's mach_msg returns.
void catch_up();
}

}  // namespace nightcap::darwin::ipc
