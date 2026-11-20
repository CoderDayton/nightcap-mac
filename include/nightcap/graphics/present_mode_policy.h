// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace nightcap::config {
enum class PresentMode;
enum class Vsync;
}

namespace nightcap::graphics {

enum class PresentModePolicy { kVsync, kUnthrottled, kFifo, kMailbox, kImmediate };

PresentModePolicy ResolvePresentModePolicy(config::PresentMode mode, config::Vsync vsync);

void SetPresentModePolicy(PresentModePolicy policy);
PresentModePolicy CurrentPresentModePolicy();

bool IsUnthrottled(PresentModePolicy policy);

inline constexpr int kUnsyncedScreenFramesPerSecond = 9999;
int ScreenFramesPerSecond(PresentModePolicy policy, double refresh_hz);
int SwapIntervalFor(PresentModePolicy policy);
const char* PresentModePolicyName(PresentModePolicy policy);

}
