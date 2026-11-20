// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/present_mode_policy.h"

#include <atomic>
#include <cmath>

#include "nightcap/config/settings.h"

namespace nightcap::graphics {
namespace {

std::atomic<PresentModePolicy> g_policy{PresentModePolicy::kUnthrottled};

}

PresentModePolicy ResolvePresentModePolicy(config::PresentMode mode, config::Vsync vsync) {
  switch (mode) {
    case config::PresentMode::kFifo:
      return PresentModePolicy::kFifo;
    case config::PresentMode::kMailbox:
      return PresentModePolicy::kMailbox;
    case config::PresentMode::kImmediate:
      return PresentModePolicy::kImmediate;
    case config::PresentMode::kAuto:
      break;
  }
  return vsync == config::Vsync::kOn ? PresentModePolicy::kVsync : PresentModePolicy::kUnthrottled;
}

void SetPresentModePolicy(PresentModePolicy policy) { g_policy.store(policy, std::memory_order_release); }

PresentModePolicy CurrentPresentModePolicy() { return g_policy.load(std::memory_order_acquire); }

bool IsUnthrottled(PresentModePolicy policy) {
  return policy == PresentModePolicy::kUnthrottled || policy == PresentModePolicy::kImmediate;
}

int ScreenFramesPerSecond(PresentModePolicy policy, double refresh_hz) {
  if (policy != PresentModePolicy::kVsync && policy != PresentModePolicy::kFifo) return kUnsyncedScreenFramesPerSecond;
  return refresh_hz >= 1 ? static_cast<int>(std::lround(refresh_hz)) : 60;
}

int SwapIntervalFor(PresentModePolicy policy) { return IsUnthrottled(policy) ? 0 : 1; }

const char* PresentModePolicyName(PresentModePolicy policy) {
  switch (policy) {
    case PresentModePolicy::kVsync:
      return "vsync";
    case PresentModePolicy::kUnthrottled:
      return "unthrottled";
    case PresentModePolicy::kFifo:
      return "fifo";
    case PresentModePolicy::kMailbox:
      return "mailbox";
    case PresentModePolicy::kImmediate:
      return "immediate";
  }
  return "unknown";
}

}
