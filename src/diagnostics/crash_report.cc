// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/crash_report.h"

#include <dlfcn.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <utility>
#include <vector>

namespace nightcap::diagnostics {
namespace {

CrashHooks g_hooks;

void describe(const char* label, std::uintptr_t address) {
    const std::optional<CodePlace> place = g_hooks.locate != nullptr ? g_hooks.locate(address) : std::nullopt;
    if (!place) {
        // Host code: its file and offset, for addr2line on an unstripped build.
        Dl_info host{};
        if (dladdr(reinterpret_cast<void*>(address), &host) == 0 || host.dli_fname == nullptr) return;
        std::fprintf(stderr, "  %s 0x%lx  %s+0x%lx  %s\n", label, static_cast<unsigned long>(address), host.dli_fname,
                     static_cast<unsigned long>(address - reinterpret_cast<std::uintptr_t>(host.dli_fbase)),
                     host.dli_sname != nullptr ? host.dli_sname : "");
        return;
    }
    std::fprintf(stderr, "  %s 0x%lx  %s+0x%lx  %s\n", label, static_cast<unsigned long>(address),
                 place->library.c_str(), static_cast<unsigned long>(place->offset), place->symbol.c_str());
}

// Diagnostic only: not async-signal-safe. A signal raised while it runs (a
// heap too broken to describe the stack) ends the report.
void report_crash(int sig, siginfo_t* info, void* context) {
    static std::atomic<bool> reporting{false};
    if (reporting.exchange(true)) return;
    if (g_hooks.quitting != nullptr && g_hooks.quitting()) SupportWatch::ReportQuitting();
    SupportWatch::ReportSignal(sig);
    const auto* regs = &static_cast<ucontext_t*>(context)->uc_mcontext;
    const auto rip = static_cast<std::uintptr_t>(regs->gregs[REG_RIP]);
    const auto rsp = static_cast<std::uintptr_t>(regs->gregs[REG_RSP]);
    std::fprintf(stderr, "nightcap: signal %d, fault address %p, rip 0x%lx\n", sig, info->si_addr,
                 static_cast<unsigned long>(rip));
    std::fflush(stderr);
    describe("rip", rip);
    auto frame = static_cast<std::uintptr_t>(regs->gregs[REG_RBP]);
    for (int i = 0; i < 32 && frame % 8 == 0 && frame >= rsp && frame - rsp < (8u << 20); ++i) {
        const auto* words = reinterpret_cast<const std::uintptr_t*>(frame);
        describe("frame", words[1]);
        frame = words[0];
    }
    for (int i = 0; i < 64; ++i) describe("stack", reinterpret_cast<const std::uintptr_t*>(rsp)[i]);
    std::fflush(stderr);
}

void on_crash(int sig, siginfo_t* info, void* context) {
    const int saved_errno = errno;
    if (g_hooks.handled != nullptr && g_hooks.handled(sig, info, context)) {
        errno = saved_errno;
        return;
    }
    if (g_hooks.dying != nullptr) g_hooks.dying(sig, info, context);
    report_crash(sig, info, context);
    _exit(128 + sig);
}

// An abort, such as glibc's on a corrupt heap, is reported, then raised again
// so it still ends the process as an abort.
void on_abort(int sig, siginfo_t* info, void* context) {
    if (g_hooks.dying != nullptr) g_hooks.dying(sig, info, context);
    report_crash(sig, info, context);
    signal(sig, SIG_DFL);
    raise(sig);
}

}

void InstallCrashReport(const CrashHooks& hooks) {
    g_hooks = hooks;
    static char stack[64 * 1024];
    stack_t alt{};
    alt.ss_sp = stack;
    alt.ss_size = sizeof stack;
    sigaltstack(&alt, nullptr);
    struct sigaction action{};
    action.sa_sigaction = on_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigaction(sig, &action, nullptr);
    struct sigaction aborted{};
    aborted.sa_sigaction = on_abort;
    aborted.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGABRT, &aborted, nullptr);
}

std::optional<SupportWatch> WatchForFailure(const std::filesystem::path& program, const SessionLog& log,
                                            bool headless) {
    if (!log.active()) return std::nullopt;
    std::vector<std::string> environment;
    bool headless_set = false;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        environment.emplace_back(*entry);
        headless_set = headless_set || environment.back().starts_with("NIGHTCAP_HEADLESS=");
    }
    // Headless from config.yaml alone: the watcher must not open a crash dialog.
    if (headless && !headless_set) environment.emplace_back("NIGHTCAP_HEADLESS=1");
    Result<SupportWatch> watch =
        SupportWatch::Start({program, std::move(environment), log.path(), log.terminal_stderr()});
    if (!watch) {
        std::fprintf(stderr, "[nightcap] support bundle: %s\n", watch.error().message.c_str());
        return std::nullopt;
    }
    return std::move(*watch);
}

void ReportClientExit(int status) noexcept {
    SupportWatch::ReportQuitting();
    SupportWatch::ReportExit(status);
}

}
