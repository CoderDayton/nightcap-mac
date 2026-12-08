// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_RUN_UPDATE_H_
#define NIGHTCAP_UPDATE_RUN_UPDATE_H_

#include <string>

#include "update/core/product.h"

namespace nightcap::update {

struct RunServices {
    Progress progress;
    Path cache_dir;
};

struct RunOutcome {
    int exit_code = 0;
    std::string message;
    std::string active_payload_id;
    // The version this run made current; empty when it installed nothing.
    std::string installed_version;
};

RunOutcome RunUpdate(Product& product, const RunOptions& options, const RunServices& services);

std::chrono::milliseconds RunLockWait(const RunOptions& options);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_RUN_UPDATE_H_
