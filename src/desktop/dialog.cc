// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/dialog.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"

extern char** environ;

namespace nightcap::desktop {
namespace {

constexpr auto kReapPoll = std::chrono::milliseconds(100);

class FileActions {
public:
    FileActions() : ready_(::posix_spawn_file_actions_init(&actions_) == 0) {}
    FileActions(const FileActions&) = delete;
    FileActions& operator=(const FileActions&) = delete;
    ~FileActions() {
        if (ready_) ::posix_spawn_file_actions_destroy(&actions_);
    }
    bool dup2(int from, int to) { return ready_ && ::posix_spawn_file_actions_adddup2(&actions_, from, to) == 0; }
    const posix_spawn_file_actions_t* get() const { return ready_ ? &actions_ : nullptr; }

private:
    posix_spawn_file_actions_t actions_{};
    bool ready_ = false;
};

std::string_view name_of(FileQuestion::Kind kind) {
    switch (kind) {
    case FileQuestion::Kind::kOpen: return "open";
    case FileQuestion::Kind::kOpenMany: return "many";
    case FileQuestion::Kind::kSave: return "save";
    case FileQuestion::Kind::kFolder: return "folder";
    }
    return "open";
}

const char* flag_for(DialogKind kind) { return kind == DialogKind::kWarning ? "--warning" : "--message"; }

std::optional<pid_t> spawn(const std::filesystem::path& program, std::vector<std::string> arguments,
                           const posix_spawn_file_actions_t* actions) {
    arguments.insert(arguments.begin(), program.string());
    std::vector<char*> argv;
    for (std::string& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    std::vector<char*> envp = runtime::HelperEnvironment(environ);
    pid_t pid = -1;
    if (::posix_spawn(&pid, program.c_str(), actions, nullptr, argv.data(), envp.data()) != 0) return std::nullopt;
    return pid;
}

std::optional<int> wait_for(pid_t pid) {
    int status = 0;
    pid_t done = -1;
    while ((done = ::waitpid(pid, &status, 0)) < 0 && errno == EINTR) {
    }
    if (done != pid || !WIFEXITED(status)) return std::nullopt;
    return WEXITSTATUS(status);
}

}

bool HasGraphicalSession(const runtime::Environment& environment) {
    return environment.HasNonEmpty("WAYLAND_DISPLAY") || environment.HasNonEmpty("DISPLAY");
}

bool DialogsEnabled(const runtime::Environment& environment) {
    for (const char* name : {"NIGHTCAP_DISABLE_FAILURE_DIALOG", "NIGHTCAP_ISOLATED_CANARY", "NIGHTCAP_HEADLESS"}) {
        if (runtime::enabled(environment, name)) return false;
    }
    return HasGraphicalSession(environment);
}

std::string_view DialogText(std::string_view text) {
    if (text.size() <= kDialogTextBytes) return text;
    std::size_t cut = kDialogTextBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return text.substr(0, cut);
}

std::optional<DialogHelper> DialogHelper::Find(const runtime::Environment& environment,
                                               std::string_view override_variable) {
    if (!DialogsEnabled(environment)) return std::nullopt;
    std::filesystem::path program = runtime::FindHelperProgram(environment, override_variable, kDialogHelperName);
    if (program.empty()) return std::nullopt;
    return DialogHelper(std::move(program));
}

std::optional<pid_t> DialogHelper::Spawn(DialogKind kind, std::string_view message,
                                         const std::filesystem::path& log_folder) const {
    std::optional<DialogMonitor> monitor = StartMonitor(flag_for(kind));
    if (!monitor) return std::nullopt;
    (void)monitor->Send(kPacketMessage, message);
    if (!log_folder.empty()) (void)monitor->Send(kPacketLogFolder, log_folder.string());
    const pid_t pid = monitor->Release();
    return pid > 0 ? std::optional<pid_t>(pid) : std::nullopt;
}

bool DialogHelper::Show(DialogKind kind, std::string_view message, const std::filesystem::path& log_folder) const {
    const std::optional<pid_t> pid = Spawn(kind, message, log_folder);
    if (!pid) return false;
    wait_for(*pid);
    return true;
}

std::optional<std::size_t> DialogHelper::Ask(std::string_view heading, std::string_view message,
                                             const std::vector<std::string>& buttons) const {
    std::optional<DialogMonitor> monitor = StartMonitor("--alert");
    if (!monitor) return std::nullopt;
    (void)monitor->Send(kPacketHeading, heading);
    (void)monitor->Send(kPacketMessage, message);
    const std::size_t offered = std::min(buttons.size(), kAlertMostButtons);
    for (std::size_t i = 0; i < offered; ++i) (void)monitor->Send(kPacketButton, buttons[i]);
    if (!monitor->Send(kPacketFailure, {})) return std::nullopt;
    const std::optional<int> code = monitor->Wait();
    if (!code || *code < kAlertExitFirstButton) return std::nullopt;
    const auto picked = static_cast<std::size_t>(*code - kAlertExitFirstButton);
    if (picked >= std::max<std::size_t>(offered, 1)) return std::nullopt;
    return picked;
}

std::optional<std::string> DialogHelper::PickColor(std::string_view color, const std::stop_token& stop) const {
    std::optional<DialogMonitor> monitor = StartMonitor("--color");
    if (!monitor || !monitor->Send(kPacketColor, color)) return std::nullopt;
    const int channel = monitor->channel();
    // Ends the wait below, and the helper sees its parent go.
    const std::stop_callback on_stop(stop, [channel] { (void)::shutdown(channel, SHUT_RDWR); });
    std::array<char, kDialogPacketBytes> reply{};
    ssize_t count = -1;
    while ((count = ::recv(channel, reply.data(), reply.size(), 0)) < 0 && errno == EINTR) {
    }
    if (count < 1 || reply[0] != kPacketColor || stop.stop_requested()) return std::nullopt;
    return std::string(reply.data() + 1, static_cast<std::size_t>(count - 1));
}

std::vector<std::string> DialogHelper::PickFiles(const FileQuestion& question) const {
    std::optional<DialogMonitor> monitor = StartMonitor("--files");
    if (!monitor) return {};
    (void)monitor->Send(kPacketHeading, question.title);
    if (!question.accept.empty()) (void)monitor->Send(kPacketButton, question.accept);
    if (!question.location.empty()) (void)monitor->Send(kPacketFile, question.location);
    for (const std::string& type : question.types) (void)monitor->Send(kPacketFileType, type);
    if (!monitor->Send(kPacketFileKind, name_of(question.kind))) return {};
    std::vector<std::string> paths;
    std::array<char, kDialogPacketBytes> reply{};
    for (;;) {
        const ssize_t count = ::recv(monitor->channel(), reply.data(), reply.size(), 0);
        if (count < 0 && errno == EINTR) continue;
        if (count < 2 || reply[0] != kPacketFile) return paths;
        paths.emplace_back(reply.data() + 1, static_cast<std::size_t>(count - 1));
    }
}

std::optional<DialogMonitor> DialogHelper::StartMonitor(std::string_view mode_flag) const {
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) return std::nullopt;
    const UniqueFd first(ends[0]);
    const UniqueFd second(ends[1]);
    UniqueFd ours(::fcntl(first.get(), F_DUPFD_CLOEXEC, 3));
    const UniqueFd theirs(::fcntl(second.get(), F_DUPFD_CLOEXEC, 3));
    if (ours.get() < 0 || theirs.get() < 0) return std::nullopt;
    FileActions actions;
    if (!actions.dup2(theirs.get(), STDIN_FILENO)) return std::nullopt;
    const std::optional<pid_t> pid = spawn(program_, {std::string(mode_flag)}, actions.get());
    if (!pid) return std::nullopt;
    return DialogMonitor(ours.release(), *pid);
}

DialogMonitor::DialogMonitor(DialogMonitor&& other) noexcept
    : channel_(std::exchange(other.channel_, -1)), helper_(std::exchange(other.helper_, -1)) {}

DialogMonitor& DialogMonitor::operator=(DialogMonitor&& other) noexcept {
    if (this != &other) {
        Finish('S');
        channel_ = std::exchange(other.channel_, -1);
        helper_ = std::exchange(other.helper_, -1);
    }
    return *this;
}

DialogMonitor::~DialogMonitor() { Finish('S'); }

bool DialogMonitor::Send(char kind, std::string_view payload) {
    if (channel_ < 0) return false;
    std::string packet(1, kind);
    packet += DialogText(payload);
    if (::send(channel_, packet.data(), packet.size(), MSG_NOSIGNAL) >= 0) return true;
    ::close(std::exchange(channel_, -1));
    if (helper_ > 0) wait_for(std::exchange(helper_, -1));
    return false;
}

bool DialogMonitor::SendPercent(int percent) {
    return Send(kPacketPercent, std::to_string(std::clamp(percent, 0, 100)));
}

pid_t DialogMonitor::Release() {
    const pid_t helper = std::exchange(helper_, -1);
    Finish(kPacketFailure);
    return helper;
}

std::optional<int> DialogMonitor::Wait() {
    const pid_t helper = std::exchange(helper_, -1);
    const std::optional<int> code = helper > 0 ? wait_for(helper) : std::nullopt;
    if (channel_ >= 0) ::close(std::exchange(channel_, -1));
    return code;
}

void DialogMonitor::Finish(char kind) {
    if (channel_ >= 0) {
        (void)::send(channel_, &kind, 1, MSG_NOSIGNAL);
        (void)::shutdown(channel_, SHUT_RDWR);
        ::close(std::exchange(channel_, -1));
    }
    if (helper_ > 0) wait_for(std::exchange(helper_, -1));
}

bool ShowFailureDialog(const runtime::Environment& environment, std::string_view message) {
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment);
    if (!helper) return false;
    std::filesystem::path logs = runtime::Paths::FromEnvironment(environment).logs_root();
    std::error_code error;
    if (!logs.is_absolute() || !std::filesystem::is_directory(logs, error)) logs.clear();
    return helper->Show(DialogKind::kFailure, message, logs);
}

struct WarningDialogs::State {
    std::optional<DialogHelper> helper;
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::pair<pid_t, std::string>> open;
    bool stopping = false;
    std::thread reaper;

    void Reap() {
        std::unique_lock lock(mutex);
        for (;;) {
            changed.wait(lock, [this] { return stopping || !open.empty(); });
            if (stopping) return;
            std::erase_if(open, [](const std::pair<pid_t, std::string>& shown) {
                int status = 0;
                const pid_t done = ::waitpid(shown.first, &status, WNOHANG);
                return done == shown.first || (done < 0 && errno == ECHILD);
            });
            changed.notify_all();
            if (!open.empty()) changed.wait_for(lock, kReapPoll, [this] { return stopping; });
        }
    }
};

WarningDialogs::WarningDialogs(std::optional<DialogHelper> helper) : state_(std::make_unique<State>()) {
    state_->helper = std::move(helper);
}

WarningDialogs::~WarningDialogs() {
    if (!state_->reaper.joinable()) return;
    {
        const std::lock_guard lock(state_->mutex);
        state_->stopping = true;
    }
    state_->changed.notify_all();
    state_->reaper.join();
}

bool WarningDialogs::Show(std::string_view message) {
    if (!state_->helper) return false;
    const std::string text(DialogText(message));
    const std::lock_guard lock(state_->mutex);
    if (std::ranges::contains(state_->open, text, &std::pair<pid_t, std::string>::second)) return false;
    const std::optional<pid_t> pid = state_->helper->Spawn(DialogKind::kWarning, text);
    if (!pid) return false;
    state_->open.emplace_back(*pid, text);
    if (!state_->reaper.joinable()) state_->reaper = std::thread([state = state_.get()] { state->Reap(); });
    state_->changed.notify_all();
    return true;
}

bool WarningDialogs::WaitUntilClosed(std::chrono::milliseconds timeout) {
    std::unique_lock lock(state_->mutex);
    return state_->changed.wait_for(lock, timeout, [this] { return state_->open.empty(); });
}

}
