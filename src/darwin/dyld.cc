// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// What libSystem answers for dyld: the loaded images, main executable first.

#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "images.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

struct Images {
  std::vector<std::string> paths;
};

// Never freed: callers keep the name pointers _dyld_get_image_name returns.
std::atomic<const Images*> g_images{nullptr};

const Images* images() { return g_images.load(std::memory_order_acquire); }

std::uint32_t darwin_dyld_image_count() {
  const Images* current = images();
  return current == nullptr ? 0 : static_cast<std::uint32_t>(current->paths.size());
}

const char* darwin_dyld_get_image_name(std::uint32_t index) {
  const Images* current = images();
  if (current == nullptr || index >= current->paths.size()) return nullptr;
  return current->paths[index].c_str();
}

// Fails with the size it needs when the buffer is short.
int darwin_NSGetExecutablePath(char* buffer, std::uint32_t* size) {
  if (size == nullptr) return -1;
  const std::string path = executable_path();
  const auto needed = static_cast<std::uint32_t>(path.size() + 1);
  if (buffer == nullptr || *size < needed) {
    *size = needed;
    return -1;
  }
  std::memcpy(buffer, path.c_str(), needed);
  return 0;
}

}

std::string executable_path() {
  if (const Images* current = images(); current != nullptr && !current->paths.empty()) return current->paths.front();
  char path[4096];
  const ssize_t length = readlink("/proc/self/exe", path, sizeof path);
  return length > 0 ? std::string(path, static_cast<std::size_t>(length)) : std::string();
}

void set_loaded_images(std::span<const loader::ImageInfo> list) {
  auto* next = new Images;
  for (const loader::ImageInfo& image : list) next->paths.push_back(image.path);
  g_images.store(next, std::memory_order_release);
}

void register_dyld(loader::HostLibrary& library) {
  define(library, "__dyld_image_count", &darwin_dyld_image_count);
  define(library, "__dyld_get_image_name", &darwin_dyld_get_image_name);
  define(library, "__NSGetExecutablePath", &darwin_NSGetExecutablePath);
}

}
