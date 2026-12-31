// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/wrapper.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "launch/relaunch.h"
#include "launch/session.h"
#include "nightcap/config/load.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/network/proxy.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/launch_options.h"

namespace nightcap::run {
namespace {

pid_t g_wrapper = -1;

void forward_to_wrapper(int sig) {
    if (g_wrapper > 0) ::kill(g_wrapper, sig);
}

std::vector<char*> c_strings(std::vector<std::string>& strings) {
    std::vector<char*> pointers;
    for (std::string& text : strings) pointers.push_back(text.data());
    pointers.push_back(nullptr);
    return pointers;
}

// What `program --version` prints on either stream; empty if it fails or takes over a second.
std::string version_output(const std::string& program) {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return {};
    const pid_t child = ::fork();
    if (child < 0) {
        ::close(ends[0]);
        ::close(ends[1]);
        return {};
    }
    if (child == 0) {
        ::dup2(ends[1], STDOUT_FILENO);
        ::dup2(ends[1], STDERR_FILENO);
        if (const int none = ::open("/dev/null", O_RDONLY); none >= 0) ::dup2(none, STDIN_FILENO);
        ::execl(program.c_str(), program.c_str(), "--version", static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(ends[1]);
    std::string out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    bool done = false;
    while (!done && out.size() < 4096) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        pollfd readable{ends[0], POLLIN, 0};
        const int ready = ::poll(&readable, 1, static_cast<int>(left.count()));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) break;
        char buffer[512];
        const ssize_t got = ::read(ends[0], buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            done = true;
        } else {
            out.append(buffer, static_cast<std::size_t>(got));
        }
    }
    ::close(ends[0]);
    if (!done) ::kill(child, SIGKILL);
    while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
    }
    return done ? out : std::string();
}

}

void restart_with_local_proxy(const nightcap::runtime::ProcessEnvironment& environment,
                              const nightcap::runtime::Paths& paths, char** argv) {
    if (launch_wrapped() || game_running(paths)) return;
    const nightcap::config::LoadResult config = nightcap::config::Load(environment, paths.config_file());
    if (!config || config.settings.network.use_system_proxy) return;
    std::vector<std::string> started;
    std::ifstream file("/proc/self/environ", std::ios::binary);
    for (std::string entry; std::getline(file, entry, '\0');) started.push_back(std::move(entry));
    if (started.empty() ||
        !nightcap::network::add_local_proxy(nightcap::config::EffectiveProxy(config.settings), started)) {
        return;
    }
    const std::string self = self_program();
    std::vector<char*> envp = c_strings(started);
    std::fflush(nullptr);
    // Not replace_process: an AppImage stays mounted through a descriptor that one closes.
    ::execve(self.c_str(), argv, envp.data());
    std::fprintf(stderr, "[nightcap] cannot start again with the proxy: %s\n", std::strerror(errno));
}

std::optional<int> run_launch_options(const nightcap::runtime::ProcessEnvironment& environment,
                                      const nightcap::runtime::Paths& paths, int argc, char** argv) {
    namespace rt = nightcap::runtime;
    // A running game takes this start's link, so nothing new starts.
    if (launch_wrapped() || game_running(paths)) return std::nullopt;
    const nightcap::config::LoadResult config = nightcap::config::Load(environment, paths.config_file());
    if (!config) return std::nullopt;
    const nightcap::config::LaunchSettings& launch = config.settings.launch;
    std::vector<std::string> problems;
    const std::vector<rt::LaunchVariable> variables =
        rt::ParseLaunchVariables(launch.environment.value_or(""), &problems);
    for (const std::string& problem : problems) {
        std::fprintf(stderr, "[nightcap] launch.environment: %s, so it is left out\n", problem.c_str());
    }
    const char* search_path = std::getenv("PATH");
    const std::string self = self_program();
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    const std::string encoded = arguments.empty() ? std::string() : rt::EncodePendingJoin(arguments);
    std::vector<std::string> command{self};
    // Arguments the variable can't carry stay on the command line.
    if (!arguments.empty() && encoded.empty()) command.insert(command.end(), arguments.begin(), arguments.end());
    std::vector<std::string> wrapped;
    std::string program;
    if (!launch.wrapper.empty()) {
        const auto words = rt::SplitCommandLine(launch.wrapper);
        if (!words) {
            std::fprintf(stderr, "[nightcap] launch.wrapper is left out: %s\n", words.error().c_str());
        } else if (!words->empty()) {
            std::vector<std::string> wrapper = *words;
            // gamescope 3.17.3 shows the cursor a Wayland client sets, so the game runs there with it held in place.
            if (const std::string gamescope = rt::GamescopeProgram(wrapper); !gamescope.empty()) {
                const std::string found = rt::FindProgram(gamescope, search_path != nullptr ? search_path : "");
                if (!found.empty() && rt::GamescopeShowsWaylandCursors(version_output(found))) {
                    std::vector<std::string> cursor = rt::WithGamescopeWaylandCursor(wrapper);
                    if (cursor != wrapper) {
                        std::fputs(
                            "[nightcap] gamescope 3.17.3 or newer, so it gets --expose-wayland --force-grab-cursor "
                            "--hide-cursor-delay where missing\n",
                            stderr);
                        wrapper = std::move(cursor);
                    }
                }
            }
            wrapped = rt::WrapCommand(wrapper, command);
            program = rt::FindProgram(wrapped.front(), search_path != nullptr ? search_path : "");
            if (program.empty()) {
                std::fprintf(stderr, "[nightcap] launch.wrapper is left out: %s is not installed\n",
                             wrapped.front().c_str());
                wrapped.clear();
            }
        }
    }
    const bool through_wrapper = !wrapped.empty();
    if (!through_wrapper && std::ranges::none_of(variables, &rt::LaunchVariable::enabled)) return std::nullopt;
    // Variables alone still start a child, so a restart begins again from this process's own environment.
    if (!through_wrapper) {
        wrapped = command;
        program = self;
    }

    std::vector<std::string> env;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) env.emplace_back(*entry);
    const auto set = [&env](std::string_view name, std::string_view value) {
        std::erase_if(env, [name](const std::string& entry) {
            return entry.size() > name.size() && entry.starts_with(name) && entry[name.size()] == '=';
        });
        env.push_back(std::string(name) + '=' + std::string(value));
    };
    for (const rt::LaunchVariable& variable : variables) {
        if (variable.enabled) set(variable.name, variable.value);
    }
    set(rt::kLaunchWrappedVariable, "1");

    int ends[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
        std::fprintf(stderr, "[nightcap] cannot apply the launch options: %s\n", std::strerror(errno));
        return std::nullopt;
    }
    set(rt::kLaunchSupervisorVariable, std::to_string(ends[1]));
    if (!encoded.empty()) set(rt::kLaunchArgumentsVariable, encoded);
    if (through_wrapper) std::fprintf(stderr, "[nightcap] starting through %s\n", rt::JoinCommandLine(wrapped).c_str());
    std::fflush(nullptr);
    std::vector<char*> child_argv = c_strings(wrapped);
    std::vector<char*> child_env = c_strings(env);
    g_wrapper = ::fork();
    if (g_wrapper < 0) {
        std::fprintf(stderr, "[nightcap] cannot apply the launch options: %s\n", std::strerror(errno));
        ::close(ends[0]);
        ::close(ends[1]);
        return std::nullopt;
    }
    if (g_wrapper == 0) {
        ::fcntl(ends[1], F_SETFD, 0);
        ::execve(program.c_str(), child_argv.data(), child_env.data());
        ::_exit(127);
    }
    ::close(ends[1]);
    // The terminal sends its own SIGINT and SIGHUP to the wrapper.
    ::signal(SIGTERM, forward_to_wrapper);
    ::signal(SIGINT, SIG_IGN);
    ::signal(SIGHUP, SIG_IGN);
    int status = 0;
    while (::waitpid(g_wrapper, &status, 0) < 0 && errno == EINTR) {
    }
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) ::signal(sig, SIG_DFL);
    ::fcntl(ends[0], F_SETFL, O_NONBLOCK);
    std::string received;
    char buffer[4096];
    for (ssize_t n; (n = ::read(ends[0], buffer, sizeof buffer)) > 0 || (n < 0 && errno == EINTR);) {
        if (n > 0) received.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(ends[0]);
    const std::size_t last_end = received.rfind('\0');
    if (last_end != std::string::npos) {
        const std::size_t start = received.rfind('\0', last_end == 0 ? 0 : last_end - 1);
        const std::size_t first = last_end == 0 || start == std::string::npos ? 0 : start + 1;
        std::vector<std::string> restart{self};
        for (std::string& argument :
             rt::DecodePendingJoin(std::string_view(received).substr(first, last_end - first))) {
            restart.push_back(std::move(argument));
        }
        std::fputs("[nightcap] restarting with the launch options\n", stderr);
        std::fflush(nullptr);
        const nightcap::Result<void> replaced = nightcap::instance::replace_process({self, std::move(restart), {}, {}});
        std::fprintf(stderr, "[nightcap] cannot restart: %s\n", replaced.error().message.c_str());
        return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

}
