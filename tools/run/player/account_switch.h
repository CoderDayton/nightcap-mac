// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace nightcap::run {

enum class SignInChange { kNone, kSignedOut, kSignedIn, kFirstSignIn };

// Follows the sign-in cookie by hash, never keeping its value. The first update only records it.
class SignInTracker {
public:
    // `sign_in` is the cookie's value, empty when signed out.
    SignInChange update(std::string_view sign_in);

private:
    std::optional<std::size_t> last_;
    bool seen_ = false;
    bool changed_ = false;
};

// Who the client says is signed in, from its appStorage.json. The account blob signs in by itself, so only its
// hash is kept.
struct SavedAccount {
    std::string user_id;
    std::size_t blob = 0;
    bool operator==(const SavedAccount&) const = default;
};

std::optional<SavedAccount> read_saved_account(const std::filesystem::path& app_storage);

// True once the file names a signed-in account other than `before`. A refreshed cookie for the same account never
// changes it.
bool wait_for_new_account(const std::filesystem::path& app_storage, const SavedAccount& before,
                          std::chrono::milliseconds timeout, std::chrono::milliseconds interval);

struct AccountWatchTiming {
    std::chrono::milliseconds wait;
    std::chrono::milliseconds check;
    std::chrono::milliseconds sign_out_grace;
};

// The client rebuilds its 3D view in place on every sign-in, sign-out and switch, and a second rebuild in one
// process can crash the graphics driver. So the process restarts instead: after a sign-out, and after a sign-in
// once the client has saved the new account, so its account switcher still lists every account. A switch may
// clear the old sign-in first, so a sign-out waits `sign_out_grace` for a sign-in before it restarts signed out.
// The first sign-in of a signed-out start is that process's first rebuild, and is left alone.
class AccountWatch {
public:
    AccountWatch(std::filesystem::path app_storage, std::function<void()> restart, AccountWatchTiming timing);
    // Waits for a check in progress.
    ~AccountWatch();

    void on_change(SignInChange change);

private:
    void restart_once(const char* why);
    void check(bool signed_out, SavedAccount before);

    const std::filesystem::path app_storage_;
    const std::function<void()> restart_;
    const AccountWatchTiming timing_;
    std::mutex mutex_;
    std::condition_variable signed_in_;
    SavedAccount account_;
    std::thread checker_;
    bool checking_ = false;
    bool signing_out_ = false;
    bool signed_in_again_ = false;
    std::atomic<bool> restarted_{false};
};

// Watches the sign-ins the cookie storage saves, for the rest of the process.
void restart_on_account_change(const std::filesystem::path& app_storage, void (*restart)());

}
