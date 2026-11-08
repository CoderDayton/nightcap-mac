// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::loader {

enum class UnresolvedPolicy {
  kFail,  // a missing library or non-weak symbol fails the load, as on macOS
  kStub,  // bind it to a stub that reports the import and aborts when called
};

struct LoadOptions {
  // Stands in for the macOS root when an absolute dependency path is not a
  // host library. Without it, those dependencies are unresolved: Nightcap
  // never loads them from the Linux filesystem.
  std::optional<std::filesystem::path> system_root;
  UnresolvedPolicy unresolved = UnresolvedPolicy::kFail;
};

struct UnboundImport {
  std::string image;
  std::string library;
  std::string symbol;
};

struct ImageInfo {
  std::string path;
  std::string install_name;  // empty for the main executable
  std::uintptr_t header_address = 0;
  std::intptr_t slide = 0;
};

// Unloading is not supported while loaded code may still run: destroy a
// Linker only after its code has finished.
class Linker {
 public:
  explicit Linker(LoadOptions options = {});
  ~Linker();
  Linker(const Linker&) = delete;
  Linker& operator=(const Linker&) = delete;

  void add_host_library(HostLibrary library);

  Result<void> load_executable(const std::filesystem::path& path);

  Result<void> run_initializers(int argc, char** argv, char** envp);

  std::optional<std::uintptr_t> entry_address() const;

  std::optional<std::uintptr_t> find_symbol(std::string_view name) const;

  std::vector<ImageInfo> images() const;
  std::span<const UnboundImport> unbound_imports() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}
