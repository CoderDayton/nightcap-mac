// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/roblox_cookie_store.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "nightcap/base/scoped_file_descriptor.h"
#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/helper_environment.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"

extern char** environ;

namespace nightcap::runtime {
namespace {

constexpr size_t kMaximumCookieBytes = 1024 * 1024;
std::atomic<void (*)(std::string_view)> warning_handler{nullptr};
std::atomic<bool> warning_shown{false};

void ClearString(std::string* value) {
  volatile char* bytes = value->empty() ? nullptr : value->data();
  for (size_t i = 0; i < value->size(); ++i) bytes[i] = '\0';
  value->clear();
}

class NotifyingSecretStore : public RobloxSecretStore {
 public:
  void Warn(std::string_view message) override {
    RobloxSecretStore::Warn(message);
    if (warning_shown.exchange(true)) return;
    if (const auto handler = warning_handler.load()) handler(message);
  }
};

class DisabledSecretStore final : public NotifyingSecretStore {
 public:
  bool enabled() const override { return false; }
  StoredCookie Load(const std::filesystem::path&) override { return {}; }
};

std::string ExchangeCookie(char operation, const std::filesystem::path& profile,
                           std::string_view cookie = {}) {
  const auto helper = FindHelperProgram(ProcessEnvironment(), "NIGHTCAP_COOKIE_HELPER", "nightcap_cookie_helper");
  std::error_code error;
  const auto key =
      std::filesystem::absolute(profile, error).lexically_normal().string();
  if (helper.empty() || error || key.find_first_of("\r\n") != key.npos ||
      key.find('\0') != key.npos || key.size() > 4096 ||
      cookie.size() > kMaximumCookieBytes)
    return {};
  int sockets[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0)
    return {};
  for (int& fd : sockets) {
    if (fd < 3) {
      const int moved = fcntl(fd, F_DUPFD_CLOEXEC, 3);
      close(fd);
      fd = moved;
    }
  }
  posix_spawn_file_actions_t actions;
  int status = posix_spawn_file_actions_init(&actions);
  if (status != 0 || sockets[0] < 0 || sockets[1] < 0) {
    close(sockets[0]);
    close(sockets[1]);
    if (status == 0) posix_spawn_file_actions_destroy(&actions);
    return {};
  }
  status = posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO);
  if (status == 0)
    status =
        posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO);
  if (status == 0)
    status = posix_spawn_file_actions_addclose(&actions, sockets[0]);
  if (status == 0)
    status = posix_spawn_file_actions_addclose(&actions, sockets[1]);
  std::string program = helper.string();
  char* arguments[] = {program.data(), nullptr};
  const auto environment = BuildHelperEnvironment(environ);
  pid_t child = -1;
  if (status == 0)
    status = posix_spawn(&child, program.c_str(), &actions, nullptr, arguments,
                         environment.data());
  posix_spawn_file_actions_destroy(&actions);
  close(sockets[1]);
  if (status != 0) {
    close(sockets[0]);
    return {};
  }
  std::string request(1, operation);
  request += "\n" + key + "\n";
  request.append(cookie);
  std::string response;
  size_t sent = 0;
  bool eof = false;
  bool exited = false;
  int child_status = 0;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (std::chrono::steady_clock::now() < deadline && !(eof && exited)) {
    if (!exited) {
      const pid_t reaped = waitpid(child, &child_status, WNOHANG);
      exited = reaped == child;
      if (reaped < 0 && errno != EINTR) {
        exited = true;
        child_status = 1 << 8;
        break;
      }
    }
    if (eof) {
      (void)poll(nullptr, 0, 20);
      continue;
    }
    pollfd socket{
        sockets[0],
        static_cast<short>(POLLIN | (sent < request.size() ? POLLOUT : 0)), 0};
    if (poll(&socket, 1, 20) < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if ((socket.revents & POLLOUT) && sent < request.size()) {
      const ssize_t count =
          send(sockets[0], request.data() + sent, request.size() - sent,
               MSG_NOSIGNAL | MSG_DONTWAIT);
      if (count > 0) {
        sent += static_cast<size_t>(count);
        if (sent == request.size()) shutdown(sockets[0], SHUT_WR);
      } else if (count < 0 && errno != EINTR && errno != EAGAIN)
        break;
    }
    if (socket.revents & (POLLIN | POLLHUP | POLLERR)) {
      std::array<char, 4096> buffer{};
      const ssize_t count =
          recv(sockets[0], buffer.data(), buffer.size(), MSG_DONTWAIT);
      if (count == 0)
        eof = true;
      else if (count > 0)
        response.append(buffer.data(), static_cast<size_t>(count));
      else if (errno != EINTR && errno != EAGAIN)
        break;
      volatile char* bytes = buffer.data();
      for (size_t i = 0; i < buffer.size(); ++i) bytes[i] = '\0';
      if (response.size() > kMaximumCookieBytes + 1) break;
    }
  }
  close(sockets[0]);
  ClearString(&request);
  if (!exited) {
    kill(child, SIGKILL);
    while (waitpid(child, &child_status, 0) < 0 && errno == EINTR) {
    }
  }
  if (!exited || !eof || !WIFEXITED(child_status) ||
      WEXITSTATUS(child_status) != 0 ||
      response.size() > kMaximumCookieBytes + 1)
    ClearString(&response);
  return response;
}

class HelperSecretStore final : public NotifyingSecretStore {
 public:
  StoredCookie Load(const std::filesystem::path& profile) override {
    if (!available_) return RobloxSecretStore::Load(profile);
    std::string response = ExchangeCookie('L', profile);
    StoredCookie result;
    result.from_secret_store = true;
    if (!response.empty() && response.front() == 'F') {
      result.status = StoredCookieStatus::kFound;
      result.value = response.substr(1);
    } else if (response != "M") {
      available_ = false;
      result = RobloxSecretStore::Load(profile);
    }
    ClearString(&response);
    return result;
  }
  bool Store(const std::filesystem::path& profile,
             const std::string& cookie) override {
    if (!available_) return false;
    const bool stored = ExchangeCookie('S', profile, cookie) == "F";
    if (!stored) available_ = false;
    return stored;
  }
  bool Clear(const std::filesystem::path& profile) override {
    return available_ && ExchangeCookie('C', profile) == "F";
  }

 private:
  std::atomic<bool> available_{true};
};


constexpr uintmax_t kMaximumCookieFileBytes = kMaximumCookieBytes;

bool WriteAll(int descriptor, const char* data, size_t size) {
  size_t written = 0;
  while (written < size) {
    const ssize_t result = write(descriptor, data + written, size - written);
    if (result < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    if (result == 0) {
      return false;
    }
    written += static_cast<size_t>(result);
  }
  return true;
}


int OpenCookieWriterLock(int directory_descriptor, std::string_view filename) {
  const std::string lock_name =
      "." + std::string(filename) + ".nightcap-writer.lock";
  const int lock_descriptor =
      openat(directory_descriptor, lock_name.c_str(),
             O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (lock_descriptor < 0) {
    return -1;
  }
  struct stat metadata = {};
  if (fstat(lock_descriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
      metadata.st_uid != geteuid() || metadata.st_nlink != 1 ||
      fchmod(lock_descriptor, S_IRUSR | S_IWUSR) != 0 ||
      flock(lock_descriptor, LOCK_EX | LOCK_NB) != 0) {
    close(lock_descriptor);
    return -1;
  }
  return lock_descriptor;
}

bool FindExistingDirectoryAncestor(const std::filesystem::path& directory,
                                   std::filesystem::path* ancestor) {
  if (directory.empty() || ancestor == nullptr) {
    return false;
  }
  std::filesystem::path candidate = directory;
  while (true) {
    struct stat metadata = {};
    if (lstat(candidate.c_str(), &metadata) == 0) {
      if (!S_ISDIR(metadata.st_mode) || S_ISLNK(metadata.st_mode)) {
        return false;
      }
      *ancestor = candidate;
      return true;
    }
    if (errno != ENOENT) {
      return false;
    }
    std::filesystem::path parent = candidate.parent_path();
    if (parent.empty() && candidate != ".") {
      parent = ".";
    }
    if (parent.empty() || parent == candidate) {
      return false;
    }
    candidate = parent;
  }
}

bool FsyncDirectoryChain(const std::filesystem::path& first,
                         const std::filesystem::path& last) {
  std::filesystem::path current = first;
  while (true) {
    const int descriptor =
        open(current.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) {
      return false;
    }
    const ScopedFileDescriptor directory(descriptor);
    struct stat metadata = {};
    if (fstat(directory.get(), &metadata) != 0 || !S_ISDIR(metadata.st_mode) ||
        fsync(directory.get()) != 0) {
      return false;
    }
    if (current == last) {
      return true;
    }
    std::filesystem::path parent = current.parent_path();
    if (parent.empty() && current != ".") {
      parent = ".";
    }
    if (parent.empty() || parent == current) {
      return false;
    }
    current = parent;
  }
}

bool WritePrivateFileAtomically(const std::filesystem::path& path,
                                std::string_view contents) {
  if (path.empty() || contents.empty() ||
      contents.size() > kMaximumCookieFileBytes) {
    return false;
  }
  std::error_code error;
  const std::filesystem::path resolved_path =
      std::filesystem::absolute(path, error).lexically_normal();
  if (error || resolved_path.empty()) {
    return false;
  }
  const std::filesystem::path parent = resolved_path.parent_path();
  std::filesystem::path existing_ancestor;
  if (!FindExistingDirectoryAncestor(parent, &existing_ancestor)) {
    return false;
  }
  const bool parent_existed = existing_ancestor == parent;
  if (!Paths::EnsureDirectory(parent, &error) || error) {
    return false;
  }
  struct stat parent_status = {};
  if (lstat(parent.c_str(), &parent_status) != 0 ||
      !S_ISDIR(parent_status.st_mode) || S_ISLNK(parent_status.st_mode) ||
      parent_status.st_uid != geteuid() ||
      chmod(parent.c_str(), S_IRWXU) != 0) {
    return false;
  }
  const std::string filename = resolved_path.filename().string();
  if (filename.empty() || filename == "." || filename == "..") {
    return false;
  }
  const int directory_descriptor =
      open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (directory_descriptor < 0) {
    return false;
  }
  const ScopedFileDescriptor directory(directory_descriptor);
  struct stat opened_parent_status = {};
  if (fstat(directory.get(), &opened_parent_status) != 0 ||
      opened_parent_status.st_dev != parent_status.st_dev ||
      opened_parent_status.st_ino != parent_status.st_ino ||
      !S_ISDIR(opened_parent_status.st_mode) ||
      opened_parent_status.st_uid != geteuid()) {
    return false;
  }
  const int lock_descriptor = OpenCookieWriterLock(directory.get(), filename);
  if (lock_descriptor < 0) {
    return false;
  }
  const ScopedFileDescriptor lock(lock_descriptor);

  struct stat destination_status = {};
  const int destination_result =
      fstatat(directory.get(), filename.c_str(), &destination_status,
              AT_SYMLINK_NOFOLLOW);
  if (destination_result == 0) {
    if (!S_ISREG(destination_status.st_mode) ||
        S_ISLNK(destination_status.st_mode) ||
        destination_status.st_uid != geteuid() ||
        destination_status.st_nlink != 1) {
      return false;
    }
  } else if (errno != ENOENT) {
    return false;
  }

  static std::atomic<uint64_t> serial{0};
  const std::string temporary = "." + filename + ".tmp-" +
                                std::to_string(getpid()) + "-" +
                                std::to_string(serial.fetch_add(1));
  const int descriptor = openat(
      directory.get(), temporary.c_str(),
      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (descriptor < 0) {
    return false;
  }
  const ScopedFileDescriptor file(descriptor);
  const bool stored = fchmod(file.get(), S_IRUSR | S_IWUSR) == 0 &&
                      WriteAll(file.get(), contents.data(), contents.size()) &&
                      fsync(file.get()) == 0;
  if (!stored || renameat(directory.get(), temporary.c_str(), directory.get(),
                          filename.c_str()) != 0) {
    (void)unlinkat(directory.get(), temporary.c_str(), 0);
    return false;
  }
  if (fsync(directory.get()) != 0) {
    return false;
  }
  const std::filesystem::path first_created_parent =
      parent.parent_path().empty() ? std::filesystem::path(".")
                                   : parent.parent_path();
  return parent_existed ||
         FsyncDirectoryChain(first_created_parent, existing_ancestor);
}

bool SameFile(const struct stat& left, const struct stat& right) {
  return left.st_dev == right.st_dev && left.st_ino == right.st_ino;
}

bool SameFileVersion(const struct stat& left, const struct stat& right) {
  return SameFile(left, right) && left.st_size == right.st_size &&
         left.st_mtim.tv_sec == right.st_mtim.tv_sec &&
         left.st_mtim.tv_nsec == right.st_mtim.tv_nsec &&
         left.st_ctim.tv_sec == right.st_ctim.tv_sec &&
         left.st_ctim.tv_nsec == right.st_ctim.tv_nsec;
}


bool ReadDescriptorContents(int descriptor, std::string* contents) {
  if (contents == nullptr || lseek(descriptor, 0, SEEK_SET) < 0) {
    return false;
  }
  ClearString(contents);
  std::array<char, 4096> buffer = {};
  while (true) {
    const ssize_t bytes = read(descriptor, buffer.data(), buffer.size());
    if (bytes == 0) {
      break;
    }
    if (bytes < 0) {
      if (errno == EINTR) {
        continue;
      }
      std::fill(buffer.begin(), buffer.end(), '\0');
      ClearString(contents);
      return false;
    }
    const size_t byte_count = static_cast<size_t>(bytes);
    if (contents->size() > kMaximumCookieFileBytes - byte_count) {
      std::fill(buffer.begin(), buffer.end(), '\0');
      ClearString(contents);
      return false;
    }
    contents->append(buffer.data(), byte_count);
  }
  std::fill(buffer.begin(), buffer.end(), '\0');
  return true;
}

bool RemoveMigratedCookieFile(const std::filesystem::path& path,
                              std::string_view expected) {
  const auto parent = path.parent_path().empty() ? std::filesystem::path(".")
                                                : path.parent_path();
  const int directory_descriptor =
      open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (directory_descriptor < 0) return errno == ENOENT;
  const ScopedFileDescriptor directory(directory_descriptor);
  const std::string filename = path.filename().string();
  const ScopedFileDescriptor lock(
      OpenCookieWriterLock(directory.get(), filename));
  if (lock.get() < 0) return false;
  const ScopedFileDescriptor file(
      openat(directory.get(), filename.c_str(),
             O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
  if (file.get() < 0) return errno == ENOENT;
  struct stat metadata{}, current{};
  if (fstat(file.get(), &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
      metadata.st_uid != geteuid() || metadata.st_nlink != 1 ||
      (metadata.st_mode & (S_IRWXG | S_IRWXO)) != 0 ||
      flock(file.get(), LOCK_EX | LOCK_NB) != 0)
    return false;
  std::string contents;
  const bool matches =
      ReadDescriptorContents(file.get(), &contents) && contents == expected;
  ClearString(&contents);
  return matches &&
         fstatat(directory.get(), filename.c_str(), &current,
                 AT_SYMLINK_NOFOLLOW) == 0 &&
         SameFileVersion(metadata, current) &&
         unlinkat(directory.get(), filename.c_str(), 0) == 0 &&
         fsync(directory.get()) == 0;
}

}  // namespace

StoredCookie RobloxSecretStore::Load(const std::filesystem::path&) {
  return {StoredCookieStatus::kUnavailable,
          {},
          "secure Roblox cookie storage is unavailable",
          true};
}

bool RobloxSecretStore::Store(const std::filesystem::path&,
                              const std::string&) {
  return false;
}
bool RobloxSecretStore::Clear(const std::filesystem::path&) { return false; }

void RobloxSecretStore::Warn(std::string_view message) {
  std::fprintf(stderr, "  [auth] %.*s\n", static_cast<int>(message.size()),
               message.data());
}

std::shared_ptr<RobloxSecretStore> OpenRobloxSecretStore() {
  return OpenRobloxSecretStore(ProcessEnvironment());
}

std::shared_ptr<RobloxSecretStore> OpenRobloxSecretStore(
    const Environment& environment) {
  if (environment.GetOr("NIGHTCAP_USE_LIBSECRET", "") == "1")
    return std::make_shared<HelperSecretStore>();
  return std::make_shared<DisabledSecretStore>();
}

void SetRobloxCookieWarningHandler(void (*handler)(std::string_view)) {
  warning_handler.store(handler);
}

StoredCookie ReadRobloxCookieFile(const std::filesystem::path& path,
                                  bool required) {
  const int descriptor =
      open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) {
    if (errno == ENOENT && !required) return {};
    return {StoredCookieStatus::kUnavailable,
            {},
            "configured Roblox cookie file is unavailable"};
  }
  struct CloseFile {
    int descriptor;
    ~CloseFile() { close(descriptor); }
  } file{descriptor};
  struct stat metadata{};
  if (fstat(descriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
      metadata.st_uid != geteuid())
    return {StoredCookieStatus::kUnavailable,
            {},
            "Roblox cookie source is not a regular file"};
  if ((metadata.st_mode & (S_IRWXG | S_IRWXO)) != 0)
    return {StoredCookieStatus::kUnavailable,
            {},
            "Roblox cookie file permissions are not private"};
  if (metadata.st_size < 0 ||
      static_cast<uintmax_t>(metadata.st_size) > kMaximumCookieBytes)
    return {StoredCookieStatus::kUnavailable,
            {},
            "Roblox cookie file exceeds the safe read limit"};

  StoredCookie result{StoredCookieStatus::kFound, {}, {}};
  std::array<char, 4096> buffer{};
  while (true) {
    const ssize_t count = read(descriptor, buffer.data(), buffer.size());
    if (count == 0) break;
    if (count < 0 && errno == EINTR) continue;
    if (count < 0 || result.value.size() + static_cast<size_t>(count) >
                         kMaximumCookieBytes) {
      result.error = "Roblox cookie file could not be read safely";
      break;
    }
    result.value.append(buffer.data(), static_cast<size_t>(count));
  }
  volatile char* bytes = buffer.data();
  for (size_t i = 0; i < buffer.size(); ++i) bytes[i] = '\0';
  struct stat after{};
  if (fstat(descriptor, &after) != 0 || metadata.st_size != after.st_size ||
      metadata.st_mtim.tv_sec != after.st_mtim.tv_sec ||
      metadata.st_mtim.tv_nsec != after.st_mtim.tv_nsec ||
      metadata.st_ctim.tv_sec != after.st_ctim.tv_sec ||
      metadata.st_ctim.tv_nsec != after.st_ctim.tv_nsec ||
      static_cast<uintmax_t>(after.st_size) != result.value.size())
    result.error = "Roblox cookie file changed while it was read";
  if (result.error.empty() && result.value.empty()) {
    if (!required) return {};
    result.error = "configured Roblox cookie file is empty";
  }
  if (!result.error.empty()) {
    ClearString(&result.value);
    result.status = StoredCookieStatus::kUnavailable;
  }
  return result;
}

StoredCookie LoadManagedRobloxCookie(const std::filesystem::path& path,
                                     RobloxSecretStore& secrets) {
  StoredCookie file = ReadRobloxCookieFile(path);
  return file.status == StoredCookieStatus::kMissing ? secrets.Load(path)
                                                     : std::move(file);
}


bool WriteRobloxCookieJarFile(const std::filesystem::path& path, std::string_view json) {
  return WritePrivateFileAtomically(path, json);
}

bool PersistRobloxCookie(const std::filesystem::path& path,
                         std::string_view cookie_value,
                         std::shared_ptr<RobloxSecretStore> secrets) {
  if (cookie_value.empty() || cookie_value.size() > kMaximumCookieFileBytes ||
      cookie_value.find_first_of("\r\n") != cookie_value.npos ||
      cookie_value.find('\0') != cookie_value.npos)
    return false;
  if (secrets == nullptr) secrets = OpenRobloxSecretStore();
  constexpr std::string_view prefix = ".ROBLOSECURITY=";
  std::string canonical;
  if (cookie_value.substr(0, prefix.size()) != prefix) canonical = prefix;
  canonical.append(cookie_value);
  const std::string_view value(canonical.data() + prefix.size(),
                               canonical.size() - prefix.size());
  if (value.empty()) return false;
  for (const char byte : value) {
    const auto ch = static_cast<unsigned char>(byte);
    if (ch <= 0x20 || ch >= 0x7f || ch == ';') {
      ClearString(&canonical);
      return false;
    }
  }

  StoredCookie previous = ReadRobloxCookieFile(path);
  if (previous.status == StoredCookieStatus::kUnavailable) {
    ClearString(&canonical);
    secrets->Warn("The Roblox session could not be saved: the managed cookie "
                  "file is unavailable or unsafe.");
    return false;
  }
  if (secrets->enabled() && secrets->Store(path, canonical)) {
    const bool removed = RemoveMigratedCookieFile(path, previous.value);
    ClearString(&previous.value);
    ClearString(&canonical);
    if (!removed)
      secrets->Warn(
          "The Roblox session is in secure storage, but its old "
          "unencrypted cookie files could not be removed.");
    return removed;
  }
  ClearString(&previous.value);
  canonical.push_back('\n');
  const bool stored = WritePrivateFileAtomically(path, canonical);
  ClearString(&canonical);
  if (!stored)
    secrets->Warn("The Roblox session could not be saved to its private cookie "
                  "file. You may need to sign in again.");
  else if (secrets->enabled())
    secrets->Warn("Secure storage is unavailable. The Roblox cookie is stored "
                  "unencrypted in Nightcap's private cookie file.");
  return stored;
}

}  // namespace nightcap::runtime
