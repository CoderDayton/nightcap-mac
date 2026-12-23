// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/desktop/dialog.h"
#include "nightcap/diagnostics/log_sanitizer.h"
#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/runtime/text_file.h"
#include "process.h"

namespace nightcap::diagnostics {
namespace {

namespace fs = std::filesystem;

constexpr auto kSettleStep = std::chrono::milliseconds(100);
constexpr int kSettleRounds = 30;
constexpr auto kStartGrace = std::chrono::seconds(5);
constexpr std::size_t kCrashLogBytes = 64 * 1024;
constexpr std::string_view kSignalLine = "nightcap: signal ";

std::atomic<int> g_watch_fd{-1};

void send_record(char kind, int value) noexcept {
    const int fd = g_watch_fd.load(std::memory_order_acquire);
    if (fd < 0) return;
    const char record[2] = {kind, static_cast<char>(value & 0xff)};
    (void)::send(fd, record, sizeof record, MSG_NOSIGNAL | MSG_DONTWAIT);
}

std::optional<std::uintmax_t> size_of(const fs::path& path) {
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0) return std::nullopt;
    return static_cast<std::uintmax_t>(info.st_size);
}

void wait_for_log_to_settle(const fs::path& log) {
    if (log.empty()) return;
    std::optional<std::uintmax_t> last = size_of(log);
    int steady = 1;
    for (int round = 0; round < kSettleRounds && steady < 3; ++round) {
        std::this_thread::sleep_for(kSettleStep);
        const std::optional<std::uintmax_t> now = size_of(log);
        steady = now == last ? steady + 1 : 1;
        last = now;
    }
}

const char* crash_kind(int signal_number) {
    switch (signal_number) {
    case SIGSEGV: return "invalid memory access";
    case SIGBUS: return "bus error";
    case SIGILL: return "illegal instruction";
    case SIGFPE: return "arithmetic error";
    case SIGTRAP: return "stopped on a failed check";
    case SIGABRT: return "aborted";
    default: return "fatal signal";
    }
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        lines.push_back(text.substr(0, end));
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return lines;
}

// "  rip 0x...  <library>+0x<offset>  <symbol>": "<library name>+0x<offset>".
std::string_view crash_place(std::string_view rip_line) {
    std::string_view rest = trimmed(rip_line);
    if (!rest.starts_with("rip ")) return {};
    rest = trimmed(rest.substr(4));
    rest = trimmed(rest.substr(std::min(rest.find(' '), rest.size())));
    const std::string_view place = rest.substr(0, rest.find(' '));
    const std::size_t slash = place.rfind('/');
    return slash == std::string_view::npos ? place : place.substr(slash + 1);
}

// A report line with each path cut to its file name, and without the Mach-O
// header symbol that stands in for "no symbol".
std::string short_line(std::string_view line) {
    std::string out;
    for (std::string_view rest = trimmed(line); !rest.empty();) {
        const std::size_t end = rest.find(' ');
        std::string_view word = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if (word.empty() || word == "__mh_execute_header") continue;
        if (const std::size_t slash = word.rfind('/'); slash != std::string_view::npos) word.remove_prefix(slash + 1);
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

constexpr std::size_t kSnippetFrames = 10, kSnippetStackWords = 6;

// The signal line and the frames under it; the raw stack words only when the
// frame chain gave nothing.
std::string crash_snippet(std::span<const std::string_view> report) {
    std::string frames, stack;
    std::size_t frame_count = 0, stack_count = 0;
    for (const std::string_view line : report.subspan(1)) {
        const std::string_view text = trimmed(line);
        const bool frame = text.starts_with("rip ") || text.starts_with("frame ");
        if (!frame && !text.starts_with("stack ")) break;
        if (frame && frame_count++ < kSnippetFrames) frames += short_line(text) + "\n";
        if (!frame && stack_count++ < kSnippetStackWords) stack += short_line(text) + "\n";
    }
    std::string snippet = std::string(trimmed(report.front())) + "\n" + (frame_count > 1 ? frames : frames + stack);
    snippet.pop_back();
    return snippet;
}

// The forms glibc, assert(), libstdc++ and libc++abi print just before an
// abort. Any other line could be unrelated output.
bool says_why_it_aborted(std::string_view text) {
    for (const std::string_view start :
         {"double free", "corrupted ", "Fatal glibc error", "terminate called", "libc++abi: ", "*** ",
          "pure virtual method called"}) {
        if (text.starts_with(start)) return true;
    }
    return text.find("(): ") != std::string_view::npos || text.find("Assertion `") != std::string_view::npos;
}

// An uncaught exception's what() wins over the terminate line above it.
std::string_view abort_message(std::span<const std::string_view> before) {
    for (auto line = before.rbegin(); line != before.rend() && line - before.rbegin() < 8; ++line) {
        const std::string_view text = trimmed(*line);
        if (text.starts_with("what():")) return trimmed(text.substr(7));
        if (says_why_it_aborted(text)) return text;
    }
    return {};
}

void show_crash_dialog(const runtime::Environment& environment, const runtime::Paths& paths, const fs::path& source_log,
                       int signal_number, const fs::path& bundle) {
    const std::optional<desktop::DialogHelper> helper = desktop::DialogHelper::Find(environment);
    if (!helper) return;
    const std::string home = paths.home().string();
    const std::string log =
        SanitizeSupportLog(runtime::ReadTextTail(source_log, kCrashLogBytes).value_or(std::string()), home);
    const std::string message = CrashDialogMessage(log, signal_number);
    (void)helper->Show(desktop::DialogKind::kFailure, desktop::DialogText(message), bundle);
}

bool starts_with_any(std::string_view entry, std::initializer_list<std::string_view> names) {
    for (const std::string_view name : names) {
        if (entry.size() > name.size() && entry.starts_with(name) && entry[name.size()] == '=') return true;
    }
    return false;
}

}

void SupportRecords::Feed(std::string_view bytes) {
    partial_.append(bytes);
    std::size_t at = 0;
    for (; at + 2 <= partial_.size(); at += 2) {
        const char kind = partial_[at];
        const int value = static_cast<unsigned char>(partial_[at + 1]);
        if (kind == 'S') crash_ = SupportOutcome{true, value};
        if (kind == 'E') exit_ = SupportOutcome{false, value};
        if (kind == 'Q') quitting_ = true;
    }
    partial_.erase(0, at);
}

std::optional<SupportBundleRequest> SupportRecords::Request() const {
    if (crash_) return SupportBundleRequest{SupportReason::kCrash, 128 + crash_->value, {}};
    if (exit_ && exit_->value != 0) return SupportBundleRequest{SupportReason::kExitFailure, exit_->value, {}};
    return std::nullopt;
}

std::string CrashDialogMessage(std::string_view log, int signal_number) {
    const std::vector<std::string_view> lines = lines_of(log);
    std::size_t at = lines.size();
    while (at > 0 && !lines[at - 1].starts_with(kSignalLine)) --at;
    std::string text = std::string("Roblox crashed: ") + crash_kind(signal_number);
    std::string error;
    if (at > 0) {
        const std::string_view place = at < lines.size() ? crash_place(lines[at]) : std::string_view();
        const std::string_view library = place.substr(0, place.find('+'));
        if (!library.empty()) text += " in " + std::string(library == "RobloxPlayer" ? "Roblox" : library);
        if (signal_number == SIGABRT) {
            const std::string_view said = abort_message(std::span(lines).first(at - 1));
            if (!said.empty()) error = std::string(said) + "\n";
        }
        error += crash_snippet(std::span(lines).subspan(at - 1));
    } else {
        error = "signal " + std::to_string(signal_number);
    }
    return text + ".\nNightcap saved a crash report. Attach its files when you report the problem.\n\n" + error;
}

int WatchSupportChannel(const runtime::Environment& environment, const runtime::Paths& paths, int fd,
                        const fs::path& source_log) {
    SupportRecords records;
    std::array<char, 64> buffer{};
    for (;;) {
        const ssize_t got = ::read(fd, buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        records.Feed(std::string_view(buffer.data(), static_cast<std::size_t>(got)));
    }
    std::optional<SupportBundleRequest> request = records.Request();
    if (!request) return 0;
    wait_for_log_to_settle(source_log);
    request->source_log = source_log;
    const auto collected = CollectFailureSupportBundle(environment, paths, *request);
    if (!collected) {
        std::fprintf(stderr, "[nightcap] support bundle: %s\n", collected.error().message.c_str());
        return 1;
    }
    if (request->reason == SupportReason::kCrash && !records.quitting() && *collected) {
        show_crash_dialog(environment, paths, source_log, request->exit_code - 128, **collected);
    }
    return 0;
}

int RunSupportBundleWatcher(const runtime::Environment& environment, int fd, const fs::path& source_log) {
    const pid_t child = ::fork();
    if (child < 0) {
        std::fprintf(stderr, "[nightcap] support bundle: cannot start the support watcher: %s\n", std::strerror(errno));
        return 1;
    }
    if (child > 0) return 0;
    (void)::setsid();
    return WatchSupportChannel(environment, runtime::Paths::FromEnvironment(environment), fd, source_log);
}

Result<SupportWatch> SupportWatch::Start(const Options& options) {
    if (options.source_log.empty()) return fail("there is no session log to watch");
    if (options.program.empty()) return fail("cannot start the support watcher: no program");
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
        return fail("cannot create the support watch socket: " + std::string(std::strerror(errno)));
    }
    const UniqueFd first(ends[0]);
    const UniqueFd second(ends[1]);
    NIGHTCAP_TRY(ours, SpareCopy(first.get()));
    NIGHTCAP_TRY(theirs, SpareCopy(second.get()));
    std::optional<UniqueFd> output;
    if (options.output_fd >= 0) {
        NIGHTCAP_TRY(copy, SpareCopy(options.output_fd));
        output = std::move(copy);
    }
    SpawnActions actions;
    bool arranged = actions.OpenNull(0, O_RDONLY);
    if (output) {
        arranged = arranged && actions.Dup2(output->get(), 1) && actions.Dup2(output->get(), 2);
    } else {
        arranged = arranged && actions.OpenNull(1, O_WRONLY) && actions.OpenNull(2, O_WRONLY);
    }
    arranged = arranged && actions.Dup2(theirs.get(), kSupportWatchFd) && actions.CloseFrom(kSupportWatchFd + 1);
    if (!arranged) return fail("cannot start the support watcher: " + std::string(std::strerror(ENOMEM)));
    std::vector<std::string> strings;
    for (const std::string& entry : options.environment) {
        if (!starts_with_any(entry,
                             {"NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON", kSupportWatchVariable, kSupportLogVariable})) {
            strings.push_back(entry);
        }
    }
    strings.push_back(std::string(kSupportWatchVariable) + "=1");
    strings.push_back(std::string(kSupportLogVariable) + "=" + options.source_log.string());
    std::vector<char*> envp;
    for (std::string& entry : strings) envp.push_back(entry.data());
    envp.push_back(nullptr);
    std::string program = options.program.string();
    char* argv[] = {program.data(), nullptr};
    const DefaultSignals signals;
    pid_t pid = -1;
    if (const int spawned = ::posix_spawn(&pid, program.c_str(), actions.get(), signals.get(), argv, envp.data());
        spawned != 0) {
        return fail("cannot start the support watcher: " + std::string(std::strerror(spawned)));
    }
    const int status = Reap(pid, kStartGrace);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return fail("the support watcher did not start (wait status " + std::to_string(status) + ")");
    }
    SupportWatch watch(ours.release());
    g_watch_fd.store(watch.fd_, std::memory_order_release);
    return watch;
}

SupportWatch::SupportWatch(SupportWatch&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}

SupportWatch& SupportWatch::operator=(SupportWatch&& other) noexcept {
    if (this != &other) {
        this->~SupportWatch();
        fd_ = std::exchange(other.fd_, -1);
    }
    return *this;
}

SupportWatch::~SupportWatch() {
    if (fd_ < 0) return;
    int expected = fd_;
    g_watch_fd.compare_exchange_strong(expected, -1, std::memory_order_acq_rel);
    ::close(fd_);
    fd_ = -1;
}

void SupportWatch::ReportExit(int status) noexcept { send_record('E', status); }

void SupportWatch::ReportSignal(int signal_number) noexcept { send_record('S', signal_number); }

void SupportWatch::ReportQuitting() noexcept { send_record('Q', 0); }

}
