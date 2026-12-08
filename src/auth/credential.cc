// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/credential.h"

#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <mutex>
#include <system_error>
#include <utility>

#include "nightcap/auth/private_file.h"
#include "nightcap/auth/secure_string.h"

namespace nightcap::auth {
namespace {

constexpr std::string_view kPrefix = ".ROBLOSECURITY=";
constexpr std::string_view kLabel = "Nightcap Roblox session";
constexpr std::string_view kUnsafeFile =
    "The Roblox session could not be saved: the saved sign-in file is unsafe or unreadable.";
constexpr std::string_view kStaleFile =
    "The Roblox session is in the keyring, but the old sign-in file could not be removed.";
constexpr std::string_view kNotSaved = "The Roblox session could not be saved. You may need to sign in again.";
constexpr std::string_view kLocked =
    "Your keyring is locked, so Nightcap couldn't read your saved Roblox sign-in. Unlock the keyring and "
    "restart Nightcap, or sign in again.";
constexpr std::string_view kFileFallback =
    "The keyring is unavailable, so the Roblox session is saved in Nightcap's private file instead.";

struct WarningState {
    std::mutex mutex;
    void (*handler)(std::string_view) = nullptr;
    bool delivered = false;
};

WarningState& warning_state() {
    static WarningState state;
    return state;
}

void warn(std::string_view message) {
    WarningState& state = warning_state();
    void (*handler)(std::string_view) = nullptr;
    {
        const std::lock_guard lock(state.mutex);
        std::fprintf(stderr, "[auth] %.*s\n", static_cast<int>(message.size()), message.data());
        if (!state.delivered) {
            state.delivered = true;
            handler = state.handler;
        }
    }
    if (handler != nullptr) handler(message);
}

std::string_view without_prefix(std::string_view text) {
    if (text.starts_with(kPrefix)) text.remove_prefix(kPrefix.size());
    return text;
}

std::optional<std::string> normalize(std::string& raw) {
    std::string_view text = without_prefix(raw);
    text = text.substr(0, text.find_first_of(";\r\n"));
    std::optional<std::string> value;
    if (!text.empty()) value.emplace(text);
    wipe(raw);
    return value;
}

bool valid_value(std::string_view value) {
    if (value.empty() || value.size() > kPrivateFileLimit) return false;
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x21 || byte > 0x7e || c == ';') return false;
    }
    return true;
}

std::filesystem::path normal_file(const std::filesystem::path& file) {
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(file, error);
    return (error ? file : absolute).lexically_normal();
}

}

void testing::reset_warning_state() {
    WarningState& state = warning_state();
    const std::lock_guard lock(state.mutex);
    state.delivered = false;
}

void set_warning_handler(void (*handler)(std::string_view)) {
    WarningState& state = warning_state();
    const std::lock_guard lock(state.mutex);
    state.handler = handler;
}

CredentialStore::CredentialStore(CredentialOptions options)
    : file_(normal_file(options.file)),
      key_(file_.string()),
      use_keyring_(options.use_keyring),
      keyring_(std::move(options.keyring)) {
    if (use_keyring_ && keyring_ == nullptr) keyring_ = desktop_keyring();
}

bool CredentialStore::keyring_usable() const { return use_keyring_ && keyring_ != nullptr && keyring_ok_.load(); }

void CredentialStore::keyring_failed() { keyring_ok_.store(false); }

// With the keyring off, a sign-in it still holds from when it was on. Only an unlocked one is touched, so this never
// shows an unlock prompt or starts a keyring that isn't running.
std::shared_ptr<Keyring> CredentialStore::leftover_keyring() const {
    if (keyring_ != nullptr) return keyring_;
    return keyring_built() && secret_service_active() ? desktop_keyring() : nullptr;
}

std::optional<std::string> CredentialStore::take_from_keyring() {
    const std::shared_ptr<Keyring> keyring = leftover_keyring();
    if (keyring == nullptr) return std::nullopt;
    const Result<bool> locked = keyring->locked(kCookieSchema, key_);
    if (!locked || *locked) return std::nullopt;
    Result<std::optional<std::string>> found = keyring->lookup(kCookieSchema, key_);
    if (!found || !found->has_value()) return std::nullopt;
    std::optional<std::string> value = normalize(**found);
    if (!value) return value;
    std::string stored = std::string(kPrefix) + *value + '\n';
    const Result<void> written = write_private_file(file_, stored);
    wipe(stored);
    if (!written) {
        std::fprintf(stderr, "[auth] the keyring sign-in stays there: %s\n", written.error().message.c_str());
        return value;
    }
    if (const Result<bool> cleared = keyring->clear(kCookieSchema, key_); !cleared) {
        std::fprintf(stderr, "[auth] the keyring copy of the sign-in was not removed: %s\n",
                     cleared.error().message.c_str());
    }
    std::fprintf(stderr, "[auth] moved the saved sign-in from the keyring into Nightcap's private file\n");
    return value;
}

Result<std::optional<std::string>> CredentialStore::load() {
    Result<PrivateRead> read = read_private_file(file_);
    if (!read) return fail("the saved sign-in could not be read: " + read.error().message);
    std::string raw;
    if (read->outcome == ReadOutcome::kFound) {
        raw = std::move(read->bytes);
    } else if (keyring_usable()) {
        Result<std::optional<std::string>> found = keyring_->lookup(kCookieSchema, key_);
        if (!found) {
            keyring_failed();
            if (found.error().message == kKeyringLocked) warn(kLocked);
            return fail("the keyring sign-in could not be read: " + found.error().message);
        }
        if (!found->has_value()) return std::optional<std::string>();
        raw = std::move(**found);
    } else if (!use_keyring_) {
        return take_from_keyring();
    } else {
        return std::optional<std::string>();
    }
    return normalize(raw);
}

Result<void> CredentialStore::save(std::string_view value) {
    const std::string_view bare = without_prefix(value);
    if (!valid_value(bare)) return fail("the Roblox session value is not valid");

    Result<PrivateRead> current = read_private_file(file_);
    if (!current) {
        warn(kUnsafeFile);
        return fail(current.error().message);
    }

    std::string stored;
    stored.reserve(kPrefix.size() + bare.size() + 1);
    stored.append(kPrefix);
    stored.append(bare);
    const auto finish = [&](Result<void> outcome) {
        wipe(stored);
        wipe(current->bytes);
        return outcome;
    };

    if (keyring_usable()) {
        const Result<void> put = keyring_->store(kCookieSchema, key_, std::string(kLabel), stored);
        if (put) {
            if (current->outcome != ReadOutcome::kFound) return finish({});
            const Result<bool> removed = remove_private_file_if(file_, current->bytes);
            if (removed && *removed) return finish({});
            warn(kStaleFile);
            return finish(
                fail(removed ? file_.string() + ": changed before it could be removed" : removed.error().message));
        }
        keyring_failed();
        std::fprintf(stderr, "[auth] %s\n", put.error().message.c_str());
    }

    stored.push_back('\n');
    const Result<void> written = write_private_file(file_, stored);
    if (!written) {
        warn(kNotSaved);
        return finish(fail(written.error().message));
    }
    if (use_keyring_) warn(kFileFallback);
    return finish({});
}

Result<void> CredentialStore::clear() {
    if (::unlink(file_.c_str()) != 0 && errno != ENOENT) {
        return fail(file_.string() + ": cannot remove: " + std::error_code(errno, std::generic_category()).message());
    }
    if (!use_keyring_) {
        if (const std::shared_ptr<Keyring> keyring = leftover_keyring()) {
            if (const Result<bool> locked = keyring->locked(kCookieSchema, key_); locked && !*locked) {
                (void)keyring->clear(kCookieSchema, key_);
            }
        }
        return {};
    }
    if (keyring_ == nullptr) return {};
    const Result<bool> cleared = keyring_->clear(kCookieSchema, key_);
    if (!cleared) {
        keyring_failed();
        return fail("the keyring sign-in could not be removed: " + cleared.error().message);
    }
    Result<std::optional<std::string>> left = keyring_->lookup(kCookieSchema, key_);
    if (!left) {
        keyring_failed();
        return fail("the keyring sign-in could not be checked: " + left.error().message);
    }
    if (left->has_value()) {
        wipe(**left);
        return fail("the keyring still holds the Roblox session");
    }
    return {};
}

}
