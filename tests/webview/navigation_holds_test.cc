// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "navigation_holds.h"

#include <gtest/gtest.h>

#include <random>
#include <set>

namespace nightcap::webview {
namespace {

using Holds = NavigationHolds;
using Outcome = Holds::Outcome;
const Holds::Clock::time_point kT0{};

TEST(NavigationHoldsTest, AsksTheHostOnlyAboutNavigationsThePersonStarted) {
    AskInput ask{true, PageAccess::kPrivileged, "www.roblox.com", false, NavigationType::kLinkClicked, false, false};
    EXPECT_TRUE(asks_host(ask));
    for (NavigationType type :
         {NavigationType::kBackForward, NavigationType::kReload, NavigationType::kFormResubmitted}) {
        AskInput no = ask;
        no.type = type;
        EXPECT_FALSE(asks_host(no));
    }
    AskInput form = ask;
    form.type = NavigationType::kFormSubmitted;
    EXPECT_TRUE(asks_host(form));
    AskInput other = ask;
    other.type = NavigationType::kOther;
    EXPECT_FALSE(asks_host(other));
    other.user_gesture = true;
    EXPECT_TRUE(asks_host(other));
    other.user_gesture = false;
    other.client_message = true;
    EXPECT_TRUE(asks_host(other)) << "Studio's page messages are frame loads with no gesture";
    for (auto change : std::initializer_list<void (*)(AskInput&)>{
             [](AskInput& a) { a.host_decides = false; }, [](AskInput& a) { a.access = PageAccess::kAllowed; },
             [](AskInput& a) { a.access = PageAccess::kBlocked; }, [](AskInput& a) { a.terminating = true; },
             [](AskInput& a) { a.redirect = true; }, [](AskInput& a) { a.host = "arkoselabs.roblox.com"; },
             [](AskInput& a) { a.host = "ArkoseLabs.Roblox.com"; }}) {
        AskInput no = ask;
        change(no);
        EXPECT_FALSE(asks_host(no));
    }
    EXPECT_EQ(navigation_button(3), 3);
    EXPECT_EQ(navigation_button(10), 0);
}

TEST(NavigationHoldsTest, CapsAtSixteenAndSkipsZeroAndLiveIds) {
    Holds holds;
    std::set<std::uint32_t> ids;
    for (std::size_t i = 0; i < Holds::kMaxHeld; ++i) ids.insert(holds.hold(kT0).value());
    EXPECT_EQ(ids.size(), Holds::kMaxHeld);
    EXPECT_FALSE(holds.hold(kT0)) << "a 17th navigation is not held";
    EXPECT_FALSE(ids.contains(0));
    EXPECT_EQ(holds.answer({5, true}), (Holds::Answer{Outcome::kAnswered, 5, true}));
    holds.set_next_id_for_test(0);
    EXPECT_EQ(holds.hold(kT0).value(), 5u) << "1-4 and 6-16 are still held";
}

TEST(NavigationHoldsTest, WrapsAroundAfterTheLargestId) {
    Holds holds;
    holds.set_next_id_for_test(0xFFFFFFFEu);
    EXPECT_EQ(holds.hold(kT0).value(), 0xFFFFFFFFu);
    EXPECT_EQ(holds.hold(kT0).value(), 1u);
    holds.set_next_id_for_test(0xFFFFFFFEu);
    EXPECT_EQ(holds.hold(kT0).value(), 2u) << "skips the live ids 0xFFFFFFFF and 1, and zero";
}

TEST(NavigationHoldsTest, TimesOutWithAFakeClockAndRemembersLateIds) {
    Holds holds;
    const std::uint32_t first = holds.hold(kT0).value();
    const std::uint32_t second = holds.hold(kT0 + std::chrono::seconds(2)).value();
    EXPECT_EQ(holds.next_deadline(), kT0 + Holds::kAnswerTimeout);
    EXPECT_TRUE(holds.expire(kT0 + Holds::kAnswerTimeout - std::chrono::nanoseconds(1)).empty());
    EXPECT_EQ(holds.expire(kT0 + Holds::kAnswerTimeout), std::vector<std::uint32_t>{first});
    EXPECT_EQ(holds.next_deadline(), kT0 + std::chrono::seconds(2) + Holds::kAnswerTimeout);
    EXPECT_EQ(holds.answer({first, false}).outcome, Outcome::kLate);
    EXPECT_EQ(holds.answer({first, false}).outcome, Outcome::kUnknown) << "a late answer is reported once";
    EXPECT_EQ(holds.answer({second, true}).outcome, Outcome::kAnswered);
    EXPECT_EQ(holds.answer({second, true}).outcome, Outcome::kUnknown) << "a duplicate answer";
    EXPECT_EQ(holds.answer({999, true}).outcome, Outcome::kUnknown);
    EXPECT_FALSE(holds.next_deadline());
}

TEST(NavigationHoldsTest, ExpiredMemoryKeepsTheLastSixteenAndIdsAreNotReused) {
    Holds holds;
    std::vector<std::uint32_t> expired;
    for (int i = 0; i < 20; ++i) {
        holds.hold(kT0);
        for (std::uint32_t id : holds.expire(kT0 + Holds::kAnswerTimeout)) expired.push_back(id);
    }
    EXPECT_EQ(holds.answer({expired[3], true}).outcome, Outcome::kUnknown) << "dropped from the memory";
    EXPECT_EQ(holds.answer({expired[4], true}).outcome, Outcome::kLate);
    holds.set_next_id_for_test(expired[5] - 1);
    EXPECT_NE(holds.hold(kT0).value(), expired[5]) << "an id that may still be answered late is not handed out";
}

TEST(NavigationHoldsTest, CancelAllOnCloseAndRelease) {
    Holds holds;
    const std::uint32_t a = holds.hold(kT0).value();
    const std::uint32_t b = holds.hold(kT0).value();
    holds.release(a);
    EXPECT_EQ(holds.cancel_all(), std::vector<std::uint32_t>{b});
    EXPECT_EQ(holds.held(), 0u);
    EXPECT_EQ(holds.answer({b, true}).outcome, Outcome::kUnknown);
}

TEST(NavigationHoldsPropertyTest, LiveIdsAreUniqueNonZeroAndEverySettlementHappensOnce) {
    std::mt19937 random(5);
    Holds holds;
    holds.set_next_id_for_test(0xFFFFFFF0u);
    std::set<std::uint32_t> live;
    auto now = kT0;
    for (int step = 0; step < 20000; ++step) {
        switch (random() % 4) {
        case 0:
            if (const auto id = holds.hold(now)) {
                ASSERT_NE(*id, 0u);
                ASSERT_TRUE(live.insert(*id).second);
            } else {
                ASSERT_EQ(live.size(), Holds::kMaxHeld);
            }
            break;
        case 1:
            if (!live.empty()) {
                const std::uint32_t id = *std::next(live.begin(), static_cast<long>(random() % live.size()));
                ASSERT_EQ(holds.answer({id, true}).outcome, Outcome::kAnswered);
                live.erase(id);
            }
            break;
        case 2:
            now += std::chrono::milliseconds(random() % 3000);
            for (std::uint32_t id : holds.expire(now)) ASSERT_EQ(live.erase(id), 1u);
            break;
        default:
            ASSERT_NE(holds.answer({static_cast<std::uint32_t>(random()), true}).outcome, Outcome::kAnswered);
            break;
        }
        ASSERT_EQ(holds.held(), live.size());
    }
}

}
}
