// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreVideoInstallName =
    "/System/Library/Frameworks/CoreVideo.framework/Versions/A/CoreVideo";
inline constexpr std::string_view kCoreMediaInstallName =
    "/System/Library/Frameworks/CoreMedia.framework/Versions/A/CoreMedia";
inline constexpr std::string_view kVideoToolboxInstallName =
    "/System/Library/Frameworks/VideoToolbox.framework/Versions/A/VideoToolbox";
inline constexpr std::string_view kIOSurfaceInstallName =
    "/System/Library/Frameworks/IOSurface.framework/Versions/A/IOSurface";

// Pixel buffers live in host memory: none has an IOSurface or a Metal texture.
loader::HostLibrary make_corevideo();
loader::HostLibrary make_iosurface();
loader::HostLibrary make_coremedia();
// H.264 and HEVC through libavcodec, in software; without it sessions fail to open.
loader::HostLibrary make_videotoolbox();

}  // namespace nightcap::darwin
