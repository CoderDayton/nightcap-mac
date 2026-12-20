// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "nightcap/webview/protocol.h"
#include "nightcap/webview/roblox_url.h"

namespace nightcap::webview {

struct AskInput {
    bool host_decides = false;
    PageAccess access = PageAccess::kBlocked;
    std::string_view host;
    bool terminating = false;
    NavigationType type = NavigationType::kOther;
    bool user_gesture = false;
    bool redirect = false;
    // Its query starts with msg0=: Studio's page sends its client messages as these frame loads.
    bool client_message = false;
};

bool asks_host(const AskInput& input);
std::uint8_t navigation_button(unsigned button);

class NavigationHolds {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t kMaxHeld = 16;
    static constexpr std::size_t kMaxExpired = 16;
    static constexpr Clock::duration kAnswerTimeout = std::chrono::seconds(5);

    enum class Outcome { kAnswered, kLate, kUnknown };
    struct Answer {
        Outcome outcome = Outcome::kUnknown;
        std::uint32_t id = 0;
        bool allow = false;
        friend bool operator==(const Answer&, const Answer&) = default;
    };

    std::optional<std::uint32_t> hold(Clock::time_point now);
    void release(std::uint32_t id);
    Answer answer(const Decision& decision);
    std::vector<std::uint32_t> expire(Clock::time_point now);
    std::vector<std::uint32_t> cancel_all();
    std::optional<Clock::time_point> next_deadline() const;
    std::size_t held() const { return held_.size(); }
    void set_next_id_for_test(std::uint32_t last) { last_id_ = last; }

private:
    std::map<std::uint32_t, Clock::time_point> held_;
    std::deque<std::uint32_t> expired_;
    std::uint32_t last_id_ = 0;
};

}
