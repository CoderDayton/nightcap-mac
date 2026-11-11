// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <chrono>
#include <memory>

#include "darwin/appkit/ak.h"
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
  std::vector<std::string> loads, scripts, cookies;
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
  bool set_auth_cookie(const std::string& value) override { return browser_->cookies.push_back(value), true; }
  bool clear_auth_cookie() override { return browser_->cookies.push_back("<cleared>"), true; }
  std::vector<webkit::Event> drain() override { return std::exchange(browser_->events, {}); }
  void close() override { browser_->running = false; }

 private:
  std::shared_ptr<Browser> browser_;
};

struct Seen {
  int finished = 0, failed = 0, closed = 0, cookies = -1;
  std::string command, cookie_value;
} g_seen;

void on_finish(Id, Sel, Id, Id) { g_seen.finished++; }
void on_fail(Id, Sel, Id, Id, Id error) { g_seen.failed += error != nullptr; }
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
                                            .method("webView:didFailProvisionalNavigation:withError:", on_fail)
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
  EXPECT_EQ(fnd::utf8_of(msg(msg(view, "URL"), "absoluteString")), "https://www.roblox.com/upgrades/robux");

  webkit::pump();
  EXPECT_EQ(g_seen.finished, 0) << "the window is not up yet";
  browser_->events = {{webkit::Event::kReady, {}}, {webkit::Event::kScriptMessage, R"({"moduleID":"Navigation"})"}, {webkit::Event::kAuthCookie, "second"}};
  webkit::pump();
  EXPECT_EQ(g_seen.finished, 1);
  EXPECT_EQ(g_seen.command, R"({"moduleID":"Navigation"})");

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
  EXPECT_EQ(g_seen.finished, 2);

  // Closing the browser window presses the client's close button once.
  browser_->running = false;
  webkit::pump();
  webkit::pump();
  EXPECT_EQ(g_seen.closed, 1);

  browser_->refuse = true;
  msg(view, "loadRequest:", request("https://www.roblox.com/home"));
  EXPECT_EQ(g_seen.failed, 1);

  msg<void>(msg(configuration, "userContentController"), "removeScriptMessageHandlerForName:", fnd::string_utf8("RobloxWKHybrid"));
  objc::release(view);
  objc::release(configuration);
  objc::release(delegate);
}

}  // namespace
}  // namespace nightcap::darwin
