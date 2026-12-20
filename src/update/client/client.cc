// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "nightcap/update/client.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/text_file.h"

extern char** environ;

namespace nightcap::update {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr std::string_view kLinePrefix = "[native-updater] ";
constexpr std::string_view kWarningPrefix = "warning: ";
constexpr std::size_t kFailureLimit = 400;
constexpr std::size_t kKeptLineBytes = kLinePrefix.size() + kFailureLimit + 2;
constexpr std::string_view kUpdaterName = "nightcap-updater";
constexpr std::size_t kMaximumStateBytes = 1u << 20;
constexpr int kFallbackPollMilliseconds = 50;
constexpr std::array<std::string_view, 5> kReplacedVariables = {
    "NIGHTCAP_CONFIG_ROOT", "NIGHTCAP_DATA_ROOT", "NIGHTCAP_CACHE_ROOT", "NIGHTCAP_STATE_ROOT",
    "NIGHTCAP_UPDATE_PROGRESS_FD"};

using runtime::enabled;

std::string sentence(std::string_view text) {
    std::string result(text);
    if (!result.empty() && result.front() >= 'a' && result.front() <= 'z') {
        result.front() = static_cast<char>(result.front() - 'a' + 'A');
    }
    return result;
}

std::string error_text(int error_number) { return std::strerror(error_number); }

bool runnable(const fs::path& path) {
    if (!path.is_absolute()) return false;
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return false;
    return ::access(path.c_str(), X_OK) == 0;
}

std::optional<fs::path> first_runnable(std::initializer_list<fs::path> candidates) {
    for (const fs::path& candidate : candidates) {
        if (runnable(candidate)) return candidate;
    }
    return std::nullopt;
}

}

std::optional<fs::path> find_updater(const runtime::Environment& environment) {
    if (const auto helper = environment.Get("NIGHTCAP_UPDATE_HELPER")) {
        return first_runnable({fs::path(*helper)});
    }
    if (const auto root_text = environment.Get("NIGHTCAP_PROJECT_ROOT")) {
        const fs::path root(*root_text);
        if (!root.is_absolute()) return std::nullopt;
        return first_runnable({root / "build" / "tools" / "update" / kUpdaterName, root / "bin" / kUpdaterName});
    }
    std::error_code error;
    const fs::path executable = fs::read_symlink("/proc/self/exe", error);
    if (error || !executable.is_absolute()) return std::nullopt;
    const fs::path directory = executable.parent_path();
    if (auto found = first_runnable(
            {directory / kUpdaterName, directory / ".." / "update" / kUpdaterName,
             directory / ".." / "libexec" / "nightcap" / kUpdaterName,
             directory / ".." / NIGHTCAP_INSTALL_LIBDIR / "nightcap" / kUpdaterName})) {
        return found;
    }
    // The launcher lives in <libdir>/nightcap; the updater is installed beside the game in bin.
    const fs::path game = runtime::FindGameProgram(environment);
    if (game.empty()) return std::nullopt;
    return first_runnable({game.parent_path() / kUpdaterName});
}

namespace {

std::string_view variable_name(std::string_view entry) { return entry.substr(0, entry.find('=')); }

std::vector<std::string> child_environment(const runtime::Paths& paths, const std::vector<std::string>& extra) {
    const std::vector<std::string> roots = {
        "NIGHTCAP_CONFIG_ROOT=" + paths.config_root().string(), "NIGHTCAP_DATA_ROOT=" + paths.data_root().string(),
        "NIGHTCAP_CACHE_ROOT=" + paths.cache_root().string(), "NIGHTCAP_STATE_ROOT=" + paths.state_root().string()};
    const auto replaced = [&](std::string_view name) {
        if (std::find(kReplacedVariables.begin(), kReplacedVariables.end(), name) != kReplacedVariables.end()) {
            return true;
        }
        return std::any_of(extra.begin(), extra.end(),
                           [&](const std::string& entry) { return variable_name(entry) == name; });
    };
    std::vector<std::string> result;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        if (!replaced(variable_name(text))) result.emplace_back(text);
    }
    result.insert(result.end(), roots.begin(), roots.end());
    result.insert(result.end(), extra.begin(), extra.end());
    return result;
}

std::vector<char*> pointers(std::vector<std::string>& strings) {
    std::vector<char*> result;
    result.reserve(strings.size() + 1);
    for (std::string& text : strings) result.push_back(text.data());
    result.push_back(nullptr);
    return result;
}

class FileActions {
public:
    FileActions() : ready_(::posix_spawn_file_actions_init(&actions_) == 0) {}
    FileActions(const FileActions&) = delete;
    FileActions& operator=(const FileActions&) = delete;
    ~FileActions() {
        if (ready_) ::posix_spawn_file_actions_destroy(&actions_);
    }
    bool dup2(int from, int to) { return ready_ && ::posix_spawn_file_actions_adddup2(&actions_, from, to) == 0; }
    bool ready() const { return ready_; }
    const posix_spawn_file_actions_t* get() const { return &actions_; }

private:
    posix_spawn_file_actions_t actions_{};
    bool ready_ = false;
};

class SpawnAttributes {
public:
    SpawnAttributes() : ready_(::posix_spawnattr_init(&attributes_) == 0) {}
    SpawnAttributes(const SpawnAttributes&) = delete;
    SpawnAttributes& operator=(const SpawnAttributes&) = delete;
    ~SpawnAttributes() {
        if (ready_) ::posix_spawnattr_destroy(&attributes_);
    }
    bool reset_signals() {
        if (!ready_) return false;
        sigset_t all;
        sigset_t none;
        sigfillset(&all);
        sigemptyset(&none);
        return ::posix_spawnattr_setsigdefault(&attributes_, &all) == 0 &&
               ::posix_spawnattr_setsigmask(&attributes_, &none) == 0 &&
               ::posix_spawnattr_setflags(&attributes_, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) == 0;
    }
    const posix_spawnattr_t* get() const { return &attributes_; }

private:
    posix_spawnattr_t attributes_{};
    bool ready_ = false;
};

int spawn(pid_t& pid, const fs::path& program, std::vector<std::string> arguments,
          std::vector<std::string>& environment, const posix_spawn_file_actions_t* actions,
          const posix_spawnattr_t* attributes) {
    arguments.insert(arguments.begin(), program.string());
    std::vector<char*> argv = pointers(arguments);
    std::vector<char*> envp = pointers(environment);
    return ::posix_spawn(&pid, program.c_str(), actions, attributes, argv.data(), envp.data());
}

int wait_status_of(pid_t pid, int& status) {
    for (;;) {
        if (::waitpid(pid, &status, 0) == pid) return 0;
        if (errno != EINTR) return errno;
    }
}

class ProgressWindow {
public:
    void open(const runtime::Environment& environment) {
        if (enabled(environment, "NIGHTCAP_DISABLE_UPDATE_PROGRESS")) return;
        const std::optional<desktop::DialogHelper> helper =
            desktop::DialogHelper::Find(environment, "NIGHTCAP_UPDATE_PROGRESS_HELPER");
        if (helper) monitor_ = helper->StartMonitor("--progress-monitor");
    }

    int channel() const { return monitor_ ? monitor_->channel() : -1; }

    void finish() { monitor_.reset(); }

private:
    std::optional<desktop::DialogMonitor> monitor_;
};

Result<int> run_updater(const fs::path& updater, std::vector<std::string> environment, ProgressWindow& window) {
    int pipe_ends[2] = {-1, -1};
    const bool relay = ::pipe2(pipe_ends, O_CLOEXEC) == 0;
    UniqueFd read_end(relay ? pipe_ends[0] : -1);
    UniqueFd write_end(relay ? pipe_ends[1] : -1);
    FileActions actions;
    if (relay && !actions.dup2(write_end.get(), STDERR_FILENO)) {
        return fail("cannot start the updater: " + error_text(ENOMEM));
    }
    if (window.channel() >= 0 && !actions.dup2(window.channel(), window.channel())) {
        return fail("cannot start the updater: " + error_text(ENOMEM));
    }
    pid_t pid = -1;
    const int spawned = spawn(pid, updater, {"update", "--startup-preflight"}, environment, actions.get(), nullptr);
    write_end = UniqueFd();
    if (spawned != 0) return fail("cannot start the updater: " + error_text(spawned));
    UpdaterOutput output;
    std::vector<char> buffer(relay ? 64 * 1024 : 0);
    while (relay) {
        const ssize_t got = ::read(read_end.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        const std::string_view chunk(buffer.data(), static_cast<std::size_t>(got));
        (void)runtime::WriteAll(STDERR_FILENO, chunk);
        output.feed(chunk);
    }
    read_end = UniqueFd();
    int status = 0;
    if (const int waited = wait_status_of(pid, status); waited != 0) {
        return fail("cannot wait for the updater: " + error_text(waited));
    }
    window.finish();
    output.finish();
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return 0;
    return fail(exit_details(status, output.failure()));
}

int milliseconds_until(Clock::time_point deadline) {
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return static_cast<int>(std::clamp<long long>(left, 0, INT_MAX));
}

void pause_after_poll_error() { std::this_thread::sleep_for(std::chrono::milliseconds(kFallbackPollMilliseconds)); }

bool exited_unreaped(pid_t pid) {
    siginfo_t info{};
    if (::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) != 0) return errno == ECHILD;
    return info.si_pid == pid;
}

enum class Waited { kExited, kWoken, kTimedOut };

Waited wait_child(pid_t pid, int pidfd, int wake, std::optional<Clock::time_point> deadline) {
    for (;;) {
        int timeout = deadline ? milliseconds_until(*deadline) : -1;
        if (pidfd < 0) {
            if (exited_unreaped(pid)) return Waited::kExited;
            timeout = timeout < 0 ? kFallbackPollMilliseconds : std::min(timeout, kFallbackPollMilliseconds);
        }
        std::array<pollfd, 2> entries{};
        nfds_t count = 0;
        if (pidfd >= 0) entries[count++] = {pidfd, POLLIN, 0};
        const nfds_t wake_index = count;
        if (wake >= 0) entries[count++] = {wake, POLLIN, 0};
        const int ready = ::poll(entries.data(), count, timeout);
        if (ready < 0) {
            if (errno != EINTR) pause_after_poll_error();
            if (pidfd < 0 && exited_unreaped(pid)) return Waited::kExited;
            if (deadline && Clock::now() >= *deadline) return Waited::kTimedOut;
            continue;
        }
        if (pidfd >= 0 && entries[0].revents != 0) return Waited::kExited;
        if (wake >= 0 && entries[wake_index].revents != 0) return Waited::kWoken;
        if (pidfd < 0 && exited_unreaped(pid)) return Waited::kExited;
        if (deadline && Clock::now() >= *deadline) return Waited::kTimedOut;
    }
}

// The first stdout line of `nightcap-updater <arguments>`, or nothing when it fails or outlasts `wait`.
std::optional<std::string> updater_answer(const fs::path& updater, std::vector<std::string> arguments,
                                          std::vector<std::string> environment, std::chrono::milliseconds wait) {
    int ends[2] = {-1, -1};
    if (::pipe2(ends, O_CLOEXEC) != 0) return std::nullopt;
    UniqueFd read_end(ends[0]);
    UniqueFd write_end(ends[1]);
    FileActions actions;
    SpawnAttributes attributes;
    if (!actions.dup2(write_end.get(), STDOUT_FILENO) || !attributes.reset_signals()) return std::nullopt;
    pid_t pid = -1;
    const int spawned = spawn(pid, updater, std::move(arguments), environment, actions.get(), attributes.get());
    write_end = UniqueFd();
    if (spawned != 0) return std::nullopt;
    const UniqueFd pidfd(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
    const bool exited = wait_child(pid, pidfd.get(), -1, Clock::now() + wait) == Waited::kExited;
    // Only reads and replaces update.json atomically, so stopping it outright loses nothing.
    if (!exited) (void)::kill(pid, SIGKILL);
    int status = 0;
    (void)wait_status_of(pid, status);
    if (!exited || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;
    std::string out;
    std::array<char, 512> buffer{};
    for (;;) {
        const ssize_t got = ::read(read_end.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0 || out.size() > 4096) break;
        out.append(buffer.data(), static_cast<std::size_t>(got));
    }
    return out.substr(0, out.find('\n'));
}

// What an `assess` answer ("<state> <installed> <newest> …") means for this start; nothing when it can't be read.
std::optional<StartupRoblox> choice_for(const std::optional<std::string>& answer) {
    if (!answer) return std::nullopt;
    const std::string_view state = std::string_view(*answer).substr(0, answer->find(' '));
    if (state == "missing" || state == "required") return StartupRoblox::kUpdate;
    if (state == "current" || state == "available") return StartupRoblox::kPlay;
    return std::nullopt;
}

}

void UpdaterOutput::feed(std::string_view bytes) {
    while (!bytes.empty()) {
        const std::size_t newline = bytes.find('\n');
        const std::string_view piece = bytes.substr(0, newline);
        const std::size_t room = kKeptLineBytes - line_.size();
        line_.append(piece.substr(0, room));
        if (piece.size() > room) overflow_ = true;
        if (newline == std::string_view::npos) return;
        complete_line();
        bytes.remove_prefix(newline + 1);
    }
}

void UpdaterOutput::finish() {
    if (!line_.empty()) complete_line();
}

void UpdaterOutput::complete_line() {
    std::string_view line(line_);
    if (!overflow_ && line.ends_with('\r')) line.remove_suffix(1);
    if (line.starts_with(kLinePrefix)) {
        const std::string_view rest = line.substr(kLinePrefix.size());
        if (!rest.empty() && !rest.starts_with(kWarningPrefix))
            failure_ = std::string(utf8_prefix(rest, kFailureLimit));
    }
    line_.clear();
    overflow_ = false;
}

std::string_view utf8_prefix(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) return text;
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return text.substr(0, cut);
}

std::string exit_details(int wait_status, std::string_view reported) {
    if (WIFEXITED(wait_status)) {
        const int code = WEXITSTATUS(wait_status);
        if (code == 0) return {};
        if (!reported.empty()) return std::string(reported);
        return "the updater exited with status " + std::to_string(code) + " without reporting a reason";
    }
    if (WIFSIGNALED(wait_status)) {
        const int signal_number = WTERMSIG(wait_status);
        const char* name = ::strsignal(signal_number);
        const std::string signal_text =
            "signal " + std::to_string(signal_number) + " (" + (name != nullptr ? name : "unknown signal") + ")";
        if (reported.empty()) return "the updater was killed by " + signal_text + " before it reported a reason";
        return std::string(reported) + "; then the updater was killed by " + signal_text;
    }
    if (!reported.empty()) return std::string(reported);
    return "the updater stopped with wait status " + std::to_string(wait_status) + " without reporting a reason";
}

std::string describe_update_failure(std::string_view details) {
    constexpr std::string_view kNoPayload = "no Roblox payload could be installed; ";
    constexpr std::string_view kPrepared = " could not be prepared: ";
    constexpr std::string_view kFaq = " in the FAQ";
    constexpr std::string_view kClause = "; ";
    std::string_view text = details;
    if (text.starts_with(kNoPayload)) text.remove_prefix(kNoPayload.size());
    if (text.starts_with("Roblox ")) {
        if (const std::size_t marker = text.find(kPrepared); marker != std::string_view::npos) {
            text.remove_prefix(marker + kPrepared.size());
        }
    }
    if (text.ends_with(kFaq)) {
        if (const std::size_t split = text.rfind(kClause); split != std::string_view::npos) {
            return sentence(text.substr(split + kClause.size())) +
                   ".\n\nDetails: " + std::string(text.substr(0, split));
        }
    }
    return sentence(text);
}

Result<bool> run_startup_update(const runtime::Environment& environment, const runtime::Paths& paths) {
    if (enabled(environment, "NIGHTCAP_SKIP_UPDATE_CHECK")) return false;
    const auto updater = find_updater(environment);
    if (!updater) return false;
    ProgressWindow window;
    window.open(environment);
    std::vector<std::string> extra;
    if (window.channel() >= 0) extra.push_back("NIGHTCAP_UPDATE_PROGRESS_FD=" + std::to_string(window.channel()));
    NIGHTCAP_TRY_VOID(run_updater(*updater, child_environment(paths, extra), window));
    return true;
}

namespace {

// The executable inside the payload a store's current.json names; empty when there is none.
fs::path active_executable(const fs::path& store, std::string_view app, std::string_view program) {
    const runtime::TextRead state = runtime::ReadTextFile(store / "current.json", true, kMaximumStateBytes);
    if (!state || state.missing) return {};
    const nlohmann::json current = nlohmann::json::parse(state.text, nullptr, false);
    if (current.is_discarded() || !current.is_object()) return {};
    const auto found = current.find("payload_id");
    if (found == current.end() || !found->is_string()) return {};
    const std::string& id = found->get_ref<const std::string&>();
    if (id.empty() || id == "." || id == ".." || id.find('/') != std::string::npos ||
        id.find('\0') != std::string::npos) {
        return {};
    }
    const fs::path executable = store / "payloads" / id / app / "Contents" / "MacOS" / program;
    std::error_code error;
    return fs::is_regular_file(executable, error) ? executable : fs::path();
}

}

fs::path active_client_executable(const runtime::Paths& paths) {
    return active_executable(paths.data_root(), "RobloxPlayer.app", "RobloxPlayer");
}

fs::path active_studio_executable(const runtime::Paths& paths) {
    return active_executable(paths.data_root() / "studio", "RobloxStudio.app", "RobloxStudio");
}

StartupRoblox check_startup_roblox(const runtime::Environment& environment, const runtime::Paths& paths,
                                   std::chrono::milliseconds online_wait) {
    if (enabled(environment, "NIGHTCAP_SKIP_UPDATE_CHECK")) return StartupRoblox::kPlay;
    const auto updater = find_updater(environment);
    if (!updater) return StartupRoblox::kPlay;
    const std::vector<std::string> child = child_environment(paths, {});
    std::optional<std::string> answer = updater_answer(*updater, {"assess"}, child, online_wait);
    std::optional<StartupRoblox> choice = choice_for(answer);
    if (!choice) {
        answer = updater_answer(*updater, {"assess", "--offline"}, child, std::chrono::seconds(15));
        choice = choice_for(answer);
    }
    if (!choice) return active_client_executable(paths).empty() ? StartupRoblox::kUpdate : StartupRoblox::kPlay;
    std::fprintf(stderr, "  [update] Roblox: %s\n", answer->c_str());
    return *choice;
}

}
