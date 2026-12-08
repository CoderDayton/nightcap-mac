// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/running_game.h"

#include <algorithm>
#include <string>
#include <thread>
#include <utility>

#include "nightcap/instance/instance_lock.h"

namespace nightcap::instance {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kProbeTimeout = std::chrono::milliseconds(250);
constexpr auto kLockPoll = std::chrono::milliseconds(50);
constexpr auto kRestartPoll = std::chrono::milliseconds(200);
constexpr char kUnreachable[] = "Nightcap is running where Settings cannot reach it";

std::string whole_seconds(std::chrono::milliseconds timeout) {
    return std::to_string(std::chrono::ceil<std::chrono::seconds>(timeout).count());
}

Result<void> quit_and_wait(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    NIGHTCAP_TRY_VOID(request_quit(dir));
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        NIGHTCAP_TRY(held, lock_held(dir.lock_path()));
        if (!held) return {};
        const auto now = Clock::now();
        if (now >= deadline) {
            return fail("Nightcap did not close within " + whole_seconds(timeout) +
                        " seconds. If it closes later, start it again");
        }
        std::this_thread::sleep_for(std::min<Clock::duration>(kLockPoll, deadline - now));
    }
}

}

GameProbe probe_game(const InstanceDir& dir) {
    const Result<bool> held = lock_held(dir.lock_path());
    if (!held || !*held) return GameProbe{};
    Result<RunningDescription> description = describe(dir, kProbeTimeout);
    if (!description) return GameProbe{GameState::kUnreachable, std::nullopt};
    return GameProbe{GameState::kRunning, std::move(*description)};
}

Result<void> stop_game(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    const GameProbe probe = probe_game(dir);
    if (probe.state == GameState::kNotRunning) return {};
    if (probe.state == GameState::kUnreachable) return fail(kUnreachable);
    return quit_and_wait(dir, timeout);
}

Result<void> restart_game(const InstanceDir& dir, std::chrono::milliseconds timeout) {
    const GameProbe probe = probe_game(dir);
    if (probe.state == GameState::kNotRunning) return fail("Nightcap is not running");
    if (probe.state == GameState::kUnreachable || !probe.description) return fail(kUnreachable);
    const pid_t old_pid = probe.description->pid;
    NIGHTCAP_TRY_VOID(request_restart(dir));
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        const auto now = Clock::now();
        if (now >= deadline) return fail("Nightcap did not come back within " + whole_seconds(timeout) + " seconds");
        std::this_thread::sleep_for(std::min<Clock::duration>(kRestartPoll, deadline - now));
        const Result<RunningDescription> current = describe(dir, kProbeTimeout);
        if (current && current->pid != old_pid) return {};
    }
}

void wait_for_game_end(const InstanceDir& dir, std::chrono::milliseconds poll, int quiet_polls) {
    for (int quiet = 0; quiet < quiet_polls;) {
        std::this_thread::sleep_for(poll);
        const Result<bool> held = lock_held(dir.lock_path());
        // A lock that can't be read counts as free: the waiter must not outlive the game for good.
        quiet = !held || !*held ? quiet + 1 : 0;
    }
}

}
