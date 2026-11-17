// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "nightcap/base/result.h"

namespace nightcap::auth {

struct KeyringSchema {
  std::string name;
  std::string attribute;
};

inline const KeyringSchema kCookieSchema{"io.github.CoderDayton.nightcap.Cookie", "profile"};
inline const KeyringSchema kKeychainSchema{"io.github.CoderDayton.nightcap.Keychain", "account"};

inline constexpr std::chrono::milliseconds kKeyringTimeout{15000};

class Keyring {
 public:
  virtual ~Keyring() = default;
  virtual Result<std::optional<std::string>> lookup(const KeyringSchema& schema, const std::string& key) = 0;
  virtual Result<void> store(const KeyringSchema& schema, const std::string& key, const std::string& label,
                             const std::string& secret) = 0;
  virtual Result<bool> clear(const KeyringSchema& schema, const std::string& key) = 0;
};

std::shared_ptr<Keyring> desktop_keyring();
bool keyring_built();
bool secret_service_running();
bool use_keyring(const char* setting);

std::shared_ptr<Keyring> make_timed_keyring(std::shared_ptr<Keyring> backend, std::chrono::milliseconds timeout);

}
