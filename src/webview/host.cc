// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/host.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include "channel.h"
#include "cookie_sync.h"
#include "nightcap/base/fd.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/helper_program.h"

extern char** environ;

namespace nightcap::webview {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMaxQueuedControls = 256;
constexpr std::size_t kMaxQueuedControlBytes = 4u << 20;
constexpr auto kCloseGrace = std::chrono::seconds(2);
constexpr auto kTerminateGrace = std::chrono::seconds(2);
constexpr int kDisplayFd = kChannelFd + 1;

std::string error_text(int error) { return std::strerror(error); }

class Process {
public:
    Process(pid_t pid, UniqueFd pidfd) : pid_(pid), exit_fd_(std::move(pidfd)) {
        if (exit_fd_.get() >= 0) return;
        exit_fd_ = UniqueFd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        waiter_ = std::thread([this] {
            siginfo_t info{};
            while (::waitid(P_PID, static_cast<id_t>(pid_), &info, WEXITED | WNOWAIT) != 0 && errno == EINTR) {
            }
            const std::uint64_t one = 1;
            (void)!::write(exit_fd_.get(), &one, sizeof one);
        });
    }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process() {
        if (waiter_.joinable()) waiter_.join();
    }

    int exit_fd() const { return exit_fd_.get(); }

    bool exited(int timeout_ms) {
        if (exit_fd_.get() < 0) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
            while (!reap()) {
                if (timeout_ms >= 0 && std::chrono::steady_clock::now() >= deadline) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return true;
        }
        pollfd entry{exit_fd_.get(), POLLIN, 0};
        for (;;) {
            const int ready = ::poll(&entry, 1, timeout_ms);
            if (ready >= 0) return ready > 0 && reap();
            if (errno != EINTR) return reap();
        }
    }

    bool reap() {
        const std::lock_guard guard(mutex_);
        if (reaped_) return true;
        int status = 0;
        const pid_t got = ::waitpid(pid_, &status, WNOHANG);
        if (got == pid_ || (got < 0 && errno == ECHILD)) reaped_ = true;
        return reaped_;
    }

    void signal(int number) {
        const std::lock_guard guard(mutex_);
        if (reaped_) return;
        if (!waiter_.joinable()) {
            (void)::syscall(SYS_pidfd_send_signal, exit_fd_.get(), number, nullptr, 0);
        } else {
            (void)::kill(pid_, number);
        }
    }

    void finish() {
        if (exited(static_cast<int>(std::chrono::milliseconds(kCloseGrace).count()))) return;
        signal(SIGTERM);
        if (exited(static_cast<int>(std::chrono::milliseconds(kTerminateGrace).count()))) return;
        signal(SIGKILL);
        while (!exited(-1)) {
        }
    }

private:
    pid_t pid_;
    UniqueFd exit_fd_;
    std::thread waiter_;
    std::mutex mutex_;
    bool reaped_ = false;
};

UniqueFd above_stdio(UniqueFd fd) {
    if (fd.get() > 2) return fd;
    return UniqueFd(::fcntl(fd.get(), F_DUPFD_CLOEXEC, 3));
}

Result<UniqueFd> request_file(const std::string& bytes) {
    UniqueFd fd(static_cast<int>(::syscall(SYS_memfd_create, "nightcap-webview-request", MFD_CLOEXEC)));
    if (fd.get() < 0) return fail("cannot create bounded webview request");
    fd = above_stdio(std::move(fd));
    std::size_t done = 0;
    while (fd.get() >= 0 && done < bytes.size()) {
        const ssize_t wrote = ::write(fd.get(), bytes.data() + done, bytes.size() - done);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) return fail("cannot prepare bounded webview request");
        done += static_cast<std::size_t>(wrote);
    }
    if (fd.get() < 0 || ::lseek(fd.get(), 0, SEEK_SET) != 0) return fail("cannot prepare bounded webview request");
    return fd;
}

class SpawnedHelper final : public Helper {
public:
    SpawnedHelper(UniqueFd channel, std::shared_ptr<Process> process, UniqueFd epoll)
        : channel_(std::move(channel)),
          process_(std::move(process)),
          epoll_(std::move(epoll)),
          queue_(kMaxQueuedControls, kMaxQueuedControlBytes) {}
    SpawnedHelper(const SpawnedHelper&) = delete;
    SpawnedHelper& operator=(const SpawnedHelper&) = delete;
    ~SpawnedHelper() override { close(); }

    bool send(const Control& control) override {
        if (eof_ || exited_ || channel_.get() < 0) return false;
        std::optional<std::string> record = encode_control(control);
        if (!record) return false;
        if (queue_.empty()) {
            switch (send_record(channel_.get(), *record)) {
            case SendStatus::kSent: wipe(*record); return true;
            case SendStatus::kFailed: wipe(*record); return false;
            case SendStatus::kWouldBlock: break;
            }
        }
        if (!queue_.push(std::move(*record))) {
            if (!overflow_logged_)
                std::fputs("[webview] the helper's control queue is full; a control was dropped\n", stderr);
            overflow_logged_ = true;
            return false;
        }
        watch(true);
        return true;
    }

    std::vector<Event> drain() override {
        std::vector<Event> events;
        if (!queue_.empty() && !eof_) {
            const SendQueue::Flush flushed = queue_.flush(channel_.get());
            if (flushed == SendQueue::Flush::kFailed) queue_.clear();
            if (flushed != SendQueue::Flush::kBlocked) watch(false);
        }
        while (!eof_) {
            const Receiver::Received got = receiver_.receive(channel_.get());
            if (got.status == Receiver::Status::kEmpty) break;
            if (got.status == Receiver::Status::kClosed || got.status == Receiver::Status::kFailed) {
                eof_ = true;
                queue_.clear();
                (void)::epoll_ctl(epoll_.get(), EPOLL_CTL_DEL, channel_.get(), nullptr);
                break;
            }
            if (got.status == Receiver::Status::kTruncated) {
                std::fputs("[webview] dropped a truncated event record\n", stderr);
                continue;
            }
            Result<Event> event = decode_event(got.bytes);
            if (event) {
                events.push_back(std::move(*event));
            } else {
                std::fprintf(stderr, "[webview] dropped a malformed event record: %s\n", event.error().message.c_str());
            }
        }
        if (!exited_ && process_->exited(0)) {
            exited_ = true;
            (void)::epoll_ctl(epoll_.get(), EPOLL_CTL_DEL, process_->exit_fd(), nullptr);
        }
        return events;
    }

    int wake_fd() const override { return epoll_.get(); }
    bool running() const override { return !(eof_ && exited_); }

    void close() override {
        if (closing_) return;
        closing_ = true;
        if (!eof_ && !exited_) {
            (void)send(Control::of(ControlOp::kClose));
            if (!queue_.empty()) (void)queue_.flush(channel_.get());
        }
        std::thread([process = process_] { process->finish(); }).detach();
    }

private:
    void watch(bool writable) {
        if (eof_ || writable == watching_output_) return;
        epoll_event event{};
        event.events = EPOLLIN | (writable ? EPOLLOUT : 0u);
        event.data.fd = channel_.get();
        if (::epoll_ctl(epoll_.get(), EPOLL_CTL_MOD, channel_.get(), &event) == 0) watching_output_ = writable;
    }

    UniqueFd channel_;
    std::shared_ptr<Process> process_;
    UniqueFd epoll_;
    SendQueue queue_;
    Receiver receiver_;
    bool eof_ = false, exited_ = false, closing_ = false, watching_output_ = false, overflow_logged_ = false;
};

class FileActions {
public:
    FileActions() : ready_(::posix_spawn_file_actions_init(&actions_) == 0) {}
    FileActions(const FileActions&) = delete;
    FileActions& operator=(const FileActions&) = delete;
    ~FileActions() {
        if (ready_) ::posix_spawn_file_actions_destroy(&actions_);
    }
    // `display` is -1 or above 4, where nothing is put before it is copied.
    bool prepare(int request, int channel, int display) {
        const bool panel = display >= 0;
        return ready_ && ::posix_spawn_file_actions_adddup2(&actions_, request, 0) == 0 &&
               ::posix_spawn_file_actions_adddup2(&actions_, channel, 3) == 0 &&
               (!panel || ::posix_spawn_file_actions_adddup2(&actions_, display, 4) == 0) &&
               ::posix_spawn_file_actions_addclosefrom_np(&actions_, panel ? 5 : 4) == 0 && move(3, kChannelFd) &&
               (!panel || move(4, kDisplayFd));
    }
    const posix_spawn_file_actions_t* get() const { return &actions_; }

private:
    bool move(int from, int to) {
        return ::posix_spawn_file_actions_adddup2(&actions_, from, to) == 0 &&
               ::posix_spawn_file_actions_addclose(&actions_, from) == 0;
    }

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
    bool prepare() {
        sigset_t all;
        sigset_t none;
        sigfillset(&all);
        sigemptyset(&none);
        return ready_ && ::posix_spawnattr_setsigdefault(&attributes_, &all) == 0 &&
               ::posix_spawnattr_setsigmask(&attributes_, &none) == 0 &&
               ::posix_spawnattr_setflags(&attributes_, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) == 0;
    }
    const posix_spawnattr_t* get() const { return &attributes_; }

private:
    posix_spawnattr_t attributes_{};
    bool ready_ = false;
};

Result<fs::path> resolve_helper(const fs::path& helper) {
    char resolved[PATH_MAX];
    struct stat info{};
    if (!helper.is_absolute() || ::realpath(helper.c_str(), resolved) == nullptr || ::stat(resolved, &info) != 0 ||
        !S_ISREG(info.st_mode) || ::access(resolved, X_OK) != 0) {
        return fail("webview helper is not an executable regular file");
    }
    return fs::path(resolved);
}

// A panel's display takes pictures in shared memory only, so everything that would draw on the GPU is off.
void use_panel_display(std::vector<char*>& environment) {
    static std::string values[] = {
        "WAYLAND_SOCKET=" + std::to_string(kDisplayFd), "GDK_BACKEND=wayland", "GSK_RENDERER=cairo",
        "GDK_DISABLE=gl,vulkan,dmabuf"};
    constexpr std::string_view kDropped[] = {"WAYLAND_DISPLAY=", "DISPLAY=", "WEBKIT_DISABLE_COMPOSITING_MODE="};
    const auto replaced = [&](const char* entry) {
        if (entry == nullptr) return true;
        const std::string_view text(entry);
        const std::string_view name = text.substr(0, text.find('=') + 1);
        return std::ranges::contains(kDropped, name) ||
               std::ranges::any_of(values, [&](const std::string& value) { return value.starts_with(name); });
    };
    std::erase_if(environment, replaced);
    for (std::string& value : values) environment.push_back(value.data());
    environment.push_back(nullptr);
}

bool add_watch(int epoll, int fd) {
    epoll_event event{};
    event.events = EPOLLIN;
    event.data.fd = fd;
    return ::epoll_ctl(epoll, EPOLL_CTL_ADD, fd, &event) == 0;
}

}

std::optional<fs::path> find_helper(const runtime::Environment& environment) {
    const fs::path found =
        runtime::FindHelperProgram(environment, "NIGHTCAP_WEBVIEW_HELPER", "nightcap_webview_helper");
    if (found.empty()) return std::nullopt;
    const Result<fs::path> resolved = resolve_helper(found);
    if (!resolved) return std::nullopt;
    return *resolved;
}

Result<std::unique_ptr<Helper>> launch(const fs::path& helper, HelperStart start, UniqueFd display) {
    Result<std::string> url = normalize_host_url(start.url);
    if (!url) {
        wipe(start.sign_in_value);
        return std::unexpected(url.error());
    }
    wipe(start.url);
    start.url = std::move(*url);
    std::optional<std::string> request = encode_start(start);
    wipe(start.sign_in_value);
    if (!request) return fail("webview start request is invalid");
    NIGHTCAP_TRY(program, resolve_helper(helper));
    Result<UniqueFd> memfd = request_file(*request);
    wipe(*request);
    if (!memfd) return std::unexpected(memfd.error());
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) {
        return fail("cannot create private webview control channel");
    }
    UniqueFd ours = above_stdio(UniqueFd(ends[0]));
    UniqueFd theirs = above_stdio(UniqueFd(ends[1]));
    if (ours.get() < 0 || theirs.get() < 0 || ::fcntl(ours.get(), F_SETFL, O_NONBLOCK) != 0) {
        return fail("cannot prepare private webview control channel");
    }
    const bool panel = display.get() >= 0;
    if (panel) display = UniqueFd(::fcntl(display.get(), F_DUPFD_CLOEXEC, 5));
    if (panel && display.get() < 0) return fail("cannot prepare a panel's display");
    FileActions actions;
    SpawnAttributes attributes;
    if (!actions.prepare(memfd->get(), theirs.get(), display.get()) || !attributes.prepare()) {
        return fail("cannot initialize webview helper process: " + error_text(errno));
    }
    std::string path = program.string();
    char* argv[] = {path.data(), nullptr};
    std::vector<char*> envp = runtime::HelperEnvironment(environ);
    if (panel) use_panel_display(envp);
    pid_t pid = -1;
    const int spawned = ::posix_spawn(&pid, path.c_str(), actions.get(), attributes.get(), argv, envp.data());
    if (spawned != 0) return fail("cannot start webview helper: " + error_text(spawned));
    theirs = UniqueFd();
    display = UniqueFd();
    *memfd = UniqueFd();
    UniqueFd pidfd(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
    if (pidfd.get() >= 0) (void)::fcntl(pidfd.get(), F_SETFD, FD_CLOEXEC);
    auto process = std::make_shared<Process>(pid, std::move(pidfd));
    UniqueFd epoll(::epoll_create1(EPOLL_CLOEXEC));
    if (epoll.get() < 0 || process->exit_fd() < 0 || !add_watch(epoll.get(), ours.get()) ||
        !add_watch(epoll.get(), process->exit_fd())) {
        process->signal(SIGKILL);
        std::thread([process] { process->finish(); }).detach();
        return fail("cannot own webview helper process: " + error_text(errno));
    }
    return std::unique_ptr<Helper>(
        std::make_unique<SpawnedHelper>(std::move(ours), std::move(process), std::move(epoll)));
}

}
