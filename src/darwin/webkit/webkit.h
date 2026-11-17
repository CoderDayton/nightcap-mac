// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nightcap::darwin::webkit {

struct Navigation {
  enum Stage { kCommitted, kFinished, kFailed, kFailedProvisional } stage = kCommitted;
  bool can_go_back = false, can_go_forward = false;
};

struct NavigationRequest {
  enum Type { kLinkClicked, kFormSubmitted, kBackForward, kReload, kFormResubmitted, kOther } type = kOther;
  static constexpr unsigned char kShift = 1, kControl = 2, kAlt = 4, kSuper = 8;
  std::uint32_t id = 0;
  bool new_window = false;
  unsigned char button = 0, modifiers = 0;
};

struct Event {
  enum Kind { kReady, kScriptMessage, kAuthCookie, kNavigation, kNavigationRequest } kind;
  std::string payload;
  Navigation navigation{};
  NavigationRequest request{};
};

// A roblox.com cookie other than the sign-in one.
struct Cookie {
  std::string name, value, domain, path;
  bool secure = false;
};

class Page {
 public:
  virtual ~Page() = default;
  virtual bool running() = 0;
  virtual bool load(const std::string& url) = 0;
  virtual bool evaluate(const std::string& script) = 0;
  // An empty value keeps the sign-in the browser already holds.
  virtual bool set_auth_cookie(const std::string& value) = 0;
  virtual bool clear_auth_cookie() = 0;
  virtual bool set_cookie(const Cookie& cookie) = 0;
  virtual bool delete_cookie(const Cookie& cookie) = 0;
  virtual bool go_back() = 0;
  virtual bool go_forward() = 0;
  virtual bool decide(std::uint32_t id, bool allow) = 0;
  virtual bool set_navigation_policy(bool host_decides) = 0;
  virtual std::vector<Event> drain() = 0;
  virtual void close() = 0;
};

// Opens a page on `url`; nullptr with `error` set when it cannot. The default starts nightcap_webview_helper.
using Opener = std::function<std::unique_ptr<Page>(const std::string& url, std::string* error)>;
void set_opener(Opener opener);
// Delivers what the pages have reported; call on the main thread. The default opener's pages are pumped
// from the main queue without it.
void pump();

}
