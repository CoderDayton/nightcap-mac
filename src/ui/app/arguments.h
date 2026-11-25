// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace nightcap::ui {

enum class Mode { kSettings, kFailure, kWarning, kMonitor, kProgress, kAlert, kInvalid };

struct Arguments {
  Mode mode = Mode::kSettings;
  std::optional<std::string> text;

  bool is_dialog() const { return mode != Mode::kSettings && mode != Mode::kInvalid; }
  bool reads_packets() const { return is_dialog() && !text.has_value(); }
};

inline constexpr int kExitOk = 0;
inline constexpr int kExitFailed = 1;

Arguments ParseArguments(std::span<const std::string_view> arguments);
Arguments ParseArguments(int argc, char** argv);

}
