// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nightcap::darwin::webkit {

struct Event {
  enum Kind { kReady, kScriptMessage, kAuthCookie } kind;
  std::string payload;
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
