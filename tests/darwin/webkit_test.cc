// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <chrono>
#include <memory>

#include "darwin/appkit/ak.h"
#include "nightcap/darwin/foundation.h"
#include "darwin/foundation/fnd.h"
#include "darwin/objc_runtime.h"
#include "darwin/webkit.h"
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
struct Browser {
  std::vector<std::string> loads, scripts, cookies, page_cookies, history, order;
  std::vector<webkit::Event> events;
  bool running = true, refuse = false;
  int opened = 0;
};

class FakePage final : public webkit::Page {
 public:
  explicit FakePage(std::shared_ptr<Browser> browser) : browser_(std::move(browser)) {}
  bool running() override { return browser_->running; }
  bool load(const std::string& url) override { return browser_->loads.push_back(url), true; }
  bool evaluate(const std::string& script) override { return browser_->scripts.push_back(script), true; }
  bool set_auth_cookie(const std::string& value) override {
    browser_->order.push_back("auth");
    return browser_->cookies.push_back(value), true;
  }
  bool clear_auth_cookie() override { return browser_->cookies.push_back("<cleared>"), true; }
  bool set_cookie(const webkit::Cookie& c) override {
    browser_->order.push_back("cookie");
    return browser_->page_cookies.push_back("+" + c.name + "=" + c.value + "@" + c.domain + c.path), true;
  }
  bool delete_cookie(const webkit::Cookie& c) override {
    return browser_->page_cookies.push_back("-" + c.name + "@" + c.domain + c.path), true;
  }
  bool go_back() override { return browser_->history.push_back("back"), true; }
  bool go_forward() override { return browser_->history.push_back("forward"), true; }
  std::vector<webkit::Event> drain() override { return std::exchange(browser_->events, {}); }
  void close() override { browser_->running = false; }

 private:
  std::shared_ptr<Browser> browser_;
};

struct Seen {
  int finished = 0, committed = 0, failed = 0, failed_committed = 0, closed = 0, cookies = -1, observed = 0;
  bool back_at_finish = false;
  std::string command, cookie_value;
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
void on_message(Id, Sel, Id, Id message) {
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
    if (fnd::utf8_of(msg(cookie, "name")) == ".ROBLOSECURITY") g_seen.cookie_value = fnd::utf8_of(msg(cookie, "value"));
  }
}

class DarwinWebKit : public ::testing::Test {
 protected:
  void SetUp() override {
    attach_thread();
    ensure_foundation_defined();
    static const objc::Class delegate = fnd::Builder("NightcapTestWebDelegate", &objc::g_nsobject_class)
                                            .method("webView:didFinishNavigation:", on_finish)
                                            .method("webView:didCommitNavigation:", on_commit)
                                            .method("webView:didFailProvisionalNavigation:withError:", on_fail)
                                            .method("webView:didFailNavigation:withError:", on_fail_committed)
                                            .method("observeValueForKeyPath:ofObject:change:context:", on_observe)
                                            .method("closeButtonAction:", on_close)
                                            .method("userContentController:didReceiveScriptMessage:", on_message)
                                            .finish();
    (void)delegate;
    g_seen = {};
    browser_ = std::make_shared<Browser>();
    webkit::set_opener([browser = browser_](const std::string& url, std::string* error) -> std::unique_ptr<webkit::Page> {
      if (browser->refuse) {
        *error = "refused";
        return nullptr;
      }
      browser->opened++;
      browser->running = true;
      browser->loads.push_back(url);
      return std::make_unique<FakePage>(browser);
    });
    pool_ = make("NSAutoreleasePool");
  }
  void TearDown() override { msg<void>(pool_, "drain"); }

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
               fnd::dictionary_from({{fnd::string_utf8("Name"), fnd::string_utf8(name)},
                                     {fnd::string_utf8("Value"), fnd::string_utf8(value)},
                                     {fnd::string_utf8("Domain"), fnd::string_utf8(".roblox.com")},
                                     {fnd::string_utf8("Path"), fnd::string_utf8("/")}}));
  };
  msg<void>(store, "setCookie:completionHandler:", cookie(".ROBLOSECURITY", "first"), static_cast<const void*>(nullptr));
  msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "dark"), static_cast<const void*>(nullptr));
  msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "light"), static_cast<const void*>(nullptr));

  Id delegate = make("NightcapTestWebDelegate");
  msg<void>(msg(configuration, "userContentController"), "addScriptMessageHandler:name:", delegate, fnd::string_utf8("RobloxWKHybrid"));
  Id view = msg<Id, ak::Rect, Id>(msg(cls("WKWebView"), "alloc"), "initWithFrame:configuration:", ak::Rect{{0, 0}, {800, 600}}, configuration);
  ASSERT_NE(view, nullptr);
  EXPECT_EQ(msg(view, "configuration"), configuration);
  msg<void>(view, "setNavigationDelegate:", delegate);
  msg<void>(view, "setUIDelegate:", delegate);

  msg(view, "loadRequest:", request("https://www.roblox.com/upgrades/robux"));
  ASSERT_EQ(browser_->opened, 1);
  EXPECT_EQ(browser_->loads.back(), "https://www.roblox.com/upgrades/robux");
  ASSERT_EQ(browser_->cookies.size(), 1u);
  EXPECT_EQ(browser_->cookies.back(), "first");
  // The page's cookies go first: the helper starts loading once it hears the sign-in.
  EXPECT_EQ(browser_->page_cookies, std::vector<std::string>{"+RBXThemeOverride=light@.roblox.com/"});
  EXPECT_EQ(browser_->order, (std::vector<std::string>{"cookie", "auth"}));
  EXPECT_EQ(fnd::utf8_of(msg(msg(view, "URL"), "absoluteString")), "https://www.roblox.com/upgrades/robux");

  using Stage = webkit::Navigation::Stage;
  const auto navigation = [](Stage stage, const char* url, bool back, bool forward = false) {
    return webkit::Event{webkit::Event::kNavigation, url, {stage, back, forward}};
  };
  browser_->events = {navigation(Stage::kCommitted, "https://www.roblox.com/upgrades/robux", false),
                      navigation(Stage::kFinished, "https://www.roblox.com/upgrades/robux", false)};
  webkit::pump();
  EXPECT_EQ(g_seen.committed, 1);
  EXPECT_EQ(g_seen.finished, 0) << "the window is not up yet";
  browser_->events = {{webkit::Event::kReady, {}}, {webkit::Event::kScriptMessage, R"({"moduleID":"Navigation"})"}, {webkit::Event::kAuthCookie, "second"}};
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

  msg<void>(view, "evaluateJavaScript:completionHandler:", fnd::string_utf8("1+1"), static_cast<const void*>(nullptr));
  ASSERT_EQ(browser_->scripts.size(), 1u);
  msg(view, "loadRequest:", request("https://www.roblox.com/home"));
  EXPECT_EQ(browser_->opened, 1) << "the same window loads the next page";
  EXPECT_EQ(browser_->loads.back(), "https://www.roblox.com/home");
  webkit::pump();
  EXPECT_EQ(g_seen.finished, 1) << "finishes when the page says so";

  // A link followed in the page: the client's back button shows, and walks the page's history.
  msg<void>(view, "addObserver:forKeyPath:options:context:", delegate, fnd::string_utf8("canGoBack"), std::uint64_t{1},
            static_cast<void*>(nullptr));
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

  browser_->events = {navigation(Stage::kFailed, "https://www.roblox.com/home", true),
                      navigation(Stage::kFailedProvisional, "https://www.roblox.com/home", true)};
  webkit::pump();
  EXPECT_EQ(g_seen.failed_committed, 1);
  EXPECT_EQ(g_seen.failed, 1);
  EXPECT_EQ(g_seen.finished, 2);

  // The client changes its theme while the page is open.
  msg<void>(store, "setCookie:completionHandler:", cookie("RBXThemeOverride", "dark"), static_cast<const void*>(nullptr));
  msg<void>(store, "deleteCookie:completionHandler:", cookie("RBXThemeOverride", "dark"), static_cast<const void*>(nullptr));
  EXPECT_EQ(browser_->page_cookies, (std::vector<std::string>{"+RBXThemeOverride=light@.roblox.com/",
                                                              "+RBXThemeOverride=dark@.roblox.com/", "-RBXThemeOverride@.roblox.com/"}));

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

  msg<void>(msg(configuration, "userContentController"), "removeScriptMessageHandlerForName:", fnd::string_utf8("RobloxWKHybrid"));
  objc::release(view);
  objc::release(configuration);
  objc::release(delegate);
}

}  // namespace
}  // namespace nightcap::darwin
