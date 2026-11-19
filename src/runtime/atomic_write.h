// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <functional>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::runtime {

enum class WriteStage { kCreated, kHalfWritten, kWritten, kSynced, kRenamed };

using StopAt = std::function<bool(WriteStage)>;

Result<void> AtomicWritePrivateStoppingAt(const std::filesystem::path& target, std::string_view contents,
                                          const StopAt& stop_at);

}
