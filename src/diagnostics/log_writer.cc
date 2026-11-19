// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "log_writer.h"

#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <charconv>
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

struct Stream {
  int in = -1;
  int out = -1;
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
  if (stream.out >= 0 && !runtime::WriteAll(stream.out, chunk)) stream.out = -1;
  stream.pending.append(chunk);
  flush_lines(stream, sink);
}

}

void RunLogWriterLoop(const LogWriterFds& fds, std::uint64_t byte_cap) {
  FileSink sink(fds.file, byte_cap);
  std::array<Stream, 2> streams = {Stream{fds.stdout_in, fds.stdout_out, {}, true},
                                   Stream{fds.stderr_in, fds.stderr_out, {}, true}};
  std::array<char, kReadBytes> buffer{};
  for (;;) {
    std::vector<pollfd> entries;
    std::vector<Stream*> owners;
    for (Stream& stream : streams) {
      if (!stream.open) continue;
      entries.push_back({stream.in, POLLIN, 0});
      owners.push_back(&stream);
    }
    if (entries.empty()) break;
    const int ready = ::poll(entries.data(), entries.size(), -1);
    if (ready < 0) {
      if (errno == EINTR) continue;
      for (Stream* stream : owners) finish(*stream, sink);
      break;
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (entries[i].revents != 0) pump(*owners[i], sink, buffer);
    }
  }
  (void)::fsync(fds.file);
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
