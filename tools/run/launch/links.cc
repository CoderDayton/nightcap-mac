// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/links.h"

#include <atomic>
#include <utility>

namespace nightcap::run {
namespace {

std::atomic<std::weak_ptr<instance::Channel>> g_channel;
std::vector<std::string> g_unbrokered_links;

}

void take_links_from(const std::shared_ptr<instance::Channel>& channel) { g_channel = channel; }

void queue_launch_link(std::string link) { g_unbrokered_links.push_back(std::move(link)); }

std::vector<std::string> take_launch_links() {
    std::vector<std::string> links = std::exchange(g_unbrokered_links, {});
    if (const std::shared_ptr<instance::Channel> channel = g_channel.load().lock()) {
        for (std::string& queued : channel->take_links()) links.push_back(std::move(queued));
    }
    return links;
}

}
