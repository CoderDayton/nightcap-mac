// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "log_writer.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/diagnostics/session_log.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::diagnostics {
namespace {

constexpr std::size_t kReadBytes = 32 * 1024;
constexpr std::size_t kForcedFlushBytes = 2 * instance::kMaximumLaunchLinkBytes;
constexpr std::size_t kTerminalQueueBytes = 1024 * 1024;
constexpr auto kFinalDrain = std::chrono::seconds(1);

class FileSink {
public:
    FileSink(int fd, std::uint64_t cap) : fd_(fd), cap_(cap) {}

    void Write(std::string_view text) {
        if (!enabled_ || text.empty()) return;
        if (written_ + text.size() > cap_) {
            (void)runtime::WriteAll(fd_, kLogTruncatedLine);
            enabled_ = false;
            return;
        }
        if (!runtime::WriteAll(fd_, text)) {
            enabled_ = false;
            return;
        }
        written_ += text.size();
    }

private:
    int fd_;
    std::uint64_t cap_;
    std::uint64_t written_ = 0;
    bool enabled_ = true;
};

// The terminal copy of one stream. A terminal that stops reading (paused, or a
// pipe nobody drains) must never stop the game's pipes from being read, or the
// game blocks in write() holding the stdio lock. Output queues here and is
// written only when the terminal takes it; past the cap it is left out here,
// and the session log still gets all of it.
class TerminalSink {
public:
    explicit TerminalSink(int fd) : fd_(fd) {
        if (fd_ < 0) return;
        struct stat info{};
        if (::fstat(fd_, &info) == 0 && S_ISREG(info.st_mode)) return;
        // A fresh open file description, so the shell's terminal stays blocking.
        const std::string self = "/proc/self/fd/" + std::to_string(fd_);
        const int reopened = ::open(self.c_str(), O_WRONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        if (reopened >= 0) {
            owned_ = fd_ = reopened;
        } else {
            shared_ = true;  // e.g. a tty owned by another user after su
        }
    }
    ~TerminalSink() {
        if (owned_ >= 0) ::close(owned_);
    }
    TerminalSink(const TerminalSink&) = delete;
    TerminalSink& operator=(const TerminalSink&) = delete;

    bool Waiting() const { return fd_ >= 0 && sent_ < queue_.size(); }
    int fd() const { return fd_; }
    bool HasDropped() const { return fd_ >= 0 && dropped_ > 0; }

    void Add(std::string_view text) {
        if (fd_ < 0) return;
        if (queue_.size() - sent_ + text.size() > kTerminalQueueBytes) {
            dropped_ += text.size();
            return;
        }
        NoteDropped();
        queue_.append(text);
        if (!text.empty()) line_open_ = text.back() != '\n';
        if (Ready(0)) Send();
    }

    void Send() {
        while (Waiting()) {
            const ssize_t wrote = Write(queue_.data() + sent_, queue_.size() - sent_);
            if (wrote < 0) {
                if (errno == EINTR) continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK) Close();
                break;
            }
            if (wrote == 0) break;  // no progress: wait for the next POLLOUT instead of spinning
            sent_ += static_cast<std::size_t>(wrote);
        }
        if (sent_ == queue_.size()) {
            queue_.clear();
            sent_ = 0;
        } else if (sent_ > kTerminalQueueBytes / 2) {
            queue_.erase(0, sent_);
            sent_ = 0;
        }
    }

    void Close() {
        fd_ = -1;
        queue_.clear();
        sent_ = 0;
    }

    // Hands over what is left, unless the terminal keeps refusing it.
    void Drain(std::chrono::steady_clock::time_point deadline) {
        if (fd_ >= 0) NoteDropped();
        while (Waiting()) {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0 || !Ready(static_cast<int>(left.count()))) return;
            Send();
        }
    }

private:
    // A shared descriptor is the shell's too, so O_NONBLOCK is set only for the
    // write itself. A terminal with less room than the write would otherwise
    // block us even after POLLOUT. If the flag can't be set, the terminal copy
    // stops rather than risk blocking.
    ssize_t Write(const char* data, std::size_t size) {
        if (!shared_) return ::write(fd_, data, size);
        const int flags = ::fcntl(fd_, F_GETFL);
        if (flags < 0 || ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK) < 0) {
            errno = EBADF;
            return -1;
        }
        const ssize_t wrote = ::write(fd_, data, size);
        const int saved = errno;
        (void)::fcntl(fd_, F_SETFL, flags);
        errno = saved;
        return wrote;
    }

    void NoteDropped() {
        if (dropped_ == 0) return;
        if (line_open_) queue_ += '\n';
        queue_ += "[nightcap] the terminal fell behind; " + std::to_string(dropped_) +
                  " bytes are left out here and kept in the session log\n";
        dropped_ = 0;
        line_open_ = false;
    }

    bool Ready(int timeout_ms) const {
        pollfd entry{fd_, POLLOUT, 0};
        return ::poll(&entry, 1, timeout_ms) > 0 && (entry.revents & POLLOUT) != 0;
    }

    int fd_;
    int owned_ = -1;
    bool shared_ = false;  // writing through the caller's own descriptor
    std::string queue_;
    std::size_t sent_ = 0;
    std::uint64_t dropped_ = 0;
    bool line_open_ = false;  // the last queued text ended mid-line
};

struct Stream {
    int in = -1;
    TerminalSink out;
    std::string pending;
    bool open = true;
};

void flush_lines(Stream& stream, FileSink& sink) {
    const std::size_t last = stream.pending.rfind('\n');
    if (last != std::string::npos) {
        sink.Write(instance::redact_launch_links(std::string_view(stream.pending).substr(0, last + 1)));
        stream.pending.erase(0, last + 1);
    }
    if (stream.pending.size() > kForcedFlushBytes) {
        sink.Write(instance::redact_launch_links(stream.pending));
        stream.pending.clear();
    }
}

void finish(Stream& stream, FileSink& sink) {
    stream.open = false;
    if (!stream.pending.empty()) sink.Write(instance::redact_launch_links(stream.pending));
    stream.pending.clear();
}

void pump(Stream& stream, FileSink& sink, std::array<char, kReadBytes>& buffer) {
    const ssize_t got = ::read(stream.in, buffer.data(), buffer.size());
    if (got < 0) {
        if (errno == EINTR || errno == EAGAIN) return;
        finish(stream, sink);
        return;
    }
    if (got == 0) {
        finish(stream, sink);
        return;
    }
    const std::string_view chunk(buffer.data(), static_cast<std::size_t>(got));
    stream.out.Add(chunk);
    stream.pending.append(chunk);
    flush_lines(stream, sink);
}

}

void RunLogWriterLoop(const LogWriterFds& fds, std::uint64_t byte_cap) {
    FileSink sink(fds.file, byte_cap);
    std::array<Stream, 2> streams = {
        Stream{fds.stdout_in, TerminalSink(fds.stdout_out), {}, true},
        Stream{fds.stderr_in, TerminalSink(fds.stderr_out), {}, true}};
    std::array<char, kReadBytes> buffer{};
    for (;;) {
        std::vector<pollfd> entries;
        std::vector<Stream*> readers;
        std::vector<TerminalSink*> writers;
        for (Stream& stream : streams) {
            if (!stream.open) continue;
            entries.push_back({stream.in, POLLIN, 0});
            readers.push_back(&stream);
        }
        if (entries.empty()) break;
        for (Stream& stream : streams) {
            if (!stream.out.Waiting()) continue;
            entries.push_back({stream.out.fd(), POLLOUT, 0});
            writers.push_back(&stream.out);
        }
        const int ready = ::poll(entries.data(), entries.size(), -1);
        if (ready < 0) {
            if (errno == EINTR) continue;
            for (Stream* stream : readers) finish(*stream, sink);
            break;
        }
        for (std::size_t i = 0; i < readers.size(); ++i) {
            if (entries[i].revents != 0) pump(*readers[i], sink, buffer);
        }
        for (std::size_t i = 0; i < writers.size(); ++i) {
            const short events = entries[readers.size() + i].revents;
            if ((events & (POLLERR | POLLNVAL)) != 0) {
                writers[i]->Close();
            } else if (events != 0) {
                writers[i]->Send();
            }
        }
    }
    (void)::fsync(fds.file);
    // Short turns each, so a stalled stdout cannot use up stderr's share.
    const auto deadline = std::chrono::steady_clock::now() + kFinalDrain;
    const auto unsent = [](const Stream& stream) { return stream.out.Waiting() || stream.out.HasDropped(); };
    for (auto now = std::chrono::steady_clock::now(); now < deadline && std::ranges::any_of(streams, unsent);
         now = std::chrono::steady_clock::now()) {
        const auto turn = std::min(deadline, now + std::chrono::milliseconds(50));
        for (Stream& stream : streams) stream.out.Drain(turn);
    }
}

int RunSessionLogWriter(int argc, char** argv) {
    for (const int sig : {SIGPIPE, SIGINT, SIGTERM, SIGHUP}) ::signal(sig, SIG_IGN);
    std::uint64_t cap = kSessionLogByteCap;
    if (argc >= 3) {
        const std::string_view text(argv[2]);
        std::uint64_t parsed = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
        if (error == std::errc() && end == text.data() + text.size() && parsed > 0) cap = parsed;
    }
    RunLogWriterLoop(LogWriterFds{}, cap);
    ::close(kWriterFileFd);
    return 0;
}

}
