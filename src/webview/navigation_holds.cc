// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "navigation_holds.h"

#include <algorithm>
#include <string>

namespace nightcap::webview {

bool asks_host(const AskInput& input) {
    if (!input.host_decides || input.access != PageAccess::kPrivileged || input.terminating || input.redirect)
        return false;
    std::string host(input.host);
    std::transform(host.begin(), host.end(), host.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    if (host == "arkoselabs.roblox.com") return false;
    if (input.client_message) return true;
    switch (input.type) {
    case NavigationType::kLinkClicked:
    case NavigationType::kFormSubmitted: return true;
    case NavigationType::kOther: return input.user_gesture;
    case NavigationType::kBackForward:
    case NavigationType::kReload:
    case NavigationType::kFormResubmitted: return false;
    }
    return false;
}

std::uint8_t navigation_button(unsigned button) { return button > 9 ? 0 : static_cast<std::uint8_t>(button); }

std::optional<std::uint32_t> NavigationHolds::hold(Clock::time_point now) {
    if (held_.size() >= kMaxHeld) return std::nullopt;
    do ++last_id_;
    while (last_id_ == 0 || held_.contains(last_id_) ||
           std::find(expired_.begin(), expired_.end(), last_id_) != expired_.end());
    held_.emplace(last_id_, now + kAnswerTimeout);
    return last_id_;
}

void NavigationHolds::release(std::uint32_t id) { held_.erase(id); }

NavigationHolds::Answer NavigationHolds::answer(const Decision& decision) {
    if (held_.erase(decision.id) != 0) return {Outcome::kAnswered, decision.id, decision.allow};
    const auto late = std::find(expired_.begin(), expired_.end(), decision.id);
    if (late != expired_.end()) {
        expired_.erase(late);
        return {Outcome::kLate, decision.id, decision.allow};
    }
    return {Outcome::kUnknown, decision.id, decision.allow};
}

std::vector<std::uint32_t> NavigationHolds::expire(Clock::time_point now) {
    std::vector<std::uint32_t> ids;
    for (auto it = held_.begin(); it != held_.end();) {
        if (it->second > now) {
            ++it;
            continue;
        }
        ids.push_back(it->first);
        expired_.push_back(it->first);
        if (expired_.size() > kMaxExpired) expired_.pop_front();
        it = held_.erase(it);
    }
    return ids;
}

std::vector<std::uint32_t> NavigationHolds::cancel_all() {
    std::vector<std::uint32_t> ids;
    for (const auto& [id, deadline] : held_) ids.push_back(id);
    held_.clear();
    return ids;
}

std::optional<NavigationHolds::Clock::time_point> NavigationHolds::next_deadline() const {
    if (held_.empty()) return std::nullopt;
    return std::min_element(held_.begin(), held_.end(),
                            [](const auto& a, const auto& b) { return a.second < b.second; })
        ->second;
}

}
