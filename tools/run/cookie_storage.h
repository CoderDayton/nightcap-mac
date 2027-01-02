// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_
#define NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"
#include "player/account_switch.h"

namespace nightcap::run {

darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, const runtime::Paths& paths);
// The sign-in goes to `credential_file`, or the keyring entry named after it; every other cookie to `jar_file`.
// `shared` is for files that several processes keep open at once: each then saves only its own changes.
darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, std::filesystem::path jar_file,
                                           std::filesystem::path credential_file, bool shared = false);
void flush_cookie_storage();
// Told, on the client's thread, each time the sign-in it saves differs from the last one.
void set_sign_in_observer(void (*observer)(SignInChange));

// `unread` gets a saved sign-in whose value can't be had now, as from a locked keyring. Saving with it leaves that one
// alone unless `cookies` has a newer one.
std::vector<darwin::HttpCookie> load_cookies(const std::filesystem::path& jar_file,
                                             const std::filesystem::path& credential_file,
                                             std::vector<darwin::HttpCookie>* unread = nullptr);
void write_cookies(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                   const std::vector<darwin::HttpCookie>& cookies,
                   std::optional<std::string>* written_credential = nullptr,
                   const std::vector<darwin::HttpCookie>& unread = {});
// Saves only the differences between `before` and `now`, under a lock. Another process's newer value wins.
void write_cookie_changes(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                          const std::vector<darwin::HttpCookie>& before, const std::vector<darwin::HttpCookie>& now);

}

#endif
