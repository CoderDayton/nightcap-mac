// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_DARWIN_CORE_PINNING_H_
#define NIGHTCAP_DARWIN_CORE_PINNING_H_

#include <sched.h>

#include <chrono>
#include <optional>
#include <string_view>

namespace nightcap::darwin {

std::optional<cpu_set_t> ParseCpuList(std::string_view list);

bool CorePinningEnabled();

void KeepMainThreadOnPerformanceCoresAfter(std::chrono::seconds delay);

const char* PinForQos(unsigned qos);

std::optional<cpu_set_t> UnpinnedAffinity();

// performance.cpu_cores: the client sizes its thread pools from the CPU count it is told, so with a limit every
// count it reads is capped at it. 0 removes the cap.
void SetReportedCpuLimit(int limit);
int ReportedCpus(int host);

}

#endif
