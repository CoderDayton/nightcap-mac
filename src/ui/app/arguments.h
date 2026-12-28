// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace nightcap::ui {

enum class Mode { kLauncher, kFailure, kWarning, kMonitor, kProgress, kAlert, kColor, kFiles, kInvalid };
enum class StartPage { kHome, kSettings };

struct Arguments {
    Mode mode = Mode::kLauncher;
    std::optional<std::string> text;
    StartPage page = StartPage::kHome;
    // Waits for the running game to close before the window opens.
    bool after_game = false;

    bool is_dialog() const { return mode != Mode::kLauncher && mode != Mode::kInvalid; }
    bool reads_packets() const { return is_dialog() && !text.has_value(); }
};

inline constexpr int kExitOk = 0;
inline constexpr int kExitFailed = 1;

Arguments ParseArguments(std::span<const std::string_view> arguments);
Arguments ParseArguments(int argc, char** argv);

}
