// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

// The Mac that Nightcap reports in sysctl and uname: an Intel MacBook Pro on
// macOS 14.6.1, with the strings that release ships. CPU, memory and
// processes are the host's own.

namespace nightcap::darwin::identity {

inline constexpr char kProductVersion[] = "14.6.1";
inline constexpr char kRelease[] = "23.6.0";
inline constexpr char kBuild[] = "23G93";
inline constexpr char kKernelVersion[] =
    "Darwin Kernel Version 23.6.0: Mon Jul 29 21:13:00 PDT 2024; root:xnu-10063.141.2~1/RELEASE_X86_64";
inline constexpr char kModel[] = "MacBookPro16,1";
inline constexpr char kMachine[] = "x86_64";

using Uuid = std::array<std::uint8_t, 16>;

// The hardware UUID (gethostuuid, and later IOPlatformUUID): the host's
// machine-id hashed with Nightcap's application ID, as machine-id(5) asks,
// so it is stable per machine but never the raw ID. Empty without a
// machine-id.
std::optional<Uuid> host_uuid();

// For keys of at most 64 bytes.
std::array<std::uint8_t, 32> hmac_sha256(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message);

}  // namespace nightcap::darwin::identity
