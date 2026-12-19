// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreAudioInstallName =
    "/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio";
inline constexpr std::string_view kAudioToolboxInstallName =
    "/System/Library/Frameworks/AudioToolbox.framework/Versions/A/AudioToolbox";
inline constexpr std::string_view kAudioUnitInstallName =
    "/System/Library/Frameworks/AudioUnit.framework/Versions/A/AudioUnit";

// Devices exist only after start_audio().
loader::HostLibrary make_coreaudio();
loader::HostLibrary make_audiotoolbox();
// AudioUnit re-exports AudioToolbox, as on macOS.
loader::HostLibrary make_audiounit();

struct AudioDevices {
    std::string output = "default";
    std::string input = "default";
};

// The client's system default devices play to, or record from, `devices`.
// SDL needs this on the main thread; without it the HAL has no devices.
void start_audio(const AudioDevices& devices = {});

bool microphone_enabled();

void audio_devices_changed();

}  // namespace nightcap::darwin
