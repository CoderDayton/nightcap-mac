// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/darwin/opengl.h"

#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace nightcap::darwin {
namespace {

const char* const kNames[] = {
#define GL(name) #name,
#include "opengl_functions.inc"
#undef GL
};
constexpr std::size_t kCount = sizeof kNames / sizeof kNames[0];
constexpr std::size_t kStubSize = 8;

// One page of stubs, one of slots. A stub is `jmp *slot(%rip)`, so the host driver
// receives the caller's registers untouched; both ABIs are System V x86-64.
std::uint8_t* g_stubs = nullptr;
void** g_slots = nullptr;

std::uint64_t unready() { return 0; }

void build_stubs() {
  const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
  const std::size_t stub_bytes = (kCount * kStubSize + page - 1) / page * page;
  const std::size_t slot_bytes = (kCount * sizeof(void*) + page - 1) / page * page;
  void* memory = mmap(nullptr, stub_bytes + slot_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (memory == MAP_FAILED) {
    std::perror("nightcap: OpenGL stubs");
    std::abort();
  }
  g_stubs = static_cast<std::uint8_t*>(memory);
  g_slots = reinterpret_cast<void**>(g_stubs + stub_bytes);
  for (std::size_t i = 0; i < kCount; ++i) {
    g_slots[i] = reinterpret_cast<void*>(&unready);
    std::uint8_t* stub = g_stubs + i * kStubSize;
    const auto displacement = static_cast<std::int32_t>(reinterpret_cast<std::uint8_t*>(&g_slots[i]) - (stub + 6));
    stub[0] = 0xff;
    stub[1] = 0x25;
    std::memcpy(stub + 2, &displacement, sizeof displacement);
    stub[6] = 0xcc;
    stub[7] = 0xcc;
  }
  mprotect(g_stubs, stub_bytes, PROT_READ | PROT_EXEC);
}

}  // namespace

loader::HostLibrary make_opengl() {
  static std::once_flag once;
  std::call_once(once, build_stubs);
  loader::HostLibrary library{std::string(kOpenGLInstallName)};
  for (std::size_t i = 0; i < kCount; ++i) library.define(std::string("_") + kNames[i], g_stubs + i * kStubSize);
  return library;
}

void bind_opengl(void* (*lookup)(const char* name)) {
  if (g_slots == nullptr) return;
  for (std::size_t i = 0; i < kCount; ++i) {
    void* address = lookup(kNames[i]);
    g_slots[i] = address != nullptr ? address : reinterpret_cast<void*>(&unready);
  }
}

}  // namespace nightcap::darwin
