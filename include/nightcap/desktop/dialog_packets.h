// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>

namespace nightcap::desktop {

inline constexpr std::size_t kDialogPacketBytes = 4096;

inline constexpr char kPacketMessage = 'M';
inline constexpr char kPacketLogFolder = 'L';
inline constexpr char kPacketProgress = 'P';
inline constexpr char kPacketPercent = '%';
inline constexpr char kPacketFailure = 'F';
inline constexpr char kPacketSuccess = 'S';
inline constexpr char kPacketHeading = 'H';
inline constexpr char kPacketButton = 'B';

inline constexpr std::size_t kAlertMostButtons = 8;
inline constexpr int kAlertExitFirstButton = 100;

}
