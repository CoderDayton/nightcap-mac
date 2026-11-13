// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "cookie_storage.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/failure_dialog.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/roblox_cookie_jar.h"
#include "nightcap/runtime/roblox_cookie_store.h"

namespace nightcap::run {
namespace {

using darwin::HttpCookie;
using runtime::kRobloxCredentialCookie;

void wipe(std::string& value) { std::fill(value.begin(), value.end(), '\0'); }

bool is_credential(const HttpCookie& cookie) {
  std::string_view domain = cookie.domain;
  if (domain.starts_with('.')) domain.remove_prefix(1);
  return cookie.name == kRobloxCredentialCookie && (domain == "roblox.com" || domain.ends_with(".roblox.com"));
}

std::string credential_value(runtime::StoredCookie stored) {
  constexpr std::string_view prefix = ".ROBLOSECURITY=";
  std::string_view text(stored.value);
  if (text.starts_with(prefix)) text.remove_prefix(prefix.size());
  std::string value(text.substr(0, text.find_first_of(";\r\n")));
  wipe(stored.value);
  return value;
}

void clear_credential(const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::remove(path, error);
  if (error) std::fprintf(stderr, "[auth] the saved sign-in could not be removed: %s\n", error.message().c_str());
  const auto secrets = runtime::OpenRobloxSecretStore();
  if (!secrets->enabled()) return;
  (void)secrets->Clear(path);
  runtime::StoredCookie left = secrets->Load(path);
  if (left.status == runtime::StoredCookieStatus::kFound) {
    std::fprintf(stderr, "[auth] the keyring sign-in could not be removed\n");
  }
  wipe(left.value);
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

std::vector<HttpCookie> load_installed() { return load_cookies(writer().jar_file, writer().credential_file); }

void save_installed(const std::vector<HttpCookie>& cookies) { writer().post(cookies); }

}

std::vector<HttpCookie> load_cookies(const std::filesystem::path& jar_file,
                                     const std::filesystem::path& credential_file) {
  runtime::StoredCookie stored_jar = runtime::ReadRobloxCookieFile(jar_file);
  if (stored_jar.status == runtime::StoredCookieStatus::kUnavailable) {
    std::fprintf(stderr, "[auth] saved cookies not loaded: %s\n", stored_jar.error.c_str());
  }
  const runtime::RobloxCookieJar jar = runtime::RobloxCookieJar::Parse(stored_jar.value);
  wipe(stored_jar.value);

  std::vector<HttpCookie> cookies;
  for (const runtime::RobloxCookieJar::Cookie& saved : jar.cookies()) {
    HttpCookie cookie{saved.name, saved.value, saved.domain, saved.path, saved.secure, static_cast<double>(saved.expires)};
    if (is_credential(cookie)) {
      const auto secrets = runtime::OpenRobloxSecretStore();
      runtime::StoredCookie credential = runtime::LoadManagedRobloxCookie(credential_file, *secrets);
      if (credential.status != runtime::StoredCookieStatus::kFound) {
        if (!credential.error.empty()) std::fprintf(stderr, "[auth] saved sign-in not loaded: %s\n", credential.error.c_str());
        continue;
      }
      cookie.value = credential_value(std::move(credential));
      if (cookie.value.empty()) continue;
      std::fprintf(stderr, "[auth] restored the saved sign-in\n");
    }
    cookies.push_back(std::move(cookie));
  }
  return cookies;
}

void write_cookies(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                   const std::vector<HttpCookie>& cookies, std::optional<std::string>* written_credential) {
  const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
  std::vector<runtime::RobloxCookieJar::Cookie> entries;
  const HttpCookie* credential = nullptr;
  for (const HttpCookie& cookie : cookies) {
    if (is_credential(cookie)) credential = &cookie;
    entries.push_back({cookie.name, cookie.value, cookie.domain, cookie.path, false, cookie.secure,
                       static_cast<std::int64_t>(cookie.expires)});
  }
  const std::string value = credential != nullptr ? credential->value : std::string();
  if (written_credential == nullptr || *written_credential != value) {
    const bool stored = credential != nullptr ? runtime::PersistRobloxCookie(credential_file, value)
                                              : (clear_credential(credential_file), true);
    if (written_credential != nullptr) {
      if (written_credential->has_value()) wipe(**written_credential);
      *written_credential = stored ? std::optional<std::string>(value) : std::nullopt;
    }
  }
  runtime::RobloxCookieJar jar;
  jar.Replace(std::move(entries), now);
  std::string json = jar.Serialize();
  if (!runtime::WriteRobloxCookieJarFile(jar_file, json)) {
    std::fprintf(stderr, "[auth] could not save cookies to %s\n", jar_file.c_str());
  }
  wipe(json);
}

void install_cookie_storage() {
  const runtime::Paths paths = runtime::Paths::FromEnvironment(runtime::ProcessEnvironment());
  writer().jar_file = paths.cookie_jar_file();
  writer().credential_file = paths.cookie_file();
  runtime::SetRobloxCookieWarningHandler([](std::string_view message) {
    std::thread([text = std::string(message)] { (void)runtime::ShowWarningDialog(runtime::ProcessEnvironment(), text); })
        .detach();
  });
  darwin::set_cookie_store({load_installed, save_installed});
}

void flush_cookie_storage() { writer().flush(); }

}
