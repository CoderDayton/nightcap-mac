// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <time.h>

#include "generated/abi.h"
#include "generated/translate.h"

namespace nightcap::darwin {

// mach_absolute_time's clock: nanoseconds on Intel Macs, stopped during
// sleep. dispatch_time and kevent's NOTE_MACHTIME count on it too.
inline constexpr clockid_t kUptimeClock = generated::clock_to_host(abi::DARWIN_CLOCK_UPTIME_RAW, CLOCK_MONOTONIC_RAW);

}
