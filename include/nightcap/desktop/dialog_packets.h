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
// The color to start from, and back from the helper the one picked.
inline constexpr char kPacketColor = 'C';
// A file window: where it starts, and back from the helper each path picked.
inline constexpr char kPacketFile = 'O';
// One entry of its type menu, as "Places (*.rbxl)".
inline constexpr char kPacketFileType = 'T';
// Opens the window: "open", "many", "save" or "folder".
inline constexpr char kPacketFileKind = 'K';

inline constexpr std::size_t kAlertMostButtons = 8;
inline constexpr int kAlertExitFirstButton = 100;

}
