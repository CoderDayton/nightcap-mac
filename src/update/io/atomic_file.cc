// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/io/atomic_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>

namespace nightcap::update {
namespace {

std::atomic<unsigned> g_counter{0};

}  // namespace

Result<void> WriteFileAtomic(const Path& target, std::string_view bytes, const AtomicWriteOptions& options) {
  const std::string name = target.filename().string();
  const Path directory = target.parent_path().empty() ? Path(".") : target.parent_path();
  const Path temporary =
      directory / (options.temp_prefix + std::to_string(getpid()) + "-" + std::to_string(g_counter.fetch_add(1)));
  const std::string context = "cannot write " + target.string() + ": ";

  if (FaultAt("atomic.create:" + name)) return fail(context + "injected failure creating the temporary file");
  const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) return fail(context + "cannot create " + temporary.string() + ": " + StrError(errno));

  const auto abandon = [&](const std::string& message) -> std::unexpected<Error> {
    if (!Crashed()) {
      (void)close(fd);
      (void)unlink(temporary.c_str());
    }
    return fail(context + message);
  };

  if (FaultAt("atomic.write:" + name)) return abandon("injected failure writing the temporary file");
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const ssize_t written = write(fd, bytes.data() + offset, bytes.size() - offset);
    if (written < 0) {
      if (errno == EINTR) continue;
      return abandon("write failed: " + StrError(errno));
    }
    offset += static_cast<std::size_t>(written);
  }
  if (fchmod(fd, options.mode) != 0) return abandon("chmod failed: " + StrError(errno));
  if (FaultAt("atomic.fsync:" + name)) return abandon("injected failure syncing the temporary file");
  if (fsync(fd) != 0) return abandon("fsync failed: " + StrError(errno));
  if (close(fd) != 0) {
    (void)unlink(temporary.c_str());
    return fail(context + "close failed: " + StrError(errno));
  }
  if (FaultAt("atomic.rename:" + name)) {
    if (!Crashed()) (void)unlink(temporary.c_str());
    return fail(context + "injected failure renaming the temporary file");
  }
  if (rename(temporary.c_str(), target.c_str()) != 0) {
    const int error = errno;
    (void)unlink(temporary.c_str());
    return fail(context + "rename failed: " + StrError(error));
  }
  if (auto synced = SyncDirectory(directory); !synced) return fail(context + synced.error().message);
  return {};
}

}  // namespace nightcap::update
