// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_HOST_HARDWARE_H_
#define NIGHTCAP_RUNTIME_HOST_HARDWARE_H_

#include <cstdint>
#include <string>

namespace nightcap::runtime {

// Hardware facts for the session log header, read from /proc and /sys. Each
// reads "unknown" when the host does not say.
std::string CpuModel();
std::string TotalMemory();
std::uint64_t TotalMemoryBytes();

struct GraphicsHardware {
  std::string devices = "unknown";
  std::string drivers = "unknown";
};

GraphicsHardware DetectGraphicsHardware();

std::string Trim(std::string value);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_HOST_HARDWARE_H_
