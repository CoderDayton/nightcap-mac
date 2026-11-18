// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/session_log.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include "nightcap/perf/host_hardware.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/instance/launch_link.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::runtime {
namespace {

bool Enabled(const Environment& environment, std::string_view name) {
  const auto value = environment.Get(name);
  return value.has_value() && !value->empty() && *value != "0";
}

std::string LocalTimestamp(std::chrono::system_clock::time_point timestamp,
                           std::string_view format) {
  const std::time_t raw = std::chrono::system_clock::to_time_t(timestamp);
  std::tm local = {};
  if (localtime_r(&raw, &local) == nullptr) return "unknown";
  std::array<char, 64> output{};
  const std::string owned_format(format);
  if (std::strftime(output.data(), output.size(), owned_format.c_str(),
                    &local) == 0) {
    return "unknown";
  }
  return output.data();
}

std::string IsoLocalTimestamp(std::chrono::system_clock::time_point timestamp) {
  std::string formatted = LocalTimestamp(timestamp, "%Y-%m-%dT%H:%M:%S%z");
  if (formatted.size() >= 5) {
    const std::size_t offset = formatted.size() - 5;
    if ((formatted[offset] == '+' || formatted[offset] == '-') &&
        formatted[offset + 1] >= '0' && formatted[offset + 1] <= '9' &&
        formatted[offset + 2] >= '0' && formatted[offset + 2] <= '9' &&
        formatted[offset + 3] >= '0' && formatted[offset + 3] <= '9' &&
        formatted[offset + 4] >= '0' && formatted[offset + 4] <= '9') {
      formatted.insert(formatted.size() - 2, ":");
    }
  }
  return formatted;
}

bool EnsurePrivateDirectory(const std::filesystem::path& directory,
                            std::string* error) {
  std::error_code filesystem_error;
  std::filesystem::create_directories(directory, filesystem_error);
  if (filesystem_error) {
    *error =
        "cannot create session log directory: " + filesystem_error.message();
    return false;
  }
  const auto status =
      std::filesystem::symlink_status(directory, filesystem_error);
  if (filesystem_error || !std::filesystem::is_directory(status) ||
      std::filesystem::is_symlink(status)) {
    *error = "session log directory is invalid or a symlink";
    return false;
  }
  std::filesystem::permissions(directory, std::filesystem::perms::owner_all,
                               std::filesystem::perm_options::replace,
                               filesystem_error);
  if (filesystem_error) {
    *error = "cannot make session log directory private: " +
             filesystem_error.message();
    return false;
  }
  return true;
}

int CreateSessionFile(const std::filesystem::path& sessions,
                      std::chrono::system_clock::time_point started_at,
                      std::filesystem::path* path, std::string* error) {
  const std::string timestamp = LocalTimestamp(started_at, "%Y-%m-%d_%H-%M-%S");
  for (int collision = 1; collision <= 999; ++collision) {
    const std::string suffix =
        collision == 1 ? std::string() : "-" + std::to_string(collision);
    const std::filesystem::path candidate =
        sessions / (timestamp + suffix + ".log");
    const int descriptor =
        open(candidate.c_str(),
             O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor >= 0) {
      *path = candidate;
      return descriptor;
    }
    if (errno != EEXIST) {
      *error =
          "cannot create session log: " + std::string(std::strerror(errno));
      return -1;
    }
  }
  *error = "too many Nightcap sessions started in the same second";
  return -1;
}

bool UpdateLatestLink(const std::filesystem::path& logs_root,
                      const std::filesystem::path& session,
                      std::string* warning) {
  const std::filesystem::path latest = logs_root / "latest.log";
  const std::filesystem::path temporary =
      logs_root / (".latest.log." + std::to_string(getpid()));
  const std::filesystem::path target =
      std::filesystem::path("sessions") / session.filename();
  (void)unlink(temporary.c_str());
  if (symlink(target.c_str(), temporary.c_str()) != 0) {
    if (link(session.c_str(), temporary.c_str()) != 0) {
      *warning =
          "cannot update latest.log: " + std::string(std::strerror(errno));
      return false;
    }
  }
  if (rename(temporary.c_str(), latest.c_str()) != 0) {
    *warning =
        "cannot replace latest.log: " + std::string(std::strerror(errno));
    (void)unlink(temporary.c_str());
    return false;
  }
  return true;
}

void RunTeeProcess(int stdout_reader, int stderr_reader, int log_descriptor,
                   int original_stdout, int original_stderr) {
  (void)signal(SIGPIPE, SIG_IGN);
  (void)signal(SIGINT, SIG_IGN);
  (void)signal(SIGTERM, SIG_IGN);
  (void)signal(SIGHUP, SIG_IGN);

  struct Source {
    int reader;
    int output;
    bool active;
    bool output_active;
    std::string pending;
  };
  std::array<Source, 2> sources = {
      {{stdout_reader, original_stdout, true, true, {}},
       {stderr_reader, original_stderr, true, true, {}}}};
  bool log_active = true;
  const auto log_lines = [&](std::string& pending, bool everything) {
    std::size_t end = pending.rfind('\n');
    end = end == std::string::npos ? 0 : end + 1;
    if (everything || pending.size() > 2 * instance::kMaximumLaunchLinkBytes) end = pending.size();
    if (end == 0) return;
    if (log_active &&
        !WriteAll(log_descriptor, instance::redact_launch_links(std::string_view(pending).substr(0, end)))) {
      log_active = false;
    }
    pending.erase(0, end);
  };
  std::array<char, 32768> buffer{};
  while (sources[0].active || sources[1].active) {
    std::array<pollfd, 2> descriptors = {
        {{sources[0].reader, POLLIN, 0}, {sources[1].reader, POLLIN, 0}}};
    if (!sources[0].active) descriptors[0].fd = -1;
    if (!sources[1].active) descriptors[1].fd = -1;
    const int poll_result = poll(descriptors.data(), descriptors.size(), -1);
    if (poll_result < 0) {
      if (errno == EINTR) continue;
      break;
    }
    for (std::size_t index = 0; index < sources.size(); ++index) {
      Source& source = sources[index];
      if (!source.active ||
          (descriptors[index].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
        continue;
      }
      const ssize_t bytes = read(source.reader, buffer.data(), buffer.size());
      if (bytes > 0) {
        const std::size_t size = static_cast<std::size_t>(bytes);
        source.pending.append(buffer.data(), size);
        log_lines(source.pending, false);
        if (source.output_active &&
            !WriteAll(source.output, std::string_view(buffer.data(), size))) {
          source.output_active = false;
        }
      } else if (bytes == 0 || errno != EINTR) {
        log_lines(source.pending, true);
        close(source.reader);
        source.reader = -1;
        source.active = false;
      }
    }
  }
  if (log_active) (void)fsync(log_descriptor);
  close(log_descriptor);
  close(original_stdout);
  close(original_stderr);
}

// The writer outlives its parent while any child holds the pipes, so it keeps
// only its own descriptors: an inherited one, such as the instance lock, would
// stay held that long.
void CloseOtherDescriptors(std::array<int, 5> keep) {
  std::sort(keep.begin(), keep.end());
  unsigned int first = 3;
  for (const int descriptor : keep) {
    const auto kept = static_cast<unsigned int>(descriptor);
    if (descriptor < 3 || kept < first) continue;
    if (kept > first) (void)close_range(first, kept - 1, 0);
    first = kept + 1;
  }
  (void)close_range(first, ~0U, 0);
}

std::filesystem::path ExecutablePath() {
  std::array<char, 4097> path{};
  const ssize_t size = readlink("/proc/self/exe", path.data(), path.size() - 1);
  if (size <= 0 || static_cast<std::size_t>(size) >= path.size()) return {};
  path[static_cast<std::size_t>(size)] = '\0';
  return path.data();
}

bool IsWithin(const std::filesystem::path& child,
              const std::filesystem::path& parent) {
  const auto relative = child.lexically_relative(parent);
  return !relative.empty() && !relative.is_absolute() &&
         *relative.begin() != "..";
}

std::string DisplayPath(const std::filesystem::path& path,
                        const Paths& paths) {
  if (path.empty()) return "unknown";
  if (IsWithin(path, paths.home())) {
    return (std::filesystem::path("~") / path.lexically_relative(paths.home()))
        .string();
  }
  return path.string();
}

std::string PackageKind(const Environment& environment,
                        const std::filesystem::path& executable) {
  if (environment.HasNonEmpty("FLATPAK_ID")) return "flatpak";
  if (environment.HasNonEmpty("APPIMAGE")) return "appimage";
  if (environment.HasNonEmpty("APPDIR")) return "portable";
  const std::string path = executable.string();
  if (path.rfind("/usr/", 0) == 0 || path.rfind("/opt/", 0) == 0 ||
      path.rfind("/app/", 0) == 0) {
    return "system-install";
  }
  return "local-build";
}

std::string DisplayServer(const Environment& environment) {
  if (environment.HasNonEmpty("WAYLAND_DISPLAY")) return "wayland";
  if (environment.HasNonEmpty("DISPLAY")) return "x11";
  return "none";
}

}  // namespace

SessionLog::~SessionLog() { Stop(); }

SessionLog::SessionLog(SessionLog&& other) noexcept {
  *this = std::move(other);
}

SessionLog& SessionLog::operator=(SessionLog&& other) noexcept {
  if (this == &other) return *this;
  Stop();
  attempted_ = other.attempted_;
  active_ = other.active_;
  original_stdout_ = other.original_stdout_;
  original_stderr_ = other.original_stderr_;
  logger_process_ = other.logger_process_;
  started_at_ = other.started_at_;
  path_ = std::move(other.path_);
  latest_path_ = std::move(other.latest_path_);
  error_ = std::move(other.error_);
  warning_ = std::move(other.warning_);
  other.attempted_ = false;
  other.active_ = false;
  other.original_stdout_ = -1;
  other.original_stderr_ = -1;
  other.logger_process_ = -1;
  return *this;
}

SessionLog SessionLog::Start(const Environment& environment,
                             const Paths& paths,
                             std::chrono::system_clock::time_point started_at) {
  SessionLog result;
  result.started_at_ = started_at;
  if (Enabled(environment, "NIGHTCAP_DISABLE_SESSION_LOG")) {
    return result;
  }
  result.attempted_ = true;
  std::cout.flush();
  std::cerr.flush();
  (void)fflush(nullptr);

  const std::filesystem::path sessions = paths.logs_root() / "sessions";
  if (!EnsurePrivateDirectory(paths.logs_root(), &result.error_) ||
      !EnsurePrivateDirectory(sessions, &result.error_)) {
    return result;
  }
  const int log_descriptor =
      CreateSessionFile(sessions, started_at, &result.path_, &result.error_);
  if (log_descriptor < 0) return result;
  result.latest_path_ = paths.logs_root() / "latest.log";

  std::array<int, 2> stdout_pipe = {-1, -1};
  std::array<int, 2> stderr_pipe = {-1, -1};
  result.original_stdout_ = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
  result.original_stderr_ = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
  if (result.original_stdout_ < 0 || result.original_stderr_ < 0 ||
      pipe2(stdout_pipe.data(), O_CLOEXEC) != 0 ||
      pipe2(stderr_pipe.data(), O_CLOEXEC) != 0) {
    result.error_ = "cannot prepare session log streams: " +
                    std::string(std::strerror(errno));
    if (stdout_pipe[0] >= 0) close(stdout_pipe[0]);
    if (stdout_pipe[1] >= 0) close(stdout_pipe[1]);
    if (stderr_pipe[0] >= 0) close(stderr_pipe[0]);
    if (stderr_pipe[1] >= 0) close(stderr_pipe[1]);
    if (result.original_stdout_ >= 0) close(result.original_stdout_);
    if (result.original_stderr_ >= 0) close(result.original_stderr_);
    result.original_stdout_ = -1;
    result.original_stderr_ = -1;
    close(log_descriptor);
    (void)unlink(result.path_.c_str());
    return result;
  }

  const pid_t child = fork();
  if (child < 0) {
    result.error_ =
        "cannot start session log writer: " + std::string(std::strerror(errno));
    close(stdout_pipe[0]);
    close(stdout_pipe[1]);
    close(stderr_pipe[0]);
    close(stderr_pipe[1]);
    close(result.original_stdout_);
    close(result.original_stderr_);
    result.original_stdout_ = -1;
    result.original_stderr_ = -1;
    close(log_descriptor);
    (void)unlink(result.path_.c_str());
    return result;
  }
  if (child == 0) {
    close(stdout_pipe[1]);
    close(stderr_pipe[1]);
    CloseOtherDescriptors({stdout_pipe[0], stderr_pipe[0], log_descriptor,
                           result.original_stdout_, result.original_stderr_});
    RunTeeProcess(stdout_pipe[0], stderr_pipe[0], log_descriptor,
                  result.original_stdout_, result.original_stderr_);
    _exit(0);
  }

  close(stdout_pipe[0]);
  close(stderr_pipe[0]);
  close(log_descriptor);
  int redirect_error = 0;
  const bool stdout_redirected =
      dup2(stdout_pipe[1], STDOUT_FILENO) == STDOUT_FILENO;
  if (!stdout_redirected) redirect_error = errno;
  const bool stderr_redirected =
      dup2(stderr_pipe[1], STDERR_FILENO) == STDERR_FILENO;
  if (!stderr_redirected && redirect_error == 0) redirect_error = errno;
  close(stdout_pipe[1]);
  close(stderr_pipe[1]);
  if (!stdout_redirected || !stderr_redirected) {
    if (stdout_redirected) {
      (void)dup2(result.original_stdout_, STDOUT_FILENO);
    }
    if (stderr_redirected) {
      (void)dup2(result.original_stderr_, STDERR_FILENO);
    }
    close(result.original_stdout_);
    close(result.original_stderr_);
    result.original_stdout_ = -1;
    result.original_stderr_ = -1;
    while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
    }
    result.error_ = "cannot activate session log streams: " +
                    std::string(std::strerror(redirect_error));
    (void)unlink(result.path_.c_str());
    return result;
  }
  (void)setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);

  result.logger_process_ = static_cast<int>(child);
  result.active_ = true;
  (void)UpdateLatestLink(paths.logs_root(), result.path_, &result.warning_);
  return result;
}

std::string SessionLog::Header(const Environment& environment,
                               const Paths& paths,
                               std::string_view graphics_backend) const {
  const BuildInfo build = CurrentBuildInfo();
  const std::filesystem::path executable = ExecutablePath();
  struct utsname system = {};
  const bool has_system = uname(&system) == 0;
  const perf::HostHardware& hardware = perf::host_hardware();
  const perf::GraphicsHardware& graphics = hardware.graphics;
  const unsigned int threads = std::thread::hardware_concurrency();

  std::ostringstream output;
  output << "[nightcap] version=" << build.version
         << " commit=" << build.git_commit;
  if (build.git_dirty == "true") {
    output << " dirty=true";
  } else if (build.git_dirty == "unknown") {
    output << " dirty=unknown";
  }
  output << " build=" << build.build_type << " compiler=\"" << build.compiler
         << "\"\n"
         << "[nightcap] started=" << IsoLocalTimestamp(started_at_)
         << " package=" << PackageKind(environment, executable)
         << " target=" << build.target;
  if (has_system) {
    output << " host=\"" << system.sysname << ' ' << system.release << ' '
           << system.machine << '"';
  }
  output << " pid=" << getpid() << '\n'
         << "[nightcap] cpu=\"" << hardware.cpu_model << "\" threads=";
  if (threads == 0) {
    output << "unknown";
  } else {
    output << threads;
  }
  output << " ram=" << hardware.memory_text() << " gpu=\"" << graphics.devices
         << "\" gpu_driver=\"" << graphics.drivers
         << "\" display=" << DisplayServer(environment) << " graphics="
         << (graphics_backend.empty() ? "unknown" : graphics_backend) << '\n'
         << "[nightcap] executable=" << DisplayPath(executable, paths)
         << " config=" << DisplayPath(paths.config_file(), paths) << '\n'
         << "[nightcap] log=" << DisplayPath(path_, paths) << '\n';
  if (!warning_.empty()) output << "[nightcap] warning=" << warning_ << '\n';
  return output.str();
}

namespace {

constexpr std::chrono::seconds kLoggerExitTimeout(2);

// The writer exits once every copy of the pipe write ends is closed, and a
// child process can hold one open. Past the timeout it is killed so that
// shutdown cannot hang.
void ReapLogger(pid_t child) {
  const auto deadline = std::chrono::steady_clock::now() + kLoggerExitTimeout;
  for (;;) {
    const pid_t reaped = waitpid(child, nullptr, WNOHANG);
    if (reaped == child || (reaped < 0 && errno != EINTR)) return;
    if (std::chrono::steady_clock::now() >= deadline) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  (void)kill(child, SIGKILL);
  while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
  }
}

}  // namespace

void SessionLog::Stop() {
  if (!active_) return;
  std::cout.flush();
  std::cerr.flush();
  (void)fflush(nullptr);
  (void)dup2(original_stdout_, STDOUT_FILENO);
  (void)dup2(original_stderr_, STDERR_FILENO);
  close(original_stdout_);
  close(original_stderr_);
  original_stdout_ = -1;
  original_stderr_ = -1;
  ReapLogger(static_cast<pid_t>(logger_process_));
  logger_process_ = -1;
  active_ = false;
}

bool ReadLatestSessionLog(const std::filesystem::path& logs_root,
                          std::string* text, std::string* error) {
  const std::filesystem::path latest = logs_root / "latest.log";
  std::ifstream input(latest, std::ios::binary);
  if (!input) {
    *error = errno == ENOENT ? "No log yet. Start Nightcap once, then copy it."
                             : "Cannot read " + latest.string() + ": " +
                                   std::strerror(errno);
    return false;
  }
  std::ostringstream contents;
  contents << input.rdbuf();
  if (input.bad()) {
    *error = "Cannot read " + latest.string();
    return false;
  }
  *text = std::move(contents).str();
  return true;
}

}  // namespace nightcap::runtime
