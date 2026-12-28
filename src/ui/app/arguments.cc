// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/arguments.h"

#include <vector>

namespace nightcap::ui {
namespace {

Arguments OneShot(Mode mode, std::span<const std::string_view> rest) {
    if (rest.size() > 1) return {Mode::kInvalid, std::nullopt};
    if (rest.empty()) return {mode, std::nullopt};
    return {mode, std::string(rest.front())};
}

}

Arguments ParseArguments(std::span<const std::string_view> arguments) {
    if (arguments.empty()) return {};
    const std::string_view flag = arguments.front();
    const std::span<const std::string_view> rest = arguments.subspan(1);
    if (flag == "--message") return OneShot(Mode::kFailure, rest);
    if (flag == "--warning") return OneShot(Mode::kWarning, rest);
    if (flag == "--monitor" && rest.empty()) return {Mode::kMonitor, std::nullopt};
    if (flag == "--progress-monitor" && rest.empty()) return {Mode::kProgress, std::nullopt};
    if (flag == "--alert" && rest.empty()) return {Mode::kAlert, std::nullopt};
    if (flag == "--color" && rest.empty()) return {Mode::kColor, std::nullopt};
    if (flag == "--files" && rest.empty()) return {Mode::kFiles, std::nullopt};
    if (flag == "--after-game" && rest.empty()) return {Mode::kLauncher, std::nullopt, StartPage::kHome, true};
    if (flag == "--page" && rest.size() == 1 && (rest.front() == "home" || rest.front() == "settings")) {
        return {Mode::kLauncher, std::nullopt, rest.front() == "home" ? StartPage::kHome : StartPage::kSettings};
    }
    return {Mode::kInvalid, std::nullopt};
}

Arguments ParseArguments(int argc, char** argv) {
    std::vector<std::string_view> arguments;
    for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
    return ParseArguments(arguments);
}

}
