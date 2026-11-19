// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_
#define NIGHTCAP_TOOLS_RUN_COOKIE_STORAGE_H_

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::run {

void install_cookie_storage(const runtime::Environment& environment, const runtime::Paths& paths);
void flush_cookie_storage();

std::vector<darwin::HttpCookie> load_cookies(const std::filesystem::path& jar_file,
                                             const std::filesystem::path& credential_file);
void write_cookies(const std::filesystem::path& jar_file, const std::filesystem::path& credential_file,
                   const std::vector<darwin::HttpCookie>& cookies,
                   std::optional<std::string>* written_credential = nullptr);

}

#endif
