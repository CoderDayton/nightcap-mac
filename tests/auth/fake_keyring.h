// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "nightcap/auth/keyring.h"

namespace nightcap::auth::testing {

class FakeKeyring final : public Keyring {
 public:
  Result<std::optional<std::string>> lookup(const KeyringSchema& schema, const std::string& key) override {
    std::unique_lock lock(mutex_);
    ++lookups;
    wait_while_held(lock);
    if (fail_lookup) return fail("fake lookup failed");
    const auto found = items.find({schema.name + "/" + schema.attribute, key});
    if (found == items.end()) return std::optional<std::string>();
    return std::optional<std::string>(found->second);
  }

  Result<void> store(const KeyringSchema& schema, const std::string& key, const std::string& label,
                     const std::string& secret) override {
    std::function<void()> hook;
    {
      std::unique_lock lock(mutex_);
      ++stores;
      wait_while_held(lock);
      if (fail_store) return fail("fake store failed");
      items[{schema.name + "/" + schema.attribute, key}] = secret;
      last_label = label;
      hook = on_store;
    }
    if (hook) hook();
    return {};
  }

  Result<bool> clear(const KeyringSchema& schema, const std::string& key) override {
    std::unique_lock lock(mutex_);
    ++clears;
    wait_while_held(lock);
    if (fail_clear) return fail("fake clear failed");
    if (ignore_clear) return true;
    return items.erase({schema.name + "/" + schema.attribute, key}) > 0;
  }

  void hold() {
    const std::lock_guard lock(mutex_);
    held_ = true;
  }

  void release() {
    {
      const std::lock_guard lock(mutex_);
      held_ = false;
    }
    released_.notify_all();
  }

  int calls() {
    const std::lock_guard lock(mutex_);
    return lookups + stores + clears;
  }

  std::map<std::pair<std::string, std::string>, std::string> items;
  std::function<void()> on_store;
  std::string last_label;
  bool fail_lookup = false;
  bool fail_store = false;
  bool fail_clear = false;
  bool ignore_clear = false;
  int lookups = 0;
  int stores = 0;
  int clears = 0;

 private:
  void wait_while_held(std::unique_lock<std::mutex>& lock) {
    released_.wait(lock, [&] { return !held_; });
  }

  std::mutex mutex_;
  std::condition_variable released_;
  bool held_ = false;
};

inline std::pair<std::string, std::string> cookie_item(const std::string& key) {
  return {kCookieSchema.name + "/" + kCookieSchema.attribute, key};
}

}
