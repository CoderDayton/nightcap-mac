// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreAudioInstallName = "/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio";
inline constexpr std::string_view kAudioToolboxInstallName =
    "/System/Library/Frameworks/AudioToolbox.framework/Versions/A/AudioToolbox";

// Devices exist only after start_audio().
loader::HostLibrary make_coreaudio();
loader::HostLibrary make_audiotoolbox();

// Starts SDL audio and lists the devices. SDL needs this on the main thread;
// without it, or without SDL, the HAL has no devices.
void start_audio();

void audio_devices_changed();

}  // namespace nightcap::darwin
