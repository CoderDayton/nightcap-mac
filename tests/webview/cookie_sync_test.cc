// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cookie_sync.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace nightcap::webview {
namespace {

using Kind = CookieAction::Kind;
using Actions = CookieSync::Actions;

const Cookie kTheme{"RBXThemeOverride", "dark", ".roblox.com", "/", false, -1};
const std::string kStartUrl = "https://www.roblox.com/login";
const std::string kLaterUrl = "https://www.roblox.com/home";

Start start_with(SignIn mode, std::string value = {}, std::size_t cookies = 2) {
    return {kStartUrl, mode, std::move(value), std::vector<Cookie>(cookies, kTheme), true};
}

std::vector<const CookieAction*> of_kind(const Actions& actions, Kind kind) {
    std::vector<const CookieAction*> out;
    for (const CookieAction& action : actions) {
        if (action.kind == kind) out.push_back(&action);
    }
    return out;
}

void add(Actions& all, Actions more) { all.insert(all.end(), more.begin(), more.end()); }

StoredCookie sign_in(std::string value, std::string domain = ".roblox.com", bool persistent = false) {
    return {".ROBLOSECURITY", std::move(value), std::move(domain), "/", true, true, persistent};
}

TEST(CookieSyncTest, FirstLoadIsOneShotInEveryInterleaving) {
    enum Step { kStart, kPage, kSignInDone, kLoadUrl };
    std::vector<Step> steps = {kStart, kPage, kPage, kSignInDone, kLoadUrl};
    std::sort(steps.begin(), steps.end());
    int orders = 0;
    do {
        CookieSync sync;
        Actions all;
        std::uint64_t ticket = 0;
        bool started = false, load_url_seen = false;
        std::size_t pages_done = 0;
        bool sign_in_done = false;
        std::optional<std::string> first_target;
        bool valid = true;
        for (Step step : steps) {
            Actions out;
            switch (step) {
            case kStart:
                out = sync.start(start_with(SignIn::kSet, "TOKEN"));
                ticket = of_kind(out, Kind::kAddSignIn).at(0)->ticket;
                started = true;
                break;
            case kPage:
                valid = valid && started;
                out = sync.page_cookie_done();
                ++pages_done;
                break;
            case kSignInDone:
                valid = valid && started;
                out = sync.sign_in_done(ticket, true);
                sign_in_done = true;
                break;
            case kLoadUrl:
                out = sync.load_url(kLaterUrl);
                load_url_seen = true;
                break;
            }
            if (!valid) break;
            for (const CookieAction* load : of_kind(out, Kind::kLoad)) {
                if (!first_target) {
                    EXPECT_TRUE(started && pages_done == 2 && sign_in_done)
                        << "loaded before the cookies were in place";
                    first_target = load->text;
                    EXPECT_EQ(load->text, load_url_seen ? kLaterUrl : kStartUrl);
                }
            }
            add(all, std::move(out));
        }
        if (!valid) continue;
        ++orders;
        const auto loads = of_kind(all, Kind::kLoad);
        ASSERT_FALSE(loads.empty());
        EXPECT_EQ(loads.back()->text, kLaterUrl) << "the newest request is the page shown";
        EXPECT_EQ(
            std::count_if(loads.begin(), loads.end(), [](const CookieAction* a) { return a->text == kStartUrl; }) +
                std::count_if(loads.begin(), loads.end(), [](const CookieAction* a) { return a->text == kLaterUrl; }),
            static_cast<long>(loads.size()));
        EXPECT_LE(loads.size(), 2u);
        EXPECT_TRUE(sync.loaded());
        add(all, sync.page_cookie_done());
        add(all, sync.sign_in(SignIn::kRetain, ""));
        EXPECT_EQ(of_kind(all, Kind::kLoad).size(), loads.size()) << "later cookie changes never reload the first URL";
    } while (std::next_permutation(steps.begin(), steps.end()));
    EXPECT_EQ(orders, 15) << "every order with the start before its completions";
}

TEST(CookieSyncTest, RetainWithoutCookiesLoadsAtStart) {
    CookieSync sync;
    const Actions out = sync.start(start_with(SignIn::kRetain, "", 0));
    ASSERT_EQ(of_kind(out, Kind::kLoad).size(), 1u);
    EXPECT_EQ(of_kind(out, Kind::kLoad)[0]->text, kStartUrl);
}

TEST(CookieSyncTest, MessagesBeforeStartAreAppliedAtStart) {
    CookieSync sync;
    EXPECT_TRUE(sync.load_url(kLaterUrl).empty());
    EXPECT_TRUE(sync.page_cookie(kTheme, false).empty());
    EXPECT_TRUE(sync.sign_in(SignIn::kClear, "").empty());
    const Actions out = sync.start(start_with(SignIn::kSet, "TOKEN", 1));
    EXPECT_TRUE(of_kind(out, Kind::kAddSignIn).empty()) << "the host's newer sign-in message wins";
    EXPECT_EQ(of_kind(out, Kind::kDeleteSignIn).size(), 1u);
    EXPECT_EQ(of_kind(out, Kind::kAddPageCookie).size(), 1u);
    EXPECT_EQ(of_kind(out, Kind::kDeletePageCookie).size(), 1u);
    EXPECT_TRUE(of_kind(out, Kind::kLoad).empty());
}

TEST(CookieSyncTest, ClearDeletesEverySignInDomainTheCaptureAccepts) {
    CookieSync sync;
    const Actions out = sync.start(start_with(SignIn::kClear, "", 0));
    const auto deletes = of_kind(out, Kind::kDeleteSignIn);
    ASSERT_EQ(deletes.size(), 1u) << "one enumerate-and-delete pass";
    EXPECT_TRUE(of_kind(out, Kind::kLoad).empty());
    const std::vector<StoredCookie> stored = {
        sign_in("A", ".roblox.com"),
        sign_in("B", "roblox.com"),
        sign_in("C", "www.roblox.com"),
        sign_in("D", "web.roblox.com"),
        sign_in("E", ".www.roblox.com"),
        {"RBXThemeOverride", "dark", ".roblox.com", "/"},
        {".ROBLOSECURITY", "F", ".roblox.com", "/x"}};
    std::vector<std::string> cleared;
    for (const StoredCookie& cookie : sign_ins_to_clear(stored)) cleared.push_back(cookie.value);
    EXPECT_EQ(cleared, (std::vector<std::string>{"A", "B", "C"}));
    const Actions done = sync.sign_in_done(deletes[0]->ticket, true);
    EXPECT_EQ(of_kind(done, Kind::kLoad).size(), 1u);
    EXPECT_EQ(of_kind(done, Kind::kQuery).size(), 1u) << "the result is checked";
}

TEST(CookieSyncTest, AFailedSignInStopsWithoutLoading) {
    CookieSync sync;
    const Actions out = sync.start(start_with(SignIn::kSet, "TOKEN", 0));
    const Actions done = sync.sign_in_done(of_kind(out, Kind::kAddSignIn)[0]->ticket, false);
    ASSERT_EQ(of_kind(done, Kind::kFail).size(), 1u);
    EXPECT_EQ(of_kind(done, Kind::kFail)[0]->text, "cookie installation failed");
    EXPECT_TRUE(of_kind(sync.load_url(kLaterUrl), Kind::kLoad).empty());
}

TEST(CookieSyncTest, ANewerSignInSupersedesOneInFlight) {
    CookieSync sync;
    const Actions out = sync.start(start_with(SignIn::kSet, "OLD", 0));
    const std::uint64_t old_ticket = of_kind(out, Kind::kAddSignIn)[0]->ticket;
    EXPECT_TRUE(sync.sign_in(SignIn::kSet, "NEW").empty()) << "waits for the one in flight";
    const Actions next = sync.sign_in_done(old_ticket, false);
    EXPECT_TRUE(of_kind(next, Kind::kFail).empty()) << "a superseded failure is ignored";
    ASSERT_EQ(of_kind(next, Kind::kAddSignIn).size(), 1u);
    EXPECT_EQ(of_kind(next, Kind::kAddSignIn)[0]->cookie.value, "NEW");
    EXPECT_TRUE(of_kind(next, Kind::kLoad).empty());
    EXPECT_EQ(of_kind(sync.sign_in_done(of_kind(next, Kind::kAddSignIn)[0]->ticket, true), Kind::kLoad).size(), 1u);
}

class StartedSync : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(of_kind(sync_.start(start_with(SignIn::kRetain, "", 0)), Kind::kLoad).size(), 1u);
    }

    std::uint64_t query() {
        const Actions out = sync_.cookies_changed();
        const auto queries = of_kind(out, Kind::kQuery);
        EXPECT_EQ(queries.size(), 1u);
        return queries.empty() ? 0 : queries[0]->ticket;
    }
    Actions answer(std::uint64_t ticket, std::vector<StoredCookie> cookies) {
        return sync_.query_done(ticket, cookies);
    }

    CookieSync sync_;
};

TEST_F(StartedSync, CookieChangesAreCoalescedIntoOneQueryInFlightPlusOne) {
    const std::uint64_t ticket = query();
    for (int i = 0; i < 64; ++i) EXPECT_TRUE(of_kind(sync_.cookies_changed(), Kind::kQuery).empty());
    const Actions done = answer(ticket, {});
    ASSERT_EQ(of_kind(done, Kind::kQuery).size(), 1u) << "one re-query for the changes seen meanwhile";
    EXPECT_TRUE(of_kind(answer(of_kind(done, Kind::kQuery)[0]->ticket, {}), Kind::kQuery).empty()) << "then idle";
    EXPECT_TRUE(answer(ticket, {}).empty()) << "a stale completion is ignored";
}

TEST_F(StartedSync, CapturesTheSignInOnceAndReportsSignOutOnce) {
    Actions out = answer(query(), {sign_in("A", "www.roblox.com", true)});
    ASSERT_EQ(of_kind(out, Kind::kReportSignIn).size(), 1u);
    EXPECT_EQ(of_kind(out, Kind::kReportSignIn)[0]->text, "A");
    ASSERT_EQ(of_kind(out, Kind::kRepinSignIn).size(), 1u) << "a persistent sign-in becomes a session cookie";
    EXPECT_EQ(of_kind(out, Kind::kRepinSignIn)[0]->cookie.domain, "www.roblox.com");
    EXPECT_TRUE(of_kind(answer(query(), {sign_in("A")}), Kind::kReportSignIn).empty()) << "duplicate suppressed";
    out = answer(query(), {sign_in("B")});
    EXPECT_EQ(of_kind(out, Kind::kReportSignIn).at(0)->text, "B");
    EXPECT_EQ(of_kind(answer(query(), {}), Kind::kReportSignedOut).size(), 1u);
    EXPECT_TRUE(of_kind(answer(query(), {}), Kind::kReportSignedOut).empty()) << "reported once";
}

TEST_F(StartedSync, AfterAHostClearTheAbsentSignInIsReportedOnce) {
    EXPECT_EQ(of_kind(answer(query(), {sign_in("A")}), Kind::kReportSignIn).size(), 1u);
    const Actions clear = sync_.sign_in(SignIn::kClear, "");
    const Actions done = sync_.sign_in_done(of_kind(clear, Kind::kDeleteSignIn).at(0)->ticket, true);
    ASSERT_EQ(of_kind(done, Kind::kQuery).size(), 1u);
    EXPECT_EQ(of_kind(answer(of_kind(done, Kind::kQuery)[0]->ticket, {}), Kind::kReportSignedOut).size(), 1u);
    EXPECT_TRUE(of_kind(answer(query(), {}), Kind::kReportSignedOut).empty());
}

TEST_F(StartedSync, OnlyQualifyingCookiesAreCaptured) {
    std::vector<StoredCookie> rejected = {
        sign_in("A", "evil.com"), sign_in("A", ".www.roblox.com"), sign_in("bad;value"), sign_in("")};
    StoredCookie insecure = sign_in("A");
    insecure.secure = false;
    StoredCookie script = sign_in("A");
    script.http_only = false;
    StoredCookie path = sign_in("A");
    path.path = "/x";
    rejected.insert(rejected.end(), {insecure, script, path});
    for (const StoredCookie& cookie : rejected) {
        EXPECT_TRUE(of_kind(answer(query(), {cookie}), Kind::kReportSignIn).empty())
            << cookie.domain << " " << cookie.value;
    }
    for (const char* domain : {".roblox.com", "roblox.com", "www.roblox.com"}) {
        CookieSync fresh;
        fresh.start(start_with(SignIn::kRetain, "", 0));
        const Actions q = fresh.cookies_changed();
        EXPECT_EQ(
            of_kind(fresh.query_done(of_kind(q, Kind::kQuery)[0]->ticket, {sign_in("A", domain)}), Kind::kReportSignIn)
                .size(),
            1u);
    }
}

TEST_F(StartedSync, EveryHostSignInMessageResetsTheDuplicateMemory) {
    EXPECT_EQ(of_kind(answer(query(), {sign_in("A")}), Kind::kReportSignIn).size(), 1u);
    const Actions retained = sync_.sign_in(SignIn::kRetain, "");
    EXPECT_TRUE(of_kind(retained, Kind::kLoad).empty());
    EXPECT_EQ(of_kind(answer(query(), {sign_in("A")}), Kind::kReportSignIn).size(), 1u)
        << "reported again after the reset";
}

TEST_F(StartedSync, AQueryOverlappingASignInChangeIsDiscardedAndRepeated) {
    const std::uint64_t ticket = query();
    const Actions set = sync_.sign_in(SignIn::kSet, "NEW");
    const std::uint64_t sign_in_ticket = of_kind(set, Kind::kAddSignIn).at(0)->ticket;
    EXPECT_TRUE(of_kind(answer(ticket, {sign_in("OLD")}), Kind::kReportSignIn).empty()) << "seen before the change";
    const Actions done = sync_.sign_in_done(sign_in_ticket, true);
    ASSERT_EQ(of_kind(done, Kind::kQuery).size(), 1u);
    EXPECT_EQ(
        of_kind(answer(of_kind(done, Kind::kQuery)[0]->ticket, {sign_in("NEW")}), Kind::kReportSignIn).at(0)->text,
        "NEW");
}

TEST_F(StartedSync, PageCookieOperationsAreBounded) {
    for (std::size_t i = 0; i < kMaxPageCookieOps; ++i)
        EXPECT_EQ(of_kind(sync_.page_cookie(kTheme, true), Kind::kAddPageCookie).size(), 1u);
    const Actions refused = sync_.page_cookie(kTheme, true);
    ASSERT_EQ(of_kind(refused, Kind::kLog).size(), 1u);
    EXPECT_EQ(of_kind(refused, Kind::kLog)[0]->text, "[webview] rejected page cookie control");
    sync_.page_cookie_done();
    EXPECT_EQ(of_kind(sync_.page_cookie(kTheme, false), Kind::kDeletePageCookie).size(), 1u);
}

TEST(CookieSyncWipeTest, WipeZeroesAndEmpties) {
    std::string secret = "TOKEN";
    wipe(secret);
    EXPECT_TRUE(secret.empty());
}

}
}
