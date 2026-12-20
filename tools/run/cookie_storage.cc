// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cookie_storage.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "nightcap/auth/cookie_jar.h"
#include "nightcap/auth/credential.h"
#include "nightcap/auth/private_file.h"
#include "nightcap/auth/secure_string.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {
namespace {

using auth::wipe;
using darwin::HttpCookie;

bool is_credential(const HttpCookie& cookie) {
    std::string_view domain = cookie.domain;
    if (domain.starts_with('.')) domain.remove_prefix(1);
    return cookie.name == auth::kSignInCookie && (domain == "roblox.com" || domain.ends_with(".roblox.com"));
}

auth::CredentialStore& credential_store(const std::filesystem::path& file) {
    static auto* const mutex = new std::mutex;
    static auto* const stores = new std::map<std::filesystem::path, std::unique_ptr<auth::CredentialStore>>;
    const std::lock_guard lock(*mutex);
    std::unique_ptr<auth::CredentialStore>& store = (*stores)[file];
    if (store == nullptr) {
        const bool keyring = auth::use_keyring(std::getenv("NIGHTCAP_KEYRING"));
        store = std::make_unique<auth::CredentialStore>(auth::CredentialOptions{file, keyring, nullptr});
    }
    return *store;
}

void clear_credential(const std::filesystem::path& path) {
    const Result<void> cleared = credential_store(path).clear();
    if (!cleared)
        std::fprintf(stderr, "[auth] the saved sign-in could not be removed: %s\n", cleared.error().message.c_str());
}

class Writer {
public:
    void post(std::vector<HttpCookie> cookies) {
        {
            const std::lock_guard lock(mutex_);
            pending_ = std::move(cookies);
            if (!started_) {
                started_ = true;
                std::thread([this] { run(); }).detach();
            }
        }
        changed_.notify_all();
    }

    void flush() {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, std::chrono::seconds(20), [&] { return !pending_.has_value() && !writing_; });
    }

    // What it last wrote belongs to the old files.
    void use_files(std::filesystem::path jar, std::filesystem::path credential) {
        flush();
        const std::lock_guard lock(mutex_);
        jar_file = std::move(jar);
        credential_file = std::move(credential);
        if (written_credential_) wipe(*written_credential_);
        written_credential_.reset();
    }

    std::filesystem::path jar_file;
    std::filesystem::path credential_file;

private:
    void run() {
        std::unique_lock lock(mutex_);
        while (true) {
            changed_.wait(lock, [&] { return pending_.has_value(); });
            std::vector<HttpCookie> cookies = std::move(*pending_);
            pending_.reset();
            writing_ = true;
            lock.unlock();
            write_cookies(jar_file, credential_file, cookies, &written_credential_);
            for (HttpCookie& cookie : cookies) wipe(cookie.value);
            lock.lock();
            writing_ = false;
            changed_.notify_all();
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<std::vector<HttpCookie>> pending_;
    bool writing_ = false;
    bool started_ = false;
    std::optional<std::string> written_credential_;
};

Writer& writer() {
    static Writer* instance = new Writer;
    return *instance;
}

std::mutex g_sign_in_mutex;
SignInTracker g_sign_in;
std::atomic<void (*)(SignInChange)> g_sign_in_observer{nullptr};

SignInChange track_sign_in(const std::vector<HttpCookie>& cookies) {
    std::string_view value;
    for (const HttpCookie& cookie : cookies) {
        if (is_credential(cookie)) value = cookie.value;
    }
    const std::lock_guard lock(g_sign_in_mutex);
    return g_sign_in.update(value);
}

std::vector<HttpCookie> load_installed() {
    std::vector<HttpCookie> cookies = load_cookies(writer().jar_file, writer().credential_file);
    (void)track_sign_in(cookies);
    return cookies;
}

void save_installed(const std::vector<HttpCookie>& cookies) {
    const SignInChange change = track_sign_in(cookies);
    writer().post(cookies);
    const auto observer = g_sign_in_observer.load();
    if (change != SignInChange::kNone && observer != nullptr) observer(change);
}

}

std::vector<HttpCookie> load_cookies(const std::filesystem::path& jar_file,
                                     const std::filesystem::path& credential_file) {
    Result<auth::PrivateRead> stored_jar = auth::read_private_file(jar_file);
    std::string text;
    if (!stored_jar) {
        std::fprintf(stderr, "[auth] saved cookies not loaded: %s\n", stored_jar.error().message.c_str());
    } else {
        text = std::move(stored_jar->bytes);
    }
    const auth::CookieJar jar = auth::CookieJar::parse(text);
    wipe(text);

    std::vector<HttpCookie> cookies;
    std::optional<std::string> sign_in;
    bool sign_in_loaded = false;
    for (const auth::Cookie& saved : jar.cookies()) {
        HttpCookie cookie{saved.name, saved.value,  saved.domain,
                          saved.path, saved.secure, static_cast<double>(saved.expires)};
        if (is_credential(cookie)) {
            if (!sign_in_loaded) {
                sign_in_loaded = true;
                Result<std::optional<std::string>> credential = credential_store(credential_file).load();
                if (!credential) {
                    std::fprintf(stderr, "[auth] saved sign-in not loaded: %s\n", credential.error().message.c_str());
                } else if (credential->has_value()) {
                    sign_in = std::move(**credential);
                    std::fprintf(stderr, "[auth] restored the saved sign-in\n");
                }
            }
            if (!sign_in) continue;
            cookie.value = *sign_in;
        }
        cookies.push_back(std::move(cookie));
    }
    if (sign_in) wipe(*sign_in);
    return cookies;
}

void write_cookies(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                   const std::vector<HttpCookie>& cookies, std::optional<std::string>* written_credential) {
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    std::vector<auth::Cookie> entries;
    const HttpCookie* credential = nullptr;
    for (const HttpCookie& cookie : cookies) {
        if (is_credential(cookie)) credential = &cookie;
        entries.push_back(
            {cookie.name, cookie.value, cookie.domain, cookie.path, false, cookie.secure,
             static_cast<std::int64_t>(cookie.expires)});
    }
    std::string value = credential != nullptr ? credential->value : std::string();
    if (written_credential == nullptr || *written_credential != value) {
        bool stored = true;
        if (value.empty()) {
            clear_credential(credential_file);
        } else if (const Result<void> saved = credential_store(credential_file).save(value); !saved) {
            std::fprintf(stderr, "[auth] the sign-in was not saved: %s\n", saved.error().message.c_str());
            stored = false;
        }
        if (written_credential != nullptr) {
            if (written_credential->has_value()) wipe(**written_credential);
            *written_credential = stored ? std::optional<std::string>(value) : std::nullopt;
        }
    }
    wipe(value);
    auth::CookieJar jar;
    jar.replace(std::move(entries), now);
    std::string json = jar.serialize();
    if (const Result<void> written = auth::write_private_file(jar_file, json); !written) {
        std::fprintf(stderr, "[auth] could not save cookies: %s\n", written.error().message.c_str());
    }
    wipe(json);
}

darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, const runtime::Paths& paths) {
    return install_cookie_storage(environment, paths.cookie_jar_file(), paths.cookie_file());
}

darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, std::filesystem::path jar_file,
                                           std::filesystem::path credential_file) {
    writer().use_files(std::move(jar_file), std::move(credential_file));
    {
        const std::lock_guard lock(g_sign_in_mutex);
        g_sign_in = SignInTracker();
    }
    static auto* warnings = new desktop::WarningDialogs(desktop::DialogHelper::Find(environment));
    auth::set_warning_handler([](std::string_view message) { (void)warnings->Show(message); });
    const darwin::CookieStore store{load_installed, save_installed};
    darwin::set_cookie_store(store);
    return store;
}

void flush_cookie_storage() { writer().flush(); }

void set_sign_in_observer(void (*observer)(SignInChange)) { g_sign_in_observer = observer; }

}
