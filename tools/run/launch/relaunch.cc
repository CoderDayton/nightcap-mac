// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/relaunch.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <utility>

#include "nightcap/darwin/appkit.h"
#include "nightcap/instance/install.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/perf/launch_performance.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/launch_options.h"
#include "nightcap/runtime/process/quit.h"

namespace nightcap::run {
namespace {

std::vector<std::string> g_launch_environment;
nightcap::instance::LaunchCommand g_this_launch;

bool g_relaunch_pending = false;

bool g_launch_wrapped = false;
int g_launch_supervisor = -1;
std::vector<std::string> g_wrapped_arguments;
std::vector<char*> g_wrapped_argv;
std::atomic<bool> g_restarting{false};

}

void take_launch_handoff(int& argc, char**& argv) {
    namespace rt = nightcap::runtime;
    g_launch_wrapped = std::getenv(rt::kLaunchWrappedVariable) != nullptr;
    if (g_launch_wrapped) {
        if (const char* fd = std::getenv(rt::kLaunchSupervisorVariable)) {
            int value = -1;
            std::from_chars(fd, fd + std::strlen(fd), value);
            if (value > 2 && ::fcntl(value, F_SETFD, FD_CLOEXEC) == 0) g_launch_supervisor = value;
        }
        const char* text = std::getenv(rt::kLaunchArgumentsVariable);
        if (text != nullptr) {
            g_wrapped_arguments.emplace_back(argv[0]);
            for (std::string& argument : rt::DecodePendingJoin(text))
                g_wrapped_arguments.push_back(std::move(argument));
            // Words the wrapper puts after %command% follow the handed-over arguments.
            for (int index = 1; index < argc; ++index) g_wrapped_arguments.emplace_back(argv[index]);
            for (std::string& argument : g_wrapped_arguments) g_wrapped_argv.push_back(argument.data());
            g_wrapped_argv.push_back(nullptr);
            argc = static_cast<int>(g_wrapped_arguments.size());
            argv = g_wrapped_argv.data();
        }
    }
    unsetenv(rt::kLaunchWrappedVariable);
    unsetenv(rt::kLaunchSupervisorVariable);
    unsetenv(rt::kLaunchArgumentsVariable);
}

namespace {

// A wrapper such as gamescope ends what its game leaves behind, so the Nightcap outside it runs the restart.
bool restart_outside_wrapper(const std::vector<std::string>& arguments) {
    if (g_launch_supervisor < 0) return false;
    std::string message = nightcap::runtime::EncodePendingJoin(arguments);
    if (message.empty() && !arguments.empty()) return false;
    message.push_back('\0');
    for (std::size_t sent = 0; sent < message.size();) {
        // A socket, so an outer Nightcap that is gone is an error here rather than a SIGPIPE that ends the game.
        const ssize_t n = ::send(g_launch_supervisor, message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

// A Nightcap started from this one applies its own CPU limit, so it gets the CPUs from before this one's.
nightcap::Result<void> spawn_with_cpus_before_limit(const nightcap::instance::LaunchCommand& command) {
    nightcap::Result<void> started;
    nightcap::perf::WithCpusBeforeLimit([&] { started = nightcap::instance::spawn_after_exit(command); });
    return started;
}

void open_after_exit(std::string link) {
    if (restart_outside_wrapper({link})) return;
    const std::string self = self_program();
    std::fflush(nullptr);
    const nightcap::Result<void> started =
        spawn_with_cpus_before_limit({self, {self, std::move(link)}, g_launch_environment, {}});
    if (!started) {
        std::fprintf(stderr, "nightcap: cannot restart for the join link: %s\n", started.error().message.c_str());
    }
}

}

void quit_app() {
    nightcap::runtime::QuitClient([] { nightcap::darwin::request_app_quit(); });
}

nightcap::Result<void> restart_self() {
    if (g_restarting.exchange(true)) return {};
    const std::vector<std::string> arguments(
        g_this_launch.arguments.begin() + std::min<std::ptrdiff_t>(1, std::ssize(g_this_launch.arguments)),
        g_this_launch.arguments.end());
    const nightcap::Result<void> started =
        restart_outside_wrapper(arguments) ? nightcap::Result<void>{} : spawn_with_cpus_before_limit(g_this_launch);
    if (!started) {
        std::fprintf(stderr, "[nightcap] cannot restart: %s\n", started.error().message.c_str());
        g_restarting = false;
        return started;
    }
    std::fputs("[nightcap] restarting\n", stderr);
    quit_app();
    return {};
}

bool keep_relaunch_link(const std::vector<std::string>& arguments) {
    for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
        if (arguments[i] == "-protocolString" && nightcap::instance::is_roblox_launch_link(arguments[i + 1])) {
            if (!std::exchange(g_relaunch_pending, true)) {
                std::fputs("[nightcap] the client restarts for a join link\n", stderr);
                open_after_exit(arguments[i + 1]);
            }
            return true;
        }
    }
    return false;
}

std::string self_program() {
    const char* self = std::getenv("NIGHTCAP_RUN_BIN");
    return self != nullptr && self[0] == '/' && access(self, X_OK) == 0
               ? std::string(self)
               : nightcap::instance::running_program().string();
}

bool launch_wrapped() { return g_launch_wrapped; }
bool restarting() { return g_restarting.load(); }
instance::LaunchCommand& this_launch() { return g_this_launch; }

void keep_launch_environment() {
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry)
        g_launch_environment.emplace_back(*entry);
}

}
