// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/text_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace nightcap::runtime {

std::string ErrnoMessage(std::string_view action, int error_number) {
  return std::string(action) + ": " + std::strerror(error_number);
}

bool WriteAll(int file, std::string_view contents) {
  const char* next = contents.data();
  std::size_t remaining = contents.size();
  while (remaining != 0) {
    const ssize_t written = write(file, next, remaining);
    if (written < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    next += written;
    remaining -= static_cast<std::size_t>(written);
  }
  return true;
}

TextRead ReadTextFile(const std::filesystem::path& path, bool missing_ok, std::size_t limit) {
  TextRead result;
  const std::string name = path.filename().string() + ": ";
  const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (file < 0) {
    if (errno == ENOENT && missing_ok) {
      result.missing = true;
      return result;
    }
    result.error = name + (errno == ELOOP ? "refusing to read through a symlink"
                                          : ErrnoMessage("cannot open the file", errno));
    return result;
  }
  struct stat metadata = {};
  if (fstat(file, &metadata) != 0 || !S_ISREG(metadata.st_mode)) {
    result.error = name + "the file must be a regular file";
    (void)close(file);
    return result;
  }
  char buffer[16 * 1024];
  while (result.text.size() <= limit) {
    const std::size_t room = limit - result.text.size();
    const ssize_t count = read(file, buffer, room < sizeof(buffer) ? room + 1 : sizeof(buffer));
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) {
      result.error = name + ErrnoMessage("cannot read the file", errno);
      result.text.clear();
      break;
    }
    if (count == 0) break;
    result.text.append(buffer, static_cast<std::size_t>(count));
  }
  (void)close(file);
  return result;
}

std::filesystem::path WritePrivateTemporary(const std::filesystem::path& target, std::string_view contents,
                                            std::string* error) {
  const std::string name = target.filename().string() + ": ";
  std::filesystem::path parent = target.parent_path();
  if (parent.empty()) parent = ".";
  const std::string pattern = (parent / ("." + target.filename().string() + ".tmp.XXXXXX")).string();
  std::vector<char> path(pattern.begin(), pattern.end());
  path.push_back('\0');
  const int file = mkostemp(path.data(), O_CLOEXEC);
  if (file < 0) {
    *error = name + ErrnoMessage("cannot create a temporary file", errno);
    return {};
  }
  const bool written = fchmod(file, S_IRUSR | S_IWUSR) == 0 && WriteAll(file, contents) && fsync(file) == 0;
  const int write_error = errno;
  if (close(file) != 0 || !written) {
    *error = name + ErrnoMessage("cannot write the temporary file", written ? errno : write_error);
    (void)unlink(path.data());
    return {};
  }
  return std::filesystem::path(path.data());
}

}  // namespace nightcap::runtime
