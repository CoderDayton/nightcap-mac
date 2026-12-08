// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_ATOMIC_FILE_H_
#define NIGHTCAP_UPDATE_ATOMIC_FILE_H_

#include <sys/types.h>

#include <string>
#include <string_view>

#include "update/io/util.h"

namespace nightcap::update {

struct AtomicWriteOptions {
    mode_t mode = 0644;
    std::string temp_prefix = ".manifest-";
};

Result<void> WriteFileAtomic(const Path& target, std::string_view bytes, const AtomicWriteOptions& options = {});

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_ATOMIC_FILE_H_
