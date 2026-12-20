// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_
#define NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "account_switch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, const runtime::Paths& paths);
// The sign-in goes to `credential_file`, or the keyring entry named after it; every other cookie to `jar_file`.
darwin::CookieStore install_cookie_storage(const runtime::Environment& environment, std::filesystem::path jar_file,
                                           std::filesystem::path credential_file);
void flush_cookie_storage();
// Told, on the client's thread, each time the sign-in it saves differs from the last one.
void set_sign_in_observer(void (*observer)(SignInChange));

std::vector<darwin::HttpCookie> load_cookies(const std::filesystem::path& jar_file,
                                             const std::filesystem::path& credential_file);
void write_cookies(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                   const std::vector<darwin::HttpCookie>& cookies,
                   std::optional<std::string>* written_credential = nullptr);

}

#endif
