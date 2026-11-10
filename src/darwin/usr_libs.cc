// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/darwin/usr_libs.h"

#include <cstdint>

#include "registry.h"

namespace nightcap::darwin {
namespace {

// audit_token_t is passed by value; the sender's pid is its sixth word.
struct AuditToken {
  std::uint32_t val[8];
};

int audit_token_to_pid(AuditToken token) { return static_cast<int>(token.val[5]); }

int resolver_init() { return 0; }
void resolver_close() {}

}  // namespace

loader::HostLibrary make_libbsm() {
  loader::HostLibrary library{"/usr/lib/libbsm.0.dylib"};
  define(library, "_audit_token_to_pid", &audit_token_to_pid);
  return library;
}

loader::HostLibrary make_libresolv() {
  loader::HostLibrary library{"/usr/lib/libresolv.9.dylib"};
  define(library, "_res_9_init", &resolver_init);
  define(library, "_res_9_close", &resolver_close);
  return library;
}

}  // namespace nightcap::darwin
