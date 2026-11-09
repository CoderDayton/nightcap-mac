// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// nightcap-darwin-tbd: prints a text-based stub (TBD v4) of Nightcap's
// libSystem, so Mach-O code built without an Apple SDK can link against
// exactly the symbols Nightcap provides.

#include <cstdio>

#include "nightcap/darwin/libsystem.h"

int main() {
  const nightcap::loader::HostLibrary library = nightcap::darwin::make_libsystem();
  std::printf("--- !tapi-tbd\n");
  std::printf("tbd-version: 4\n");
  std::printf("targets: [ x86_64-macos ]\n");
  std::printf("install-name: '%s'\n", library.install_name().c_str());
  std::printf("current-version: 1311\n");
  std::printf("exports:\n");
  std::printf("  - targets: [ x86_64-macos ]\n");
  std::printf("    symbols: [");
  const char* separator = " ";
  for (const auto& [name, address] : library.symbols()) {
    std::printf("%s'%s'", separator, name.c_str());
    separator = ", ";
  }
  // The loader answers these libSystem binds itself.
  for (const char* name : {"__tlv_bootstrap", "dyld_stub_binder"}) std::printf(", '%s'", name);
  std::printf(" ]\n...\n");
  return 0;
}
