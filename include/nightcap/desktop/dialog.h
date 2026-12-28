// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/desktop/dialog_packets.h"
#include "nightcap/runtime/env.h"

namespace nightcap::desktop {

inline constexpr std::string_view kFailureDialogHelperVariable = "NIGHTCAP_FAILURE_DIALOG_HELPER";
inline constexpr std::string_view kDialogHelperName = "nightcap_launcher";
inline constexpr std::size_t kDialogTextBytes = 2048;
bool HasGraphicalSession(const runtime::Environment& environment);
bool DialogsEnabled(const runtime::Environment& environment);
std::string_view DialogText(std::string_view text);

enum class DialogKind { kFailure, kWarning };

struct FileQuestion {
    enum class Kind { kOpen, kOpenMany, kSave, kFolder };
    Kind kind = Kind::kOpen;
    std::string title;
    // The button that accepts; empty for the usual one.
    std::string accept;
    // A folder ends in a slash.
    std::string location;
    // As "Places (*.rbxl)".
    std::vector<std::string> types;
};

class DialogMonitor;

class DialogHelper {
public:
    static std::optional<DialogHelper> Find(const runtime::Environment& environment,
                                            std::string_view override_variable = kFailureDialogHelperVariable);

    const std::filesystem::path& program() const { return program_; }

    std::optional<pid_t> Spawn(DialogKind kind, std::string_view message,
                               const std::filesystem::path& log_folder = {}) const;
    bool Show(DialogKind kind, std::string_view message, const std::filesystem::path& log_folder = {}) const;
    std::optional<DialogMonitor> StartMonitor(std::string_view mode_flag) const;
    std::optional<std::size_t> Ask(std::string_view heading, std::string_view message,
                                   const std::vector<std::string>& buttons) const;
    // The color picked, or nothing when cancelled or stopped. "#rrggbb", or "#aarrggbb" to offer the opacity too.
    std::optional<std::string> PickColor(std::string_view color, const std::stop_token& stop) const;
    // The paths picked; none when cancelled.
    std::vector<std::string> PickFiles(const FileQuestion& question) const;

private:
    explicit DialogHelper(std::filesystem::path program) : program_(std::move(program)) {}

    std::filesystem::path program_;
};

class DialogMonitor {
public:
    DialogMonitor(DialogMonitor&& other) noexcept;
    DialogMonitor& operator=(DialogMonitor&& other) noexcept;
    DialogMonitor(const DialogMonitor&) = delete;
    DialogMonitor& operator=(const DialogMonitor&) = delete;
    ~DialogMonitor();

    int channel() const { return channel_; }
    bool Send(char kind, std::string_view payload);
    bool SendPercent(int percent);
    void Finish(char kind);
    pid_t Release();
    std::optional<int> Wait();

private:
    friend class DialogHelper;
    DialogMonitor(int channel, pid_t helper) : channel_(channel), helper_(helper) {}

    int channel_ = -1;
    pid_t helper_ = -1;
};

bool ShowFailureDialog(const runtime::Environment& environment, std::string_view message);

class WarningDialogs {
public:
    explicit WarningDialogs(std::optional<DialogHelper> helper);
    WarningDialogs(const WarningDialogs&) = delete;
    WarningDialogs& operator=(const WarningDialogs&) = delete;
    ~WarningDialogs();

    bool Show(std::string_view message);
    bool WaitUntilClosed(std::chrono::milliseconds timeout);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
