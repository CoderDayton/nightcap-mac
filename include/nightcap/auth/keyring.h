// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::auth {

struct KeyringSchema {
    std::string name;
    std::string attribute;
    // A locked item's unlock prompt gets kUnlockTimeout. The client's keychain reads run on its own threads, so they
    // keep kKeyringTimeout.
    bool waits_for_unlock = false;
};

inline const KeyringSchema kCookieSchema{"io.github.CoderDayton.nightcap.Cookie", "profile", true};
inline const KeyringSchema kKeychainSchema{"io.github.CoderDayton.nightcap.Keychain", "account"};

inline constexpr std::chrono::milliseconds kKeyringTimeout{15000};
// Reading a locked item shows the keyring's unlock prompt, and typing a password takes longer than kKeyringTimeout.
inline constexpr std::chrono::milliseconds kUnlockTimeout{120000};
inline constexpr std::string_view kKeyringLocked = "the keyring is locked";

class Keyring {
public:
    virtual ~Keyring() = default;
    virtual Result<std::optional<std::string>> lookup(const KeyringSchema& schema, const std::string& key) = 0;
    // True when the item is there but locked. Never prompts.
    virtual Result<bool> locked(const KeyringSchema& schema, const std::string& key) = 0;
    virtual Result<void> store(const KeyringSchema& schema, const std::string& key, const std::string& label,
                               const std::string& secret) = 0;
    virtual Result<bool> clear(const KeyringSchema& schema, const std::string& key) = 0;
};

std::shared_ptr<Keyring> desktop_keyring();
bool keyring_built();
bool secret_service_running();
// Running right now. secret_service_running() also counts a service D-Bus would start on demand. Both
// count the Secret portal's file keyring, which libsecret uses in a Flatpak or Snap.
bool secret_service_active();
bool use_keyring(const char* setting);

// Once the user leaves the keyring locked, every call fails with kKeyringLocked rather than prompting again.
std::shared_ptr<Keyring> make_timed_keyring(std::shared_ptr<Keyring> backend, std::chrono::milliseconds timeout,
                                            std::chrono::milliseconds unlock_timeout = kUnlockTimeout);

}
