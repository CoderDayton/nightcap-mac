// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>

#include "patches.h"
#include "pattern.h"

namespace nightcap::run {
namespace {

// Nightcap owns client updates. With no updater the client skips its version
// check and never starts RobloxPlayerInstaller to replace its own bundle.
bool no_updater() { return false; }

constexpr std::int16_t X = kAnyByte;

// MacUpdateController's updater-exists check, through its second message
// send. Unique in 0.746 and 0.747.
constexpr std::int16_t kUpdaterExists[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x48, 0x49, 0x89,
    0xfc, 0x48, 0x8b, 0x3d, X,    X,    X,    X,    0x48, 0x8b, 0x35, X,    X,    X,    X,    0x4c, 0x8b, 0x35, X,
    X,    X,    X,    0x41, 0xff, 0xd6, 0x48, 0x89, 0xc7, 0xe8, X,    X,    X,    X,    0x48, 0x89, 0xc3, 0x49, 0x8b,
    0x94, 0x24, 0x08, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x35, X,    X,    X,    X,    0x48, 0x89, 0xc7, 0x41, 0xff, 0xd6};

}

const Patch& no_client_self_update() {
  static const Patch patch{"RobloxPlayer", "no client self-update", kUpdaterExists,
                           reinterpret_cast<const void*>(&no_updater), nullptr};
  return patch;
}

}
