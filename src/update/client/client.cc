// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "nightcap/update/client.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "nightcap/base/scoped_file_descriptor.h"
#include "nightcap/runtime/helper_environment.h"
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
constexpr auto kTerminateGrace = std::chrono::seconds(5);
constexpr int kFallbackPollMilliseconds = 50;
constexpr std::array<std::string_view, 5> kReplacedVariables = {
    "NIGHTCAP_CONFIG_ROOT", "NIGHTCAP_DATA_ROOT", "NIGHTCAP_CACHE_ROOT", "NIGHTCAP_STATE_ROOT",
    "NIGHTCAP_UPDATE_PROGRESS_FD"};

bool enabled(const runtime::Environment& environment, std::string_view name) {
  const auto value = environment.Get(name);
  return value && !value->empty() && *value != "0";
}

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
  struct stat info {};
  if (::lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return false;
  return ::access(path.c_str(), X_OK) == 0;
}

std::optional<fs::path> first_runnable(std::initializer_list<fs::path> candidates) {
  for (const fs::path& candidate : candidates) {
    if (runnable(candidate)) return candidate;
  }
  return std::nullopt;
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
  return first_runnable({directory / kUpdaterName, directory / ".." / "update" / kUpdaterName,
                         directory / ".." / "libexec" / "nightcap" / kUpdaterName,
                         directory / ".." / NIGHTCAP_INSTALL_LIBDIR / "nightcap" / kUpdaterName});
}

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
  ProgressWindow() = default;
  ProgressWindow(const ProgressWindow&) = delete;
  ProgressWindow& operator=(const ProgressWindow&) = delete;
  ~ProgressWindow() { finish(); }

  void open(const runtime::Environment& environment) {
    for (const char* name : {"NIGHTCAP_DISABLE_UPDATE_PROGRESS", "NIGHTCAP_DISABLE_FAILURE_DIALOG",
                             "NIGHTCAP_ISOLATED_CANARY", "NIGHTCAP_HEADLESS"}) {
      if (enabled(environment, name)) return;
    }
    if (!environment.HasNonEmpty("DISPLAY") && !environment.HasNonEmpty("WAYLAND_DISPLAY")) return;
    const fs::path helper =
        runtime::FindHelperProgram(environment, "NIGHTCAP_UPDATE_PROGRESS_HELPER", "nightcap_failure_dialog");
    if (helper.empty()) return;
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) != 0) return;
    ScopedFileDescriptor ours(ends[0]);
    ScopedFileDescriptor theirs(ends[1]);
    if (ours.get() <= 2) {
      ScopedFileDescriptor moved(::fcntl(ours.get(), F_DUPFD_CLOEXEC, 3));
      if (moved.get() < 0) return;
      ours = std::move(moved);
    }
    FileActions actions;
    if (!actions.dup2(theirs.get(), 0)) return;
    std::vector<char*> envp = runtime::BuildHelperEnvironment(environ);
    std::string program = helper.string();
    std::string flag = "--progress-monitor";
    char* argv[] = {program.data(), flag.data(), nullptr};
    pid_t pid = -1;
    if (::posix_spawn(&pid, helper.c_str(), actions.get(), nullptr, argv, envp.data()) != 0) return;
    channel_ = std::move(ours);
    helper_ = pid;
  }

  int channel() const { return channel_.get(); }

  void finish() {
    if (channel_.get() >= 0) {
      (void)::send(channel_.get(), "S", 1, MSG_NOSIGNAL);
      (void)::shutdown(channel_.get(), SHUT_RDWR);
      channel_ = ScopedFileDescriptor();
    }
    if (helper_ > 0) {
      int status = 0;
      (void)wait_status_of(helper_, status);
      helper_ = -1;
    }
  }

 private:
  ScopedFileDescriptor channel_;
  pid_t helper_ = -1;
};

Result<int> run_updater(const fs::path& updater, std::vector<std::string> environment, ProgressWindow& window) {
  int pipe_ends[2] = {-1, -1};
  const bool relay = ::pipe2(pipe_ends, O_CLOEXEC) == 0;
  ScopedFileDescriptor read_end(relay ? pipe_ends[0] : -1);
  ScopedFileDescriptor write_end(relay ? pipe_ends[1] : -1);
  FileActions actions;
  if (relay && !actions.dup2(write_end.get(), STDERR_FILENO)) {
    return fail("cannot start the updater: " + error_text(ENOMEM));
  }
  if (window.channel() >= 0 && !actions.dup2(window.channel(), window.channel())) {
    return fail("cannot start the updater: " + error_text(ENOMEM));
  }
  pid_t pid = -1;
  const int spawned =
      spawn(pid, updater, {"update", "--startup-preflight"}, environment, actions.get(), nullptr);
  write_end = ScopedFileDescriptor();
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
  read_end = ScopedFileDescriptor();
  int status = 0;
  if (const int waited = wait_status_of(pid, status); waited != 0) {
    return fail("cannot wait for the updater: " + error_text(waited));
  }
  window.finish();
  output.finish();
  if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return 0;
  return fail(exit_details(status, output.failure()));
}

void lower_priority() {
  const auto thread = static_cast<id_t>(::gettid());
  errno = 0;
  int current = ::getpriority(PRIO_PROCESS, thread);
  if (current == -1 && errno != 0) current = 0;
  (void)::setpriority(PRIO_PROCESS, thread, std::min(current + 10, 19));
  (void)::syscall(SYS_ioprio_set, 1, ::gettid(), (2 << 13) | 7);
}

int milliseconds_until(Clock::time_point deadline) {
  const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
  return static_cast<int>(std::clamp<long long>(left, 0, INT_MAX));
}

void pause_after_poll_error() { std::this_thread::sleep_for(std::chrono::milliseconds(kFallbackPollMilliseconds)); }

bool sleep_or_stop(int wake, std::chrono::milliseconds duration) {
  const Clock::time_point deadline = Clock::now() + duration;
  for (;;) {
    pollfd entry{wake, POLLIN, 0};
    const int ready = ::poll(&entry, 1, milliseconds_until(deadline));
    if (ready > 0) return true;
    if (ready < 0 && errno != EINTR) pause_after_poll_error();
    if (Clock::now() >= deadline) return false;
  }
}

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

bool run_background_check(const fs::path& updater, std::vector<std::string>& environment, int wake) {
  SpawnAttributes attributes;
  if (!attributes.reset_signals()) {
    std::fprintf(stderr, "  [update] cannot start the background check: %s\n", std::strerror(ENOMEM));
    return false;
  }
  const Clock::time_point started = Clock::now();
  pid_t pid = -1;
  if (const int spawned = spawn(pid, updater, {"update", "--download-only"}, environment, nullptr, attributes.get());
      spawned != 0) {
    std::fprintf(stderr, "  [update] cannot start the background check: %s\n", std::strerror(spawned));
    return false;
  }
  const ScopedFileDescriptor pidfd(static_cast<int>(::syscall(SYS_pidfd_open, pid, 0)));
  if (wait_child(pid, pidfd.get(), wake, std::nullopt) != Waited::kExited) {
    (void)::kill(pid, SIGTERM);
    if (wait_child(pid, pidfd.get(), -1, Clock::now() + kTerminateGrace) != Waited::kExited) {
      (void)::kill(pid, SIGKILL);
    }
  }
  int status = 0;
  rusage usage{};
  while (::wait4(pid, &status, 0, &usage) < 0 && errno == EINTR) {
  }
  const double seconds = std::chrono::duration<double>(Clock::now() - started).count();
  const double cpu = static_cast<double>(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) +
                     static_cast<double>(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  std::fprintf(stderr, "  [update] background check took %.1f s, %.1f s CPU, peak %ld MiB, status %d\n", seconds,
               cpu, usage.ru_maxrss / 1024, code);
  return true;
}

void background_worker(fs::path updater, std::vector<std::string> environment, BackgroundSchedule schedule,
                       int wake, std::atomic<int>* runs) {
  lower_priority();
  if (sleep_or_stop(wake, schedule.first)) return;
  for (;;) {
    if (run_background_check(updater, environment, wake)) runs->fetch_add(1, std::memory_order_acq_rel);
    if (sleep_or_stop(wake, schedule.every)) return;
  }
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
    if (!rest.empty() && !rest.starts_with(kWarningPrefix)) failure_ = std::string(utf8_prefix(rest, kFailureLimit));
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
      return sentence(text.substr(split + kClause.size())) + ".\n\nDetails: " + std::string(text.substr(0, split));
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

fs::path active_client_executable(const runtime::Paths& paths) {
  const runtime::TextRead state =
      runtime::ReadTextFile(paths.data_root() / "current.json", true, kMaximumStateBytes);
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
  const fs::path executable =
      paths.data_root() / "payloads" / id / "RobloxPlayer.app" / "Contents" / "MacOS" / "RobloxPlayer";
  std::error_code error;
  return fs::is_regular_file(executable, error) ? executable : fs::path();
}

BackgroundUpdate::~BackgroundUpdate() { stop(); }

void BackgroundUpdate::start(const runtime::Environment& environment, const runtime::Paths& paths,
                             BackgroundSchedule schedule) {
  const std::lock_guard lock(mutex_);
  if (worker_.joinable()) return;
  if (schedule.first < std::chrono::milliseconds(0) || schedule.every <= std::chrono::milliseconds(0)) return;
  if (enabled(environment, "NIGHTCAP_SKIP_UPDATE_CHECK") || enabled(environment, "NIGHTCAP_ISOLATED_CANARY")) return;
  auto updater = find_updater(environment);
  if (!updater) return;
  const int wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (wake < 0) return;
  std::vector<std::string> child =
      child_environment(paths, {"NIGHTCAP_UPDATE_PARENT_PID=" + std::to_string(::getpid())});
  try {
    worker_ = std::thread(background_worker, std::move(*updater), std::move(child), schedule, wake, &runs_);
  } catch (const std::system_error&) {
    ::close(wake);
    return;
  }
  wake_ = wake;
}

void BackgroundUpdate::stop() {
  const std::lock_guard lock(mutex_);
  if (!worker_.joinable()) return;
  const std::uint64_t one = 1;
  while (::write(wake_, &one, sizeof(one)) < 0 && errno == EINTR) {
  }
  worker_.join();
  ::close(wake_);
  wake_ = -1;
}

}
