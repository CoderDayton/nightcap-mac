// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/instance/channel.h"
#include "nightcap/session/join_log.h"

namespace nightcap::run {

// Where later launches hand their links. Not kept alive here.
void take_links_from(const std::shared_ptr<instance::Channel>& channel);
// This launch's own link, when it has no channel to carry it.
void queue_launch_link(std::string link);
std::vector<std::string> take_launch_links();

// When each link was opened, to time the join that follows.
session::JoinLog& join_log();
void note_opened_link(std::string_view origin);

}
