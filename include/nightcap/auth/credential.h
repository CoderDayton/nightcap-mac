// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/auth/keyring.h"
#include "nightcap/base/result.h"

namespace nightcap::auth {

struct CredentialOptions {
    std::filesystem::path file;
    bool use_keyring = false;
    std::shared_ptr<Keyring> keyring;
};

class CredentialStore {
public:
    explicit CredentialStore(CredentialOptions options);

    Result<std::optional<std::string>> load();
    Result<void> save(std::string_view value);
    Result<void> clear();

private:
    bool keyring_usable() const;
    void keyring_failed();
    std::shared_ptr<Keyring> leftover_keyring() const;
    std::optional<std::string> take_from_keyring();

    std::filesystem::path file_;
    std::string key_;
    bool use_keyring_;
    std::shared_ptr<Keyring> keyring_;
    std::atomic<bool> keyring_ok_{true};
};

void set_warning_handler(void (*handler)(std::string_view));

namespace testing {
void reset_warning_state();
}

}
