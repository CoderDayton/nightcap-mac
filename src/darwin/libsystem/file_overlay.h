// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_FILE_OVERLAY_H_
#define NIGHTCAP_DARWIN_FILE_OVERLAY_H_

#include <string>

namespace nightcap::darwin {

// The host path a read of `path` opens: an overlay's file when one covers
// `path`, else `path` itself. `storage` holds a returned overlay path.
const char* overlay_read_path(const char* path, std::string& storage);

}  // namespace nightcap::darwin

#endif  // NIGHTCAP_DARWIN_FILE_OVERLAY_H_
