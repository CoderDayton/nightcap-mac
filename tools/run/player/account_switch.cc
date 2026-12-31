// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/account_switch.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <utility>

#include <nlohmann/json.hpp>

#include "cookie_storage.h"

namespace nightcap::run {
namespace {

// The client saves the new account just after the cookie; the restart only has to come before the next rebuild.
constexpr AccountWatchTiming kClientTiming{
    std::chrono::seconds(10), std::chrono::milliseconds(50), std::chrono::seconds(2)};

std::string text_of(const nlohmann::json& storage, const char* key) {
    const auto found = storage.find(key);
    return found != storage.end() && found->is_string() ? found->get<std::string>() : std::string();
}

AccountWatch* g_watch = nullptr;

}

SignInChange SignInTracker::update(std::string_view sign_in) {
    const std::optional<std::size_t> now =
        sign_in.empty() ? std::nullopt : std::optional(std::hash<std::string_view>{}(sign_in));
    if (!std::exchange(seen_, true) || now == last_) {
        last_ = now;
        return SignInChange::kNone;
    }
    const bool first_sign_in = !changed_ && !last_.has_value();
    last_ = now;
    changed_ = true;
    if (!now) return SignInChange::kSignedOut;
    return first_sign_in ? SignInChange::kFirstSignIn : SignInChange::kSignedIn;
}

std::optional<SavedAccount> read_saved_account(const std::filesystem::path& app_storage) {
    std::ifstream file(app_storage, std::ios::binary);
    if (!file) return std::nullopt;
    std::stringstream text;
    text << file.rdbuf();
    const nlohmann::json storage = nlohmann::json::parse(text.str(), nullptr, false);
    if (!storage.is_object()) return std::nullopt;
    const std::string blob = text_of(storage, "AccountBlob");
    return SavedAccount{text_of(storage, "UserId"), blob.empty() ? 0 : std::hash<std::string>{}(blob)};
}

bool wait_for_new_account(const std::filesystem::path& app_storage, const SavedAccount& before,
                          std::chrono::milliseconds timeout, std::chrono::milliseconds interval) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const std::optional<SavedAccount> now = read_saved_account(app_storage);
        if (now && !now->user_id.empty() && now->blob != 0 && *now != before) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(interval);
    }
}

AccountWatch::AccountWatch(std::filesystem::path app_storage, std::function<void()> restart, AccountWatchTiming timing)
    : app_storage_(std::move(app_storage)), restart_(std::move(restart)), timing_(timing) {
    account_ = read_saved_account(app_storage_).value_or(SavedAccount{});
}

AccountWatch::~AccountWatch() {
    if (checker_.joinable()) checker_.join();
}

void AccountWatch::restart_once(const char* why) {
    if (restarted_.exchange(true)) return;
    std::fprintf(stderr, "[auth] %s; restarting so the client starts fresh\n", why);
    restart_();
}

void AccountWatch::on_change(SignInChange change) {
    if (change != SignInChange::kSignedOut && change != SignInChange::kSignedIn) return;
    const std::lock_guard lock(mutex_);
    if (restarted_) return;
    if (checking_) {
        if (change == SignInChange::kSignedIn && signing_out_) {
            signed_in_again_ = true;
            signed_in_.notify_all();
        }
        return;
    }
    // Not checking, so a thread left from the last check has finished.
    if (checker_.joinable()) checker_.join();
    checking_ = true;
    signing_out_ = change == SignInChange::kSignedOut;
    signed_in_again_ = false;
    checker_ = std::thread(&AccountWatch::check, this, signing_out_, account_);
}

void AccountWatch::check(bool signed_out, SavedAccount before) {
    std::unique_lock lock(mutex_);
    if (signed_out && !signed_in_.wait_for(lock, timing_.sign_out_grace, [this] { return signed_in_again_; })) {
        checking_ = false;
        lock.unlock();
        return restart_once("signed out");
    }
    lock.unlock();
    const bool switched = wait_for_new_account(app_storage_, before, timing_.wait, timing_.check);
    // After a sign-out the view was already rebuilt once, so even an account the client never saved restarts.
    if (switched || signed_out) {
        restart_once(switched ? "signed in to another account" : "signed in again, but the client never saved it");
    }
    lock.lock();
    // The same account with a refreshed cookie: the next change is measured from here.
    if (!switched && !signed_out) account_ = read_saved_account(app_storage_).value_or(account_);
    checking_ = false;
    signing_out_ = false;
}

void restart_on_account_change(const std::filesystem::path& app_storage, void (*restart)()) {
    g_watch = new AccountWatch(app_storage, restart, kClientTiming);
    set_sign_in_observer([](SignInChange change) { g_watch->on_change(change); });
}

}
