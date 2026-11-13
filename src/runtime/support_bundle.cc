// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/support_bundle.h"

#define JSON_NOEXCEPTION 1
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <optional>
#include <thread>
#include <utility>

namespace nightcap::runtime {
namespace {

constexpr std::string_view kBundlePrefix = "nightcap-support-";
constexpr std::size_t kKeptBundles = 5;
constexpr std::size_t kDefaultLogBytes = 256U * 1024U;
constexpr std::size_t kMaximumLineBytes = 1024;

int g_watch_fd = -1;

void SendRecord(char kind, int value) {
  if (g_watch_fd < 0) return;
  const char record[2] = {kind, static_cast<char>(value & 0xff)};
  (void)send(g_watch_fd, record, sizeof record, MSG_NOSIGNAL);
}

void WaitForLogToSettle(const std::filesystem::path& log) {
  if (log.empty()) return;
  std::error_code error;
  std::uintmax_t last = std::filesystem::file_size(log, error);
  for (int stable = 0, round = 0; stable < 3 && round < 30; ++round) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::uintmax_t size = std::filesystem::file_size(log, error);
    stable = size == last ? stable + 1 : 0;
    last = size;
  }
}

bool Enabled(const Environment& environment, std::string_view name) {
  const std::optional<std::string> value = environment.Get(name);
  return value.has_value() && !value->empty() && *value != "0";
}

bool IsDiagnosticToken(std::string_view value) {
  if (value.empty() || value.size() > 64 || !std::isalnum(static_cast<unsigned char>(value.front()))) return false;
  return std::all_of(value.begin(), value.end(), [](unsigned char character) {
    return std::isalnum(character) || character == '.' || character == '_' || character == ':' || character == '+' ||
           character == '-';
  });
}

bool IsHex(std::string_view value) {
  return std::all_of(value.begin(), value.end(), [](unsigned char character) { return std::isxdigit(character); });
}

bool WritePrivate(const std::filesystem::path& path, std::string_view contents, std::string* error) {
  const int descriptor = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (descriptor < 0) {
    *error = "cannot create support-bundle file";
    return false;
  }
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const ssize_t bytes = write(descriptor, contents.data() + offset, contents.size() - offset);
    if (bytes < 0) {
      if (errno == EINTR) continue;
      close(descriptor);
      *error = "cannot write support-bundle file";
      return false;
    }
    offset += static_cast<std::size_t>(bytes);
  }
  const bool synced = fsync(descriptor) == 0;
  close(descriptor);
  if (!synced) *error = "cannot persist support-bundle file";
  return synced;
}

std::string ReadTail(const std::filesystem::path& path, std::size_t maximum) {
  if (path.empty()) return {};
  const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) return {};
  struct stat metadata = {};
  if (fstat(descriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) || metadata.st_size < 0) {
    close(descriptor);
    return {};
  }
  const off_t start =
      metadata.st_size > static_cast<off_t>(maximum) ? metadata.st_size - static_cast<off_t>(maximum) : 0;
  if (lseek(descriptor, start, SEEK_SET) < 0) {
    close(descriptor);
    return {};
  }
  std::string contents;
  std::array<char, 16U * 1024U> buffer{};
  while (contents.size() < maximum) {
    const ssize_t bytes = read(descriptor, buffer.data(), std::min(buffer.size(), maximum - contents.size()));
    if (bytes == 0) break;
    if (bytes < 0) {
      if (errno == EINTR) continue;
      contents.clear();
      break;
    }
    contents.append(buffer.data(), static_cast<std::size_t>(bytes));
  }
  close(descriptor);
  return contents;
}

bool SafeLogLine(std::string_view line) {
  constexpr std::array<std::string_view, 18> kAllowlistedMarkers = {
      "[FATAL]",
      "[window]",
      "[vulkan]",
      "[metal]",
      "[input]",
      "[perf]",
      "[native-updater]",
      "[nightcap] version=",
      "[nightcap] patch ",
      "[nightcap] AppKit:",
      " unbound imports",
      "nightcap objc:",
      "nightcap-run:",
      "  rip 0x",
      "  frame 0x",
      "  stack 0x",
      "Segmentation fault",
      "core dumped",
  };
  if (line.find(".ROBLOSECURITY") != line.npos || line.find("Authorization:") != line.npos ||
      line.find("authenticationTicket") != line.npos || line.find("roblox-player:") != line.npos ||
      line.find("gameinfo:") != line.npos || line.find("http://") != line.npos ||
      line.find("https://") != line.npos) {
    return false;
  }
  return std::any_of(kAllowlistedMarkers.begin(), kAllowlistedMarkers.end(),
                     [&](std::string_view marker) { return line.find(marker) != line.npos; });
}

std::string SanitizeLog(std::string_view raw, const std::filesystem::path& home) {
  const std::string home_text = home.string();
  std::string output;
  for (std::size_t begin = 0; begin < raw.size();) {
    std::size_t end = raw.find('\n', begin);
    if (end == raw.npos) end = raw.size();
    std::string_view line = raw.substr(begin, end - begin);
    begin = end + (end < raw.size() ? 1U : 0U);
    if (!SafeLogLine(line)) continue;
    std::string kept(line.substr(0, kMaximumLineBytes));
    if (home_text.size() > 1) {
      for (std::size_t at = kept.find(home_text); at != std::string::npos; at = kept.find(home_text, at + 1)) {
        kept.replace(at, home_text.size(), "~");
      }
    }
    output += kept;
    output.push_back('\n');
  }
  return output;
}

std::string PayloadSummary(const Paths& paths) {
  const std::string manifest = ReadTail(paths.data_root() / "current.json", 1024U * 1024U);
  const nlohmann::json document = nlohmann::json::parse(manifest, nullptr, false, true);
  if (document.is_discarded() || !document.is_object()) return "status=unavailable\n";
  const auto text = [&](const char* key) {
    const auto found = document.find(key);
    return found != document.end() && found->is_string() ? found->get<std::string>() : std::string();
  };
  const std::string payload_id = text("payload_id");
  const std::string version_name = text("version_name");
  const std::string macho_uuid = text("macho_uuid");
  if (!IsDiagnosticToken(payload_id) || !IsDiagnosticToken(version_name) || macho_uuid.size() != 32 ||
      !IsHex(macho_uuid)) {
    return "status=unavailable\n";
  }
  return "status=active\npayload_id=" + payload_id + "\nversion_name=" + version_name + "\nmacho_uuid=" + macho_uuid +
         "\n";
}

std::size_t MaximumLogBytes(const Environment& environment) {
  const auto value = environment.Get("NIGHTCAP_SUPPORT_MAX_LOG_BYTES");
  if (!value.has_value()) return kDefaultLogBytes;
  std::size_t parsed = 0;
  for (const char character : *value) {
    if (character < '0' || character > '9' || parsed > 1048576U) return kDefaultLogBytes;
    parsed = parsed * 10U + static_cast<std::size_t>(character - '0');
  }
  return parsed >= 1000U && parsed <= 1048576U ? parsed : kDefaultLogBytes;
}

void PruneBundles(const std::filesystem::path& root) {
  std::error_code error;
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> bundles;
  for (std::filesystem::directory_iterator iterator(root, error), end; !error && iterator != end;
       iterator.increment(error)) {
    std::error_code entry_error;
    if (iterator->is_directory(entry_error) && iterator->path().filename().string().starts_with(kBundlePrefix)) {
      bundles.emplace_back(iterator->last_write_time(entry_error), iterator->path());
    }
  }
  if (error || bundles.size() <= kKeptBundles) return;
  std::sort(bundles.begin(), bundles.end(), [](const auto& left, const auto& right) { return left.first > right.first; });
  for (std::size_t index = kKeptBundles; index < bundles.size(); ++index) {
    std::filesystem::remove_all(bundles[index].second, error);
    error.clear();
  }
}

}

SupportBundleCollectionResult CollectFailureSupportBundle(const Environment& environment, const Paths& paths,
                                                          std::string_view context, std::string_view reason,
                                                          int exit_code, const std::filesystem::path& source_log) {
  SupportBundleCollectionResult result;
  if (Enabled(environment, "NIGHTCAP_DISABLE_SUPPORT_BUNDLE")) return result;
  if (!IsDiagnosticToken(context) || !IsDiagnosticToken(reason) || exit_code < 0 || exit_code > 255) {
    result.error = "invalid support bundle request";
    return result;
  }
  result.attempted = true;
  const std::filesystem::path output_root = environment.HasNonEmpty("NIGHTCAP_SUPPORT_OUTPUT_ROOT")
                                                ? std::filesystem::path(environment.GetOr("NIGHTCAP_SUPPORT_OUTPUT_ROOT", ""))
                                                : paths.state_root() / "support";
  if (!output_root.is_absolute() || output_root == paths.state_root() || output_root == paths.data_root() ||
      output_root == paths.cache_root()) {
    result.error = "support output must be a dedicated absolute directory";
    return result;
  }
  std::error_code error;
  std::filesystem::create_directories(output_root, error);
  std::filesystem::permissions(output_root, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
                               error);
  if (error) {
    result.error = "cannot create private support directory";
    return result;
  }
  const auto epoch =
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  const std::filesystem::path bundle =
      output_root / (std::string(kBundlePrefix) + std::to_string(epoch) + "-" + std::to_string(getpid()));
  if (!std::filesystem::create_directory(bundle, error)) {
    result.error = "cannot create support bundle";
    return result;
  }
  std::filesystem::permissions(bundle, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
                               error);
  struct utsname system = {};
  (void)uname(&system);
  const std::string runtime = "schema=3\nformat=native-directory\ncontext=" + std::string(context) +
                              "\nreason=" + std::string(reason) + "\nexit_code=" + std::to_string(exit_code) +
                              "\nkernel_name=" + system.sysname + "\nkernel_release=" + system.release +
                              "\narchitecture=" + system.machine + "\n";
  const std::string recent = SanitizeLog(ReadTail(source_log, MaximumLogBytes(environment)), paths.home());
  if (!WritePrivate(bundle / "runtime.txt", runtime, &result.error) ||
      !WritePrivate(bundle / "payload.txt", PayloadSummary(paths), &result.error) ||
      !WritePrivate(bundle / "recent.log", recent, &result.error)) {
    std::filesystem::remove_all(bundle, error);
    return result;
  }
  PruneBundles(output_root);
  std::fprintf(stderr, "[nightcap] support bundle: %s\n", bundle.c_str());
  return result;
}

bool StartSupportBundleWatcher(const std::string& program, const std::vector<std::string>& environment,
                               const std::filesystem::path& source_log, std::string* error) {
  int sockets[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0) {
    *error = "cannot create the support watch socket";
    return false;
  }
  std::vector<std::string> variables = environment;
  variables.push_back(std::string(kSupportWatchVariable) + "=1");
  variables.push_back(std::string(kSupportLogVariable) + "=" + source_log.string());
  std::vector<char*> envp;
  for (std::string& variable : variables) envp.push_back(variable.data());
  envp.push_back(nullptr);
  std::string program_copy = program;
  char* argv[] = {program_copy.data(), nullptr};
  const pid_t watcher = fork();
  if (watcher < 0) {
    close(sockets[0]);
    close(sockets[1]);
    *error = "cannot start the support watcher";
    return false;
  }
  if (watcher == 0) {
    if (dup2(sockets[1], kSupportWatchFd) < 0) _exit(127);
    close_range(kSupportWatchFd + 1, ~0U, 0);
    execve(argv[0], argv, envp.data());
    _exit(127);
  }
  close(sockets[1]);
  g_watch_fd = sockets[0];
  return true;
}

void ReportSupportExit(int status) { SendRecord('E', status); }

void ReportSupportSignal(int signal) { SendRecord('S', signal); }

int RunSupportBundleWatcher(const Environment& environment, int fd, const std::filesystem::path& source_log) {
  char kind = 0;
  int value = 0;
  char record[2];
  std::size_t filled = 0;
  for (;;) {
    const ssize_t bytes = read(fd, record + filled, sizeof record - filled);
    if (bytes < 0 && errno == EINTR) continue;
    if (bytes <= 0) break;
    filled += static_cast<std::size_t>(bytes);
    if (filled == sizeof record) {
      kind = record[0];
      value = static_cast<unsigned char>(record[1]);
      filled = 0;
    }
  }
  close(fd);
  const bool crashed = kind == 'S';
  if (!crashed && !(kind == 'E' && value != 0)) return 0;
  WaitForLogToSettle(source_log);
  const SupportBundleCollectionResult result =
      CollectFailureSupportBundle(environment, Paths::FromEnvironment(environment), "launch",
                                  crashed ? "crash" : "exit-failure", crashed ? 128 + value : value, source_log);
  if (!result) std::fprintf(stderr, "[nightcap] support bundle: %s\n", result.error.c_str());
  return result ? 0 : 1;
}

}
