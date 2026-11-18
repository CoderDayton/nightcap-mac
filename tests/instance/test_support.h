// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdlib.h>
#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace nightcap::instance::testing {

class TempDir {
 public:
  TempDir() {
    std::string pattern = (std::filesystem::temp_directory_path() / "nightcap-instance-XXXXXX").string();
    if (::mkdtemp(pattern.data()) != nullptr) path_ = pattern;
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  ~TempDir() {
    std::error_code error;
    if (!path_.empty()) std::filesystem::remove_all(path_, error);
  }

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

class ScopedVariable {
 public:
  ScopedVariable(const char* name, std::optional<std::string> value) : name_(name) {
    if (const char* old = std::getenv(name)) old_ = old;
    if (value) {
      ::setenv(name, value->c_str(), 1);
    } else {
      ::unsetenv(name);
    }
  }
  ScopedVariable(const ScopedVariable&) = delete;
  ScopedVariable& operator=(const ScopedVariable&) = delete;
  ~ScopedVariable() {
    if (old_) {
      ::setenv(name_.c_str(), old_->c_str(), 1);
    } else {
      ::unsetenv(name_.c_str());
    }
  }

 private:
  std::string name_;
  std::optional<std::string> old_;
};

inline std::string slurp(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

inline void put(const std::filesystem::path& path, std::string_view bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

inline mode_t mode_of(const std::filesystem::path& path) {
  struct stat info {};
  if (::lstat(path.c_str(), &info) != 0) return 0;
  return info.st_mode & 07777;
}

inline std::string wait_for_file(const std::filesystem::path& path,
                                 std::chrono::milliseconds wait = std::chrono::seconds(5)) {
  const auto deadline = std::chrono::steady_clock::now() + wait;
  std::error_code error;
  while (!std::filesystem::exists(path, error) && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return slurp(path);
}

inline std::filesystem::path write_report_script(const std::filesystem::path& folder) {
  const std::filesystem::path script = folder / "report.sh";
  put(script,
      "#!/bin/sh\n"
      "{\n"
      "  for argument in \"$@\"; do printf 'arg=%s\\n' \"$argument\"; done\n"
      "  printf 'mark=%s\\n' \"$SPAWN_MARK\"\n"
      "  printf 'cwd=%s\\n' \"$(pwd -P)\"\n"
      "  if [ -n \"$MARKER\" ] && [ -e \"$MARKER\" ]; then echo marker=present; else echo marker=absent; fi\n"
      "  grep '^SigIgn:' /proc/$$/status\n"
      "} > \"$OUT.tmp\"\n"
      "mv \"$OUT.tmp\" \"$OUT\"\n");
  std::filesystem::permissions(script, std::filesystem::perms::owner_all);
  return script;
}

}
