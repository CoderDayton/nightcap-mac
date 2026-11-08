// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// <string.h>, <strings.h> and <wchar.h> string functions. Their ABI is the
// same on Darwin and glibc, so most are the host's own.

#include <strings.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

#include "errno.h"
#include "generated/abi.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

template <std::size_t N>
void memset_pattern(void* destination, const void* pattern, std::size_t size) {
  auto* out = static_cast<unsigned char*>(destination);
  while (size >= N) {
    std::memcpy(out, pattern, N);
    out += N;
    size -= N;
  }
  std::memcpy(out, pattern, size);
}

// C11 Annex K; glibc lacks it. Errors are in Darwin numbering.
int memset_s(void* destination, std::size_t room, int value, std::size_t size) {
  constexpr std::size_t kMaxSize = SIZE_MAX >> 1;
  if (destination == nullptr) return abi::DARWIN_EINVAL;
  if (room > kMaxSize) return abi::DARWIN_E2BIG;
  const bool overflow = size > room;
  volatile auto* out = static_cast<volatile unsigned char*>(destination);
  for (std::size_t i = 0, n = overflow ? room : size; i < n; ++i) {
    out[i] = static_cast<unsigned char>(value);
  }
  return overflow ? abi::DARWIN_EOVERFLOW : 0;
}

[[noreturn]] void buffer_overflow() {
  std::fputs("nightcap: detected buffer overflow\n", stderr);
  std::abort();
}

void check(bool overflow) {
  if (overflow) buffer_overflow();
}

// The _FORTIFY_SOURCE checks clang emits for macOS: the last argument is the
// destination's size as the compiler knew it.
void* memcpy_chk(void* d, const void* s, std::size_t n, std::size_t room) {
  check(n > room);
  return std::memcpy(d, s, n);
}
void* memmove_chk(void* d, const void* s, std::size_t n, std::size_t room) {
  check(n > room);
  return std::memmove(d, s, n);
}
void* memset_chk(void* d, int c, std::size_t n, std::size_t room) {
  check(n > room);
  return std::memset(d, c, n);
}
char* strcpy_chk(char* d, const char* s, std::size_t room) {
  check(std::strlen(s) >= room);
  return std::strcpy(d, s);
}
char* strcat_chk(char* d, const char* s, std::size_t room) {
  check(std::strlen(d) + std::strlen(s) >= room);
  return std::strcat(d, s);
}
char* strncpy_chk(char* d, const char* s, std::size_t n, std::size_t room) {
  check(n > room);
  return std::strncpy(d, s, n);
}
char* strncat_chk(char* d, const char* s, std::size_t n, std::size_t room) {
  check(std::strlen(d) + strnlen(s, n) >= room);
  return std::strncat(d, s, n);
}
std::size_t strlcpy_chk(char* d, const char* s, std::size_t n, std::size_t room) {
  check(n > room);
  return strlcpy(d, s, n);
}
std::size_t strlcat_chk(char* d, const char* s, std::size_t n, std::size_t room) {
  check(n > room);
  return strlcat(d, s, n);
}

}  // namespace

void register_string(loader::HostLibrary& library) {
  define(library, "___bzero", &::bzero);
  define(library, "_memset_pattern4", &memset_pattern<4>);
  define(library, "_memset_pattern8", &memset_pattern<8>);
  define(library, "_memset_pattern16", &memset_pattern<16>);
  define(library, "_memset_s", &memset_s);

  define(library, "___memcpy_chk", &memcpy_chk);
  define(library, "___memmove_chk", &memmove_chk);
  define(library, "___memset_chk", &memset_chk);
  define(library, "___strcpy_chk", &strcpy_chk);
  define(library, "___strcat_chk", &strcat_chk);
  define(library, "___strncpy_chk", &strncpy_chk);
  define(library, "___strncat_chk", &strncat_chk);
  define(library, "___strlcpy_chk", &strlcpy_chk);
  define(library, "___strlcat_chk", &strlcat_chk);
}

}  // namespace nightcap::darwin
