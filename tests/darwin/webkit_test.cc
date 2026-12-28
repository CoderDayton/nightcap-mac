// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/eventfd.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <thread>

#include "darwin/appkit/ak.h"
#include "nightcap/darwin/foundation.h"
#include "darwin/foundation/fnd.h"
#include "darwin/objc/objc_runtime.h"
#include "darwin/webkit/webkit.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

using fnd::cmsg;
using fnd::msg;
using objc::Id;
using objc::Sel;

// What the browser window was told, and what it has to report.
using webview::Control;
using webview::ControlOp;
using webview::Event;
using webview::EventKind;
using webview::SignIn;

struct Browser {
    std::vector<std::string> loads, scripts, cookies, page_cookies, history, decisions, window;
    std::vector<bool> host_decides;
    std::vector<webview::Start> starts;
    std::vector<Event> events;
    bool running = true, refuse = false, refuse_loads = false;
    int opened = 0, drains = 0, wake_fd = -1;
    UniqueFd display;
};

std::string cookie_text(const webview::Cookie& c, bool set) {
    return set ? "+" + c.name + "=" + c.value + "@" + c.domain + c.path : "-" + c.name + "@" + c.domain + c.path;
}

class FakePage final : public webkit::Page {
public:
    explicit FakePage(std::shared_ptr<Browser> browser) : browser_(std::move(browser)) {}
    bool running() const override { return browser_->running; }
    int wake_fd() const override { return browser_->wake_fd; }
    bool send(const Control& control) override {
        Browser& b = *browser_;
        switch (control.op) {
        case ControlOp::kLoadUrl:
            if (b.refuse_loads) return false;
            b.loads.push_back(control.text);
            break;
        case ControlOp::kEvaluateJavaScript: b.scripts.push_back(control.text); break;
        case ControlOp::kClose: b.running = false; break;
        case ControlOp::kSignInSet: b.cookies.push_back(control.text); break;
        case ControlOp::kSignInRetain: b.cookies.push_back("<retained>"); break;
        case ControlOp::kSignInClear: b.cookies.push_back("<cleared>"); break;
        case ControlOp::kGoBack: b.history.push_back("back"); break;
        case ControlOp::kGoForward: b.history.push_back("forward"); break;
        case ControlOp::kSetCookie: b.page_cookies.push_back(cookie_text(control.cookie, true)); break;
        case ControlOp::kDeleteCookie: b.page_cookies.push_back(cookie_text(control.cookie, false)); break;
        case ControlOp::kDecideNavigation:
            b.decisions.push_back(std::to_string(control.decision.id) + (control.decision.allow ? ":1" : ":0"));
            break;
        case ControlOp::kSetNavigationPolicy: b.host_decides.push_back(control.flag); break;
        case ControlOp::kShowWindow: b.window.push_back(control.flag ? "show" : "hide"); break;
        case ControlOp::kStopLoading: b.window.push_back("stop"); break;
        case ControlOp::kSetParent: b.window.push_back("parent " + control.parent.handle); break;
        }
        return true;
    }
    std::vector<Event> drain() override {
        browser_->drains++;
        if (browser_->wake_fd >= 0) {
            std::uint64_t count = 0;
            (void)!::read(browser_->wake_fd, &count, sizeof count);
        }
        return std::exchange(browser_->events, {});
    }
    void close() override { browser_->running = false; }

private:
    std::shared_ptr<Browser> browser_;
};

struct Policy {
    long answer = 1;
    int answers = 1;
    bool keep = false;
    std::string url;
    long type = -2, button = -1;
    unsigned long modifiers = 0;
    int main_frame = -1;
    void* kept = nullptr;
} g_policy;

void answer_policy(const void* handler, long policy) {
    struct Header {
        void* isa;
        int flags, reserved;
        void* invoke;
    } header;
    std::memcpy(&header, handler, sizeof header);
    void (*invoke)(const void*, long) = nullptr;
    std::memcpy(&invoke, &header.invoke, sizeof invoke);
    invoke(handler, policy);
}

void on_policy(Id, Sel, Id, Id action, const void* handler) {
    g_policy.url = fnd::utf8_of(msg(msg(msg(action, "request"), "URL"), "absoluteString"));
    g_policy.type = msg<long>(action, "navigationType");
    g_policy.button = msg<long>(action, "buttonNumber");
    g_policy.modifiers = msg<unsigned long>(action, "modifierFlags");
    Id target = msg(action, "targetFrame");
    g_policy.main_frame = target != nullptr ? msg<signed char>(target, "isMainFrame") : -1;
    if (g_policy.keep) {
        g_policy.kept = block_copy(handler);
        return;
    }
    for (int i = 0; i < g_policy.answers; ++i) answer_policy(handler, g_policy.answer);
}

struct Seen {
    int finished = 0, committed = 0, failed = 0, failed_committed = 0, closed = 0, cookies = -1, observed = 0,
        terminated = 0;
    bool back_at_finish = false, main_frame = false;
    std::string command, cookie_value, origin;
} g_seen;
std::vector<std::string> g_browsed;

void on_finish(Id, Sel, Id view, Id) {
    g_seen.finished++;
    g_seen.back_at_finish = msg<signed char>(view, "canGoBack") != 0;
}
void on_commit(Id, Sel, Id, Id) { g_seen.committed++; }
void on_fail(Id, Sel, Id, Id, Id error) { g_seen.failed += error != nullptr; }
void on_fail_committed(Id, Sel, Id, Id, Id error) { g_seen.failed_committed += error != nullptr; }
void on_observe(Id, Sel, Id key, Id, Id, void*) { g_seen.observed += fnd::utf8_of(key) == "canGoBack"; }
void on_close(Id, Sel, Id) { g_seen.closed++; }
void on_terminated(Id, Sel, Id) { g_seen.terminated++; }
void on_message(Id, Sel, Id, Id message) {
    if (fnd::utf8_of(msg(message, "name")) == "RobloxAdPlayer") {
        Id frame = msg(message, "frameInfo");
        Id origin = frame != nullptr ? msg(frame, "securityOrigin") : nullptr;
        g_seen.command = fnd::utf8_of(msg(message, "body"));
        if (origin != nullptr) {
            g_seen.origin = fnd::utf8_of(msg(origin, "protocol")) + "://" + fnd::utf8_of(msg(origin, "host")) + ":" +
                            std::to_string(msg<std::int64_t>(origin, "port"));
            g_seen.main_frame = msg<signed char>(frame, "isMainFrame") != 0;
        }
        return;
    }
    Id command = msg(msg(message, "body"), "objectForKey:", fnd::string_utf8("command"));
    g_seen.command = command != nullptr ? fnd::utf8_of(command) : "<none>";
}

struct Block {
    void* isa = nullptr;
    int flags = 1 << 28, reserved = 0;
    void* invoke = nullptr;
    void* descriptor = nullptr;
};
void on_cookies(Block*, Id cookies) {
    g_seen.cookies = static_cast<int>(msg<std::uint64_t>(cookies, "count"));
    for (std::uint64_t i = 0; i < msg<std::uint64_t>(cookies, "count"); ++i) {
        Id cookie = msg(cookies, "objectAtIndex:", i);
        if (fnd::utf8_of(msg(cookie, "name")) == ".ROBLOSECURITY")
            g_seen.cookie_value = fnd::utf8_of(msg(cookie, "value"));
    }
}

class DarwinWebKit : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        ensure_foundation_defined();
        static const objc::Class delegate =
            fnd::Builder("NightcapTestWebDelegate", &objc::g_nsobject_class)
                .method("webView:didFinishNavigation:", on_finish)
                .method("webView:didCommitNavigation:", on_commit)
                .method("webView:didFailProvisionalNavigation:withError:", on_fail)
                .method("webView:didFailNavigation:withError:", on_fail_committed)
                .method("observeValueForKeyPath:ofObject:change:context:", on_observe)
                .method("closeButtonAction:", on_close)
                .method("webViewWebContentProcessDidTerminate:", on_terminated)
                .method("userContentController:didReceiveScriptMessage:", on_message)
                .method("webView:decidePolicyForNavigationAction:decisionHandler:", on_policy)
                .finish();
        (void)delegate;
        g_seen = {};
        g_policy = {};
        g_browsed.clear();
        browser_ = std::make_shared<Browser>();
        webkit::set_opener(
            [browser = browser_](webview::Start start, UniqueFd display) -> Result<std::unique_ptr<webkit::Page>> {
                if (browser->refuse) return fail("refused");
                browser->opened++;
                browser->running = true;
                browser->loads.push_back(start.url);
                browser->host_decides.push_back(start.host_decides_navigation);
                for (const webview::Cookie& cookie : start.page_cookies)
                    browser->page_cookies.push_back(cookie_text(cookie, true));
                browser->cookies.push_back(start.sign_in == SignIn::kSet     ? start.sign_in_value
                                           : start.sign_in == SignIn::kClear ? "<cleared>"
                                                                             : "<retained>");
                browser->starts.push_back(std::move(start));
                browser->display = std::move(display);
                return std::make_unique<FakePage>(browser);
            });
        pool_ = make("NSAutoreleasePool");
    }
    void TearDown() override {
        nightcap::darwin::set_inert_ads(false);
        msg<void>(pool_, "drain");
    }

    static Id cls(const char* name) { return fnd::as_id(objc::class_named(name)); }
    static Id make(const char* name) { return msg(msg(cls(name), "alloc"), "init"); }
    static Id request(const char* url) {
        return msg(cls("NSURLRequest"), "requestWithURL:", msg(cls("NSURL"), "URLWithString:", fnd::string_utf8(url)));
    }
    static void drain() {
        while (drain_main_queue(std::chrono::milliseconds(20))) {
        }
    }

    std::shared_ptr<Browser> browser_;
    Id pool_ = nullptr;
};

TEST_F(DarwinWebKit, AThrowawayViewHasNoUserAgentOfItsOwn) {
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{});
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(msg(view, "valueForKey:", fnd::string_utf8("userAgent")), nullptr);
    EXPECT_EQ(msg<signed char>(view, "canGoBack"), 0);
    objc::release(view);
    EXPECT_EQ(browser_->opened, 0);

    Id legacy = msg(cls("WebPreferences"), "standardPreferences");
    ASSERT_NE(legacy, nullptr);
    EXPECT_EQ(msg(cls("WebPreferences"), "standardPreferences"), legacy);
    msg<void>(legacy, "setPlugInsEnabled:", static_cast<signed char>(1));
    EXPECT_EQ(msg<signed char>(legacy, "arePlugInsEnabled"), 1);
}

TEST_F(DarwinWebKit, AConfigurationTakesTheClientsContentController) {
    Id configuration = msg(msg(cls("WKWebViewConfiguration"), "alloc"), "init");
    Id controller = msg(msg(cls("WKUserContentController"), "alloc"), "init");
    msg<void>(configuration, "setUserContentController:", controller);
    objc::release(controller);
    EXPECT_EQ(msg(configuration, "userContentController"), controller);
    msg<void, Id>(configuration, "setUserContentController:", nullptr);
    Id fresh = msg(configuration, "userContentController");
    EXPECT_NE(fresh, nullptr);
    EXPECT_NE(fresh, controller);
    objc::release(configuration);
}

TEST_F(DarwinWebKit, APageOpensWithTheSignInAndReportsBack) {
    Id configuration = make("WKWebViewConfiguration");
    msg<void>(configuration, "setApplicationNameForUserAgent:", fnd::string_utf8("Roblox/Darwin"));
    Id preferences = msg(configuration, "preferences");
    msg<void>(preferences, "setValue:forKey:", fnd::number_bool(true), fnd::string_utf8("developerExtrasEnabled"));
    EXPECT_NE(msg(preferences, "valueForKey:", fnd::string_utf8("developerExtrasEnabled")), nullptr);

    Id store = msg(msg(configuration, "websiteDataStore"), "httpCookieStore");
    ASSERT_NE(store, nullptr);
    const auto cookie = [](const char* name, const char* value) {
        return msg(cls("NSHTTPCookie"), "cookieWithProperties:",
                   fnd::dictionary_from(
                       {{fnd::string_utf8("Name"), fnd::string_utf8(name)},
                        {fnd::string_utf8("Value"), fnd::string_utf8(value)},
                        {fnd::string_utf8("Domain"), fnd::string_utf8(".roblox.com")},
                        {fnd::string_utf8("Path"), fnd::string_utf8("/")}}));
    };
    msg<void>(store, "setCookie:completionHandler:", cookie(".ROBLOSECURITY", "first"),
              static_cast<const void*>(nullptr));
    msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "dark"),
              static_cast<const void*>(nullptr));
    msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "light"),
              static_cast<const void*>(nullptr));

    Id delegate = make("NightcapTestWebDelegate");
    msg<void>(msg(configuration, "userContentController"), "addScriptMessageHandler:name:", delegate,
              fnd::string_utf8("RobloxWKHybrid"));
    Id view = msg<Id, ak::Rect, Id>(msg(cls("WKWebView"), "alloc"),
                                    "initWithFrame:configuration:", ak::Rect{{0, 0}, {800, 600}}, configuration);
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(msg(view, "configuration"), configuration);
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg<void>(view, "setUIDelegate:", delegate);

    msg(view, "loadRequest:", request("https://www.roblox.com/upgrades/robux"));
    ASSERT_EQ(browser_->opened, 1);
    EXPECT_EQ(browser_->loads.back(), "https://www.roblox.com/upgrades/robux");
    ASSERT_EQ(browser_->cookies.size(), 1u);
    EXPECT_EQ(browser_->cookies.back(), "first");
    EXPECT_EQ(browser_->page_cookies, std::vector<std::string>{"+RBXThemeOverride=light@.roblox.com/"});
    ASSERT_EQ(browser_->starts.size(), 1u);
    EXPECT_EQ(browser_->starts[0].sign_in, SignIn::kSet)
        << "the start request carries the sign-in and the page cookies together";
    EXPECT_EQ(fnd::utf8_of(msg(msg(view, "URL"), "absoluteString")), "https://www.roblox.com/upgrades/robux");

    using Stage = webview::NavigationStage;
    const auto navigation = [](Stage stage, const char* url, bool back, bool forward = false) {
        return Event{.kind = EventKind::kNavigationState, .state = {stage, back, forward, url}};
    };
    browser_->events = {
        navigation(Stage::kCommitted, "https://www.roblox.com/upgrades/robux", false),
        navigation(Stage::kFinished, "https://www.roblox.com/upgrades/robux", false)};
    webkit::pump();
    EXPECT_EQ(g_seen.committed, 1);
    EXPECT_EQ(g_seen.finished, 0) << "the window is not up yet";
    browser_->events = {
        {.kind = EventKind::kReady},
        {.kind = EventKind::kHybridCommand, .text = R"({"moduleID":"Navigation"})"},
        {.kind = EventKind::kSignIn, .text = "second"}};
    webkit::pump();
    EXPECT_EQ(g_seen.finished, 1);
    EXPECT_FALSE(g_seen.back_at_finish);
    EXPECT_EQ(g_seen.command, R"({"moduleID":"Navigation"})");
    msg<void>(view, "goBack");
    EXPECT_TRUE(browser_->history.empty()) << "nothing to go back to";

    // A sign-in made in the browser comes back through the cookie store, beside the cookies the client put there.
    Block handler;
    handler.invoke = reinterpret_cast<void*>(&on_cookies);
    msg<void>(store, "getAllCookies:", static_cast<const void*>(&handler));
    drain();
    EXPECT_EQ(g_seen.cookies, 2);
    EXPECT_EQ(g_seen.cookie_value, "second");

    msg<void>(view, "evaluateJavaScript:completionHandler:", fnd::string_utf8("1+1"),
              static_cast<const void*>(nullptr));
    ASSERT_EQ(browser_->scripts.size(), 1u);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    EXPECT_EQ(browser_->opened, 1) << "the same window loads the next page";
    EXPECT_EQ(browser_->loads.back(), "https://www.roblox.com/home");
    webkit::pump();
    EXPECT_EQ(g_seen.finished, 1) << "finishes when the page says so";

    // A link followed in the page: the client's back button shows, and walks the page's history.
    msg<void>(view, "addObserver:forKeyPath:options:context:", delegate, fnd::string_utf8("canGoBack"),
              std::uint64_t{1}, static_cast<void*>(nullptr));
    browser_->events = {navigation(Stage::kFinished, "https://www.roblox.com/my/account", true)};
    webkit::pump();
    EXPECT_EQ(g_seen.finished, 2);
    EXPECT_TRUE(g_seen.back_at_finish);
    EXPECT_EQ(g_seen.observed, 1);
    EXPECT_EQ(fnd::utf8_of(msg(msg(view, "URL"), "absoluteString")), "https://www.roblox.com/my/account");
    EXPECT_EQ(msg<signed char>(view, "canGoForward"), 0);
    msg<void>(view, "goForward");
    msg<void>(view, "goBack");
    EXPECT_EQ(browser_->history, std::vector<std::string>{"back"});
    msg<void>(view, "removeObserver:forKeyPath:", delegate, fnd::string_utf8("canGoBack"));

    browser_->events = {
        navigation(Stage::kFailed, "https://www.roblox.com/home", true),
        navigation(Stage::kFailedProvisional, "https://www.roblox.com/home", true)};
    webkit::pump();
    EXPECT_EQ(g_seen.failed_committed, 1);
    EXPECT_EQ(g_seen.failed, 1);
    EXPECT_EQ(g_seen.finished, 2);

    // The client changes its theme while the page is open.
    msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "dark"),
              static_cast<const void*>(nullptr));
    msg<void>(store, "deleteCookie:completionHandler:", cookie("RBXThemeOverride", "dark"),
              static_cast<const void*>(nullptr));
    EXPECT_EQ(browser_->page_cookies, (std::vector<std::string>{
                                          "+RBXThemeOverride=light@.roblox.com/", "+RBXThemeOverride=dark@.roblox.com/",
                                          "-RBXThemeOverride@.roblox.com/"}));

    // Closing the browser window presses the client's close button once.
    browser_->running = false;
    webkit::pump();
    webkit::pump();
    EXPECT_EQ(g_seen.closed, 1);
    EXPECT_EQ(msg<signed char>(view, "canGoBack"), 0) << "the history closed with the window";

    browser_->refuse = true;
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    EXPECT_EQ(g_seen.failed, 2);
    drain();
    EXPECT_EQ(g_seen.closed, 2) << "a page that cannot open hands focus back";

    set_browser_handler([](const std::string& url) { return g_browsed.push_back(url), true; });
    msg(view, "loadRequest:", request("https://en.help.example.com/hc"));
    drain();
    EXPECT_EQ(g_browsed, std::vector<std::string>{"https://en.help.example.com/hc"});
    EXPECT_EQ(g_seen.closed, 3);
    set_browser_handler(nullptr);
    browser_->refuse = false;

    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_TRUE(browser_->running);
    msg<void>(view, "viewDidMoveToWindow");
    drain();
    EXPECT_FALSE(browser_->running);
    EXPECT_EQ(g_seen.closed, 3) << "the client closed it itself";

    msg<void>(msg(configuration, "userContentController"),
              "removeScriptMessageHandlerForName:", fnd::string_utf8("RobloxWKHybrid"));
    objc::release(view);
    objc::release(configuration);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, AnAdPageKeepsNothingAndPostsBackItsOrigin) {
    // What MacAdPlayer sets up before it loads the ad.
    Id configuration = make("WKWebViewConfiguration");
    Id store = msg(cls("WKWebsiteDataStore"), "nonPersistentDataStore");
    ASSERT_NE(store, nullptr);
    EXPECT_NE(store, msg(cls("WKWebsiteDataStore"), "defaultDataStore"));
    EXPECT_EQ(msg<signed char>(store, "isPersistent"), 0);
    msg<void>(configuration, "setWebsiteDataStore:", store);
    EXPECT_EQ(msg(configuration, "websiteDataStore"), store);
    Id preferences = msg(configuration, "preferences");
    msg<void>(preferences, "setJavaScriptCanOpenWindowsAutomatically:", static_cast<signed char>(0));
    EXPECT_EQ(msg<signed char>(preferences, "javaScriptCanOpenWindowsAutomatically"), 0);
    msg<void>(configuration, "setMediaTypesRequiringUserActionForPlayback:", std::uint64_t{0});
    EXPECT_EQ(msg<std::uint64_t>(configuration, "mediaTypesRequiringUserActionForPlayback"), 0u);
    Id delegate = make("NightcapTestWebDelegate");
    msg<void>(msg(configuration, "userContentController"), "addScriptMessageHandler:name:", delegate,
              fnd::string_utf8("RobloxAdPlayer"));

    Id cookies = msg(msg(cls("WKWebsiteDataStore"), "defaultDataStore"), "httpCookieStore");
    msg<void>(cookies, "setCookie:completionHandler:",
              msg(cls("NSHTTPCookie"), "cookieWithProperties:",
                  fnd::dictionary_from(
                      {{fnd::string_utf8("Name"), fnd::string_utf8(".ROBLOSECURITY")},
                       {fnd::string_utf8("Value"), fnd::string_utf8("kept")},
                       {fnd::string_utf8("Domain"), fnd::string_utf8(".roblox.com")},
                       {fnd::string_utf8("Path"), fnd::string_utf8("/")}})),
              static_cast<const void*>(nullptr));

    Id view = msg<Id, ak::Rect, Id>(msg(cls("WKWebView"), "alloc"),
                                    "initWithFrame:configuration:", ak::Rect{{0, 0}, {1280, 720}}, configuration);
    msg<void>(view, "setAllowsLinkPreview:", static_cast<signed char>(0));
    EXPECT_EQ(msg<signed char>(view, "allowsLinkPreview"), 0);
    msg(view, "loadRequest:", request("https://rewarded-video.roblox.com/"));
    ASSERT_EQ(browser_->starts.size(), 1u);
    const webview::Start& ad = browser_->starts[0];
    EXPECT_TRUE(ad.private_data);
    EXPECT_TRUE(ad.autoplay);
    EXPECT_TRUE(ad.ad_messages);
    EXPECT_TRUE(ad.hidden) << "in no window, so nothing shows yet";
    EXPECT_EQ(ad.sign_in, SignIn::kRetain) << "the ad page never gets the sign-in";
    EXPECT_TRUE(ad.page_cookies.empty());

    browser_->events = {
        {.kind = EventKind::kReady},
        {.kind = EventKind::kSignedOut},
        {.kind = EventKind::kAdMessage, .text = R"({"type":"ready"})"}};
    webkit::pump();
    EXPECT_EQ(g_seen.command, R"({"type":"ready"})");
    EXPECT_EQ(g_seen.origin, "https://rewarded-video.roblox.com:0");
    EXPECT_TRUE(g_seen.main_frame);

    msg(view, "stopLoading");
    EXPECT_EQ(browser_->window, std::vector<std::string>{"stop"});

    // The sign-out the private page saw leaves the client signed in.
    Id signed_in = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg(signed_in, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->starts.size(), 2u);
    EXPECT_EQ(browser_->starts[1].sign_in, SignIn::kSet);
    EXPECT_EQ(browser_->starts[1].sign_in_value, "kept");
    EXPECT_FALSE(browser_->starts[1].private_data);
    EXPECT_FALSE(browser_->starts[1].ad_messages);

    objc::release(view);
    objc::release(signed_in);
    objc::release(configuration);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, InertAdsOpenNothingAndAnswerTheClient) {
    nightcap::darwin::set_inert_ads(true);
    Id configuration = make("WKWebViewConfiguration");
    Id delegate = make("NightcapTestWebDelegate");
    msg<void>(msg(configuration, "userContentController"), "addScriptMessageHandler:name:", delegate,
              fnd::string_utf8("RobloxAdPlayer"));
    Id ad = msg<Id, ak::Rect, Id>(msg(cls("WKWebView"), "alloc"),
                                  "initWithFrame:configuration:", ak::Rect{{0, 0}, {1280, 720}}, configuration);
    msg<void>(ad, "setNavigationDelegate:", delegate);
    msg(ad, "loadRequest:", request("https://rewarded-video.roblox.com/"));
    EXPECT_EQ(g_seen.failed, 0) << "nothing fails inside loadRequest:";
    msg<void>(ad,
              "evaluateJavaScript:completionHandler:", fnd::string_utf8("window.RobloxAdPlayer.handleMessage('{}')"),
              static_cast<const void*>(nullptr));
    msg(ad, "stopLoading");
    webkit::pump();
    drain();
    EXPECT_EQ(browser_->opened, 0);
    EXPECT_TRUE(browser_->scripts.empty());
    EXPECT_TRUE(browser_->window.empty());
    EXPECT_EQ(g_seen.failed, 1) << "the ad player hears the load fail";

    Id page = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg(page, "loadRequest:", request("https://www.roblox.com/home"));
    EXPECT_EQ(browser_->opened, 1) << "other pages still open";

    objc::release(ad);
    objc::release(page);
    objc::release(configuration);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, TheClientDecidesTheNavigationsThePageAsksAbout) {
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);
    EXPECT_EQ(browser_->host_decides, std::vector<bool>{true});
    using Type = webview::NavigationType;
    const auto asking = [](std::uint32_t id, const char* url, Type type = Type::kLinkClicked, bool new_window = false) {
        return Event{
            .kind = EventKind::kNavigationRequest,
            .request = {.type = type, .new_window = new_window, .id = id, .url = url}};
    };

    browser_->events = {asking(7, "https://www.roblox.com/games/1")};
    browser_->events[0].request.button = 2;
    browser_->events[0].request.modifiers = webview::kControl | webview::kSuper;
    webkit::pump();
    drain();
    EXPECT_EQ(g_policy.url, "https://www.roblox.com/games/1");
    EXPECT_EQ(g_policy.type, 0) << "WKNavigationTypeLinkActivated";
    EXPECT_EQ(g_policy.button, 2) << "the middle button";
    EXPECT_EQ(g_policy.modifiers, (1ul << 18) | (1ul << 20)) << "control and command";
    EXPECT_EQ(g_policy.main_frame, 1);
    EXPECT_EQ(browser_->decisions, std::vector<std::string>{"7:1"});

    g_policy.answer = 0;
    g_policy.answers = 2;
    browser_->events = {asking(8, "https://www.roblox.com/upgrades/robux", Type::kOther, true)};
    webkit::pump();
    drain();
    EXPECT_EQ(g_policy.type, -1) << "WKNavigationTypeOther";
    EXPECT_EQ(g_policy.main_frame, -1) << "a new window has no target frame";
    EXPECT_EQ(browser_->decisions, (std::vector<std::string>{"7:1", "8:0"})) << "a second answer is dropped";

    g_policy.answers = 1;
    g_policy.answer = 2;
    browser_->events = {asking(9, "https://www.roblox.com/file", Type::kFormSubmitted)};
    webkit::pump();
    drain();
    EXPECT_EQ(g_policy.type, 1);
    EXPECT_EQ(browser_->decisions.back(), "9:0") << "downloads are not offered";

    g_policy.answers = 0;
    browser_->events = {asking(10, "https://www.roblox.com/home")};
    webkit::pump();
    drain();
    EXPECT_EQ(browser_->decisions.back(), "10:1") << "a handler dropped unanswered lets the page go on";

    g_policy.keep = true;
    browser_->events = {asking(11, "https://www.roblox.com/home")};
    webkit::pump();
    drain();
    ASSERT_NE(g_policy.kept, nullptr);
    EXPECT_EQ(browser_->decisions.size(), 4u) << "still waiting on the client";
    browser_->running = false;
    webkit::pump();
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 2);
    answer_policy(g_policy.kept, 1);
    block_release(g_policy.kept);
    drain();
    EXPECT_EQ(browser_->decisions.size(), 4u) << "an answer for a closed page is not sent to the next one";

    objc::release(view);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, ADelegateWithoutAPolicyLetsEveryNavigationGoOn) {
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    EXPECT_EQ(browser_->host_decides, std::vector<bool>{false})
        << "the browser does not wait on a client with no policy";
    Id delegate = make("NightcapTestWebDelegate");
    msg<void>(view, "setNavigationDelegate:", delegate);
    EXPECT_EQ(browser_->host_decides, (std::vector<bool>{false, true}));
    msg<void>(view, "setNavigationDelegate:", Id{nullptr});
    EXPECT_EQ(browser_->host_decides, (std::vector<bool>{false, true, false}));
    objc::release(delegate);
    browser_->events = {
        {.kind = EventKind::kNavigationRequest, .request = {.id = 3, .url = "https://www.roblox.com/games/1"}}};
    webkit::pump();
    drain();
    EXPECT_EQ(browser_->decisions, std::vector<std::string>{"3:1"});
    objc::release(view);
}

std::size_t watcher_threads() {
    std::size_t count = 0;
    for (const auto& task : std::filesystem::directory_iterator("/proc/self/task")) {
        std::ifstream comm(task.path() / "comm");
        std::string name;
        std::getline(comm, name);
        count += name == "webview-watch";
    }
    return count;
}

bool eventually(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        drain_main_queue(std::chrono::milliseconds(20));
    }
    return true;
}

Id roblox_cookie(const char* name, const char* value) {
    return msg(fnd::as_id(objc::class_named("NSHTTPCookie")), "cookieWithProperties:",
               fnd::dictionary_from(
                   {{fnd::string_utf8("Name"), fnd::string_utf8(name)},
                    {fnd::string_utf8("Value"), fnd::string_utf8(value)},
                    {fnd::string_utf8("Domain"), fnd::string_utf8(".roblox.com")},
                    {fnd::string_utf8("Path"), fnd::string_utf8("/")}}));
}

Id cookie_store() {
    return msg(msg(fnd::as_id(objc::class_named("WKWebsiteDataStore")), "defaultDataStore"), "httpCookieStore");
}

TEST_F(DarwinWebKit, AWatcherPumpsAReadablePageAndLivesOnlyWhilePagesAreOpen) {
    EXPECT_TRUE(eventually([] { return watcher_threads() == 0; })) << "no watcher while no page is open";
    const int wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wake, 0);
    browser_->wake_fd = wake;
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);
    EXPECT_TRUE(eventually([] { return watcher_threads() == 1; }));
    drain();
    const int drains = browser_->drains;
    browser_->events = {
        {.kind = EventKind::kNavigationState,
         .state = {webview::NavigationStage::kCommitted, false, false, "https://www.roblox.com/home"}}};
    const std::uint64_t one = 1;
    ASSERT_EQ(::write(wake, &one, sizeof one), static_cast<ssize_t>(sizeof one));
    EXPECT_TRUE(eventually([] { return g_seen.committed == 1; })) << "delivered without webkit::pump()";
    drain();
    EXPECT_EQ(browser_->drains, drains + 1) << "one readable wake posts one pump";

    msg<void>(view, "viewDidMoveToWindow");
    drain();
    EXPECT_FALSE(browser_->running);
    EXPECT_TRUE(eventually([] { return watcher_threads() == 0; })) << "the watcher leaves with the last page";
    ::close(wake);
    objc::release(view);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, ACookieSetOffTheMainThreadReachesPagesOnlyThroughTheMainQueue) {
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);
    Id store = cookie_store();
    Id cookie = roblox_cookie("RBXEventTracker", "x");
    const std::size_t before = browser_->page_cookies.size();
    std::thread([&] {
        attach_thread();
        msg<void>(store, "setCookie:completionHandler:", cookie, static_cast<const void*>(nullptr));
    }).join();
    EXPECT_EQ(browser_->page_cookies.size(), before) << "no page is touched off the main queue";
    drain();
    ASSERT_EQ(browser_->page_cookies.size(), before + 1);
    EXPECT_EQ(browser_->page_cookies.back(), "+RBXEventTracker=x@.roblox.com/");
    msg<void>(store, "deleteCookie:completionHandler:", cookie, static_cast<const void*>(nullptr));
    EXPECT_EQ(browser_->page_cookies.back(), "-RBXEventTracker@.roblox.com/")
        << "on the main thread it is sent at once";
    msg<void>(view, "viewDidMoveToWindow");
    drain();
    objc::release(view);
}

TEST_F(DarwinWebKit, ARefusedLoadLogsTheHostAndPathButNotTheQuery) {
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);
    browser_->refuse_loads = true;
    testing::internal::CaptureStderr();
    msg(view, "loadRequest:", request("https://www.roblox.com/games/1?ticket=SECRETVALUE#part"));
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_EQ(g_seen.failed, 0);
    EXPECT_EQ(browser_->opened, 2) << "a window that refuses a load is replaced";
    EXPECT_NE(log.find("host=www.roblox.com path=/games/1"), std::string::npos) << log;
    EXPECT_EQ(log.find("SECRETVALUE"), std::string::npos) << log;
    EXPECT_EQ(log.find("ticket"), std::string::npos) << log;
    EXPECT_EQ(log.find("part"), std::string::npos) << log;
    msg<void>(view, "viewDidMoveToWindow");
    drain();
    objc::release(view);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, AnOffRobloxLoadWithAWindowOpenGoesToTheDesktopBrowser) {
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);
    set_browser_handler([](const std::string& url) { return g_browsed.push_back(url), true; });
    msg(view, "loadRequest:", request("https://en.help.example.com/hc"));
    drain();
    EXPECT_EQ(g_browsed, std::vector<std::string>{"https://en.help.example.com/hc"});
    EXPECT_EQ(g_seen.failed, 1);
    EXPECT_EQ(browser_->opened, 1) << "the open window stays";
    EXPECT_TRUE(browser_->running);
    set_browser_handler(nullptr);
    msg<void>(view, "viewDidMoveToWindow");
    drain();
    objc::release(view);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, JoinLinksGoToTheGameAndWebLinksToTheDesktopBrowser) {
    (void)take_app_links_for_testing();
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/games/1"));
    ASSERT_EQ(browser_->opened, 1);

    const std::string join = "roblox-player:1+launchmode:play+gameinfo:T+placelauncherurl:https%3A%2F%2Fx";
    browser_->events = {
        {.kind = EventKind::kLaunchLink, .text = join},
        {.kind = EventKind::kLaunchLink, .text = "https://evil.example/"}};
    webkit::pump();
    EXPECT_EQ(take_app_links_for_testing(), std::vector<std::string>{join}) << "only a launch link reaches the game";
    EXPECT_TRUE(browser_->running) << "the page stays open";

    msg(view, "loadRequest:", request("roblox://experiences/start?placeId=1"));
    drain();
    EXPECT_EQ(take_app_links_for_testing(), std::vector<std::string>{"roblox://experiences/start?placeId=1"});

    Id workspace = msg(cls("NSWorkspace"), "sharedWorkspace");
    const auto open = [&](const char* url) {
        return msg<signed char>(workspace, "openURL:", msg(cls("NSURL"), "URLWithString:", fnd::string_utf8(url)));
    };
    set_browser_handler([](const std::string& url) { return g_browsed.push_back(url), true; });
    EXPECT_EQ(open("roblox-player:1+launchmode:play"), 1);
    EXPECT_EQ(open("https://www.roblox.com/info/terms"), 1);
    EXPECT_EQ(open("file:///etc/passwd"), 0);
    EXPECT_EQ(take_app_links_for_testing(), std::vector<std::string>{"roblox-player:1+launchmode:play"});
    EXPECT_EQ(g_browsed, std::vector<std::string>{"https://www.roblox.com/info/terms"});
    set_browser_handler(nullptr);
    EXPECT_EQ(open("https://www.roblox.com/info/terms"), 0) << "no desktop browser to hand it to";

    static std::vector<std::string> files;
    set_file_handler([](FileRequest request, const std::string& path) {
        files.push_back(path);
        return request == FileRequest::kOpen;
    });
    EXPECT_EQ(open("file:///a%20b/logs"), 1);
    EXPECT_EQ(msg<signed char>(workspace, "openFile:", fnd::string_utf8("/a b/c.txt")), 1);
    set_file_handler(nullptr);
    EXPECT_EQ(files, (std::vector<std::string>{"/a b/logs", "/a b/c.txt"}));

    msg<void>(view, "viewDidMoveToWindow");
    drain();
    objc::release(view);
    objc::release(delegate);
}

TEST_F(DarwinWebKit, SignOutAndAnEndedWebProcessReachTheClient) {
    Id store = cookie_store();
    msg<void>(store, "setCookie:completionHandler:", roblox_cookie(".ROBLOSECURITY", "kept"),
              static_cast<const void*>(nullptr));
    Id delegate = make("NightcapTestWebDelegate");
    Id view = msg<Id, ak::Rect>(msg(cls("WKWebView"), "alloc"), "initWithFrame:", ak::Rect{{0, 0}, {800, 600}});
    msg<void>(view, "setNavigationDelegate:", delegate);
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->starts.size(), 1u);
    EXPECT_EQ(browser_->starts[0].sign_in, SignIn::kSet);
    EXPECT_EQ(browser_->starts[0].sign_in_value, "kept");

    browser_->events = {
        {.kind = EventKind::kWebProcessTerminated, .reason = webview::TerminationReason::kCrashed},
        {.kind = EventKind::kSignedOut}};
    webkit::pump();
    EXPECT_EQ(g_seen.terminated, 1);
    EXPECT_EQ(g_seen.closed, 0) << "the window is still open";
    Block handler;
    handler.invoke = reinterpret_cast<void*>(&on_cookies);
    msg<void>(store, "getAllCookies:", static_cast<const void*>(&handler));
    drain();
    EXPECT_TRUE(g_seen.cookie_value.empty()) << "the client no longer sees a sign-in";

    browser_->running = false;
    webkit::pump();
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->starts.size(), 2u);
    EXPECT_EQ(browser_->starts[1].sign_in, SignIn::kRetain) << "nothing stale is installed again";
    msg<void>(store, "deleteCookie:completionHandler:", roblox_cookie(".ROBLOSECURITY", "kept"),
              static_cast<const void*>(nullptr));
    EXPECT_EQ(browser_->cookies.back(), "<cleared>");
    browser_->running = false;
    webkit::pump();
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->starts.size(), 3u);
    EXPECT_EQ(browser_->starts[2].sign_in, SignIn::kClear);
    msg<void>(view, "viewDidMoveToWindow");
    drain();
    objc::release(view);
    objc::release(delegate);
}

// Studio's embedded browser shares a process pool and installs scripts before loading.
TEST_F(DarwinWebKit, UserScriptsRunWhenThePageCommitsAndFinishes) {
    Id configuration = make("WKWebViewConfiguration");
    Id pool = make("WKProcessPool");
    EXPECT_NE(msg(configuration, "processPool"), nullptr);
    msg<void>(configuration, "setProcessPool:", pool);
    EXPECT_EQ(msg(configuration, "processPool"), pool);

    const auto script = [](const char* source, std::int64_t when) {
        return msg<Id, Id, std::int64_t, signed char>(msg(cls("WKUserScript"), "alloc"),
                                                      "initWithSource:injectionTime:forMainFrameOnly:",
                                                      fnd::string_utf8(source), when, static_cast<signed char>(1));
    };
    Id start = script("start()", 0), end = script("end()", 1);
    EXPECT_EQ(msg<std::int64_t>(end, "injectionTime"), 1);
    Id controller = msg(configuration, "userContentController");
    msg<void>(controller, "addUserScript:", start);
    msg<void>(controller, "addUserScript:", end);
    EXPECT_EQ(msg<std::uint64_t>(msg(controller, "userScripts"), "count"), 2u);

    Id view = msg<Id, ak::Rect, Id>(msg(cls("WKWebView"), "alloc"),
                                    "initWithFrame:configuration:", ak::Rect{{0, 0}, {800, 600}}, configuration);
    msg<void>(view, "setValue:forKey:", fnd::number_bool(false), fnd::string_utf8("drawsBackground"));
    msg(view, "loadRequest:", request("https://www.roblox.com/home"));
    ASSERT_EQ(browser_->opened, 1);

    using Stage = webview::NavigationStage;
    const auto navigation = [](Stage stage) {
        return Event{
            .kind = EventKind::kNavigationState, .state = {stage, false, false, "https://www.roblox.com/home"}};
    };
    browser_->events = {navigation(Stage::kCommitted)};
    webkit::pump();
    EXPECT_EQ(browser_->scripts, std::vector<std::string>{"start()"});
    browser_->events = {navigation(Stage::kFinished)};
    webkit::pump();
    EXPECT_EQ(browser_->scripts, (std::vector<std::string>{"start()", "end()"}));

    msg<void>(controller, "removeAllUserScripts");
    EXPECT_EQ(msg<std::uint64_t>(msg(controller, "userScripts"), "count"), 0u);
    browser_->events = {navigation(Stage::kCommitted)};
    webkit::pump();
    EXPECT_EQ(browser_->scripts.size(), 2u);

    drain();
    objc::release(view);
    for (Id held : {start, end, pool, configuration}) objc::release(held);
}

}  // namespace
}  // namespace nightcap::darwin
