// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"

namespace nightcap::network {

// The distro's CA bundle: SSL_CERT_FILE, OpenSSL's default, then the usual
// paths. Empty when none exists.
std::filesystem::path system_ca_bundle(const runtime::Environment& environment);

// Writes the file Roblox reads in place of its own CAs: the system bundle
// (none when empty), then the certificates in the user's PEM file that it
// lacks. Keys and other text in the user's file are left out. Returns the
// number of the user's certificates added.
Result<int> build_client_bundle(const std::filesystem::path& source, const std::filesystem::path& system,
                                const std::filesystem::path& bundle);

}
