// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/darwin/security.h"
#include "registry.h"

namespace nightcap::darwin {

namespace {

// Outside the range CoreFoundation's own types use.
constexpr unsigned long kFontTypeId = 4001;
constexpr unsigned long kRunTypeId = 4002;

unsigned long font_type_id() { return kFontTypeId; }
unsigned long run_type_id() { return kRunTypeId; }

}  // namespace

loader::HostLibrary make_coretext() {
  loader::HostLibrary library{std::string(kCoreTextInstallName)};
  define(library, "_CTFontGetTypeID", &font_type_id);
  define(library, "_CTRunGetTypeID", &run_type_id);
  return library;
}

}  // namespace nightcap::darwin
