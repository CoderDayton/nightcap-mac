// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Resource limits. struct rlimit has the same layout on both, but Darwin's
// RLIM_INFINITY is 2^63-1 and Linux's is ~0.

#include <sys/resource.h>

#include <cerrno>
#include <cstdint>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

struct DarwinRlimit {
  std::uint64_t cur;
  std::uint64_t max;
};
static_assert(sizeof(DarwinRlimit) == sizeof(rlimit));

constexpr std::uint64_t kDarwinInfinity = abi::DARWIN_RLIM_INFINITY;

std::uint64_t to_darwin(rlim_t host) { return host == RLIM_INFINITY || host > kDarwinInfinity ? kDarwinInfinity : host; }
rlim_t to_host(std::uint64_t darwin) { return darwin >= kDarwinInfinity ? RLIM_INFINITY : darwin; }

int host_resource(int darwin) {
  const int host = generated::rlimit_to_host(darwin, -1);
  if (host < 0) *darwin_errno_location() = abi::DARWIN_EINVAL;
  return host;
}

int darwin_getrlimit(int resource, DarwinRlimit* out) {
  const int host = host_resource(resource);
  if (host < 0) return -1;
  rlimit limit{};
  errno = 0;
  if (::getrlimit(static_cast<__rlimit_resource_t>(host), &limit) != 0) {
    store_host_errno();
    return -1;
  }
  *out = {to_darwin(limit.rlim_cur), to_darwin(limit.rlim_max)};
  return 0;
}

int darwin_setrlimit(int resource, const DarwinRlimit* in) {
  const int host = host_resource(resource);
  if (host < 0) return -1;
  const rlimit limit{to_host(in->cur), to_host(in->max)};
  errno = 0;
  if (::setrlimit(static_cast<__rlimit_resource_t>(host), &limit) != 0) {
    store_host_errno();
    return -1;
  }
  return 0;
}

}  // namespace

void register_resource(loader::HostLibrary& library) {
  define(library, "_getrlimit", &darwin_getrlimit);
  define(library, "_setrlimit", &darwin_setrlimit);
}

}  // namespace nightcap::darwin
