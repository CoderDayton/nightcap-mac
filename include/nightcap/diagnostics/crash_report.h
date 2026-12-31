// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <signal.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/diagnostics/support_bundle.h"

namespace nightcap::diagnostics {

struct CodePlace {
    std::string library;
    std::uintptr_t offset = 0;
    std::string symbol;
};

// What the client's own layer knows about a crash. All are called from a signal handler; each may be null.
struct CrashHooks {
    // True when the client dealt with the fault, so the thread goes on.
    bool (*handled)(int signal, siginfo_t* info, void* context) = nullptr;
    // The process is about to die. Roblox's crash handler hears here, before the report, which can hang.
    void (*dying)(int signal, siginfo_t* info, void* context) = nullptr;
    // Where an address is in the client's code; nullopt for Nightcap's own.
    std::optional<CodePlace> (*locate)(std::uintptr_t address) = nullptr;
    bool (*quitting)() = nullptr;
};

// Prints the signal, the registers and the stack to the session log, then ends the process as the signal would.
void InstallCrashReport(const CrashHooks& hooks);

// Starts the process that saves a support bundle when this one fails. Nullopt without a session log.
std::optional<SupportWatch> WatchForFailure(const std::filesystem::path& program, const SessionLog& log, bool headless);

// The client ended itself: a crash in its exit handlers then comes after the player quit.
void ReportClientExit(int status) noexcept;

// Reports main's status however it returns: a failure unless `status` was set.
struct ExitReport {
    int status = 1;
    ExitReport() = default;
    ExitReport(const ExitReport&) = delete;
    ExitReport& operator=(const ExitReport&) = delete;
    ~ExitReport() { SupportWatch::ReportExit(status); }
};

}
