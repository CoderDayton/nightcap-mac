// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <span>

#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_dir.h"
#include "nightcap/instance/instance_lock.h"

namespace nightcap::run {

// Held by the Studio that answers for the others: the first, then a copy once that one closes.
std::filesystem::path studio_front_path(const instance::InstanceDir& dir);
instance::ChannelOptions studio_channel_options();

// So Studio counts as open until its last copy closes.
void share_studio_lock(const instance::InstanceLock& lock);
// The lock this copy was started with. It stays open until the process ends, and goes on to copies of its own.
void keep_studio_lock(const instance::InstanceDir& dir);

// Test servers and clients close with the test, so they never answer for Studio.
bool runs_a_test(std::span<char* const> arguments);
// Answers for Studio once the one before this copy has closed: its window to the front, places and sign-ins to open.
void answer_when_first_closes(const instance::InstanceDir& dir);

}
