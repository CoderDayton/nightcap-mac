// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

#include "nightcap/diagnostics/support_bundle.h"
#include "process.h"

namespace nightcap::diagnostics {
namespace {

namespace fs = std::filesystem;

constexpr auto kSettleStep = std::chrono::milliseconds(100);
constexpr int kSettleRounds = 30;
constexpr auto kStartGrace = std::chrono::seconds(5);

std::atomic<int> g_watch_fd{-1};

void send_record(char kind, int value) noexcept {
  const int fd = g_watch_fd.load(std::memory_order_acquire);
  if (fd < 0) return;
  const char record[2] = {kind, static_cast<char>(value & 0xff)};
  (void)::send(fd, record, sizeof record, MSG_NOSIGNAL | MSG_DONTWAIT);
}

std::optional<std::uintmax_t> size_of(const fs::path& path) {
  struct stat info {};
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
  }
  partial_.erase(0, at);
}

std::optional<SupportBundleRequest> SupportRecords::Request() const {
  if (crash_) return SupportBundleRequest{SupportReason::kCrash, 128 + crash_->value, {}};
  if (exit_ && exit_->value != 0) return SupportBundleRequest{SupportReason::kExitFailure, exit_->value, {}};
  return std::nullopt;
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
  const ScopedFileDescriptor first(ends[0]);
  const ScopedFileDescriptor second(ends[1]);
  NIGHTCAP_TRY(ours, SpareCopy(first.get()));
  NIGHTCAP_TRY(theirs, SpareCopy(second.get()));
  std::optional<ScopedFileDescriptor> output;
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
    if (!starts_with_any(entry, {"NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON", kSupportWatchVariable, kSupportLogVariable})) {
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

}
