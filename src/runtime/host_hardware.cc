// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "host_hardware.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

namespace nightcap::runtime {
namespace {

std::optional<std::string> ReadFirstLine(const std::filesystem::path& path) {
  std::ifstream input(path);
  std::string value;
  if (!std::getline(input, value)) return std::nullopt;
  value = Trim(std::move(value));
  return value.empty() ? std::nullopt : std::optional<std::string>(std::move(value));
}

std::optional<std::string> ReadKey(const std::filesystem::path& path, std::string_view key) {
  std::ifstream input(path);
  std::string line;
  while (std::getline(input, line)) {
    const std::size_t separator = line.find('=');
    if (separator == std::string::npos || line.compare(0, separator, key) != 0 || separator != key.size()) {
      continue;
    }
    std::string value = Trim(line.substr(separator + 1));
    if (!value.empty()) return value;
  }
  return std::nullopt;
}

std::string HexId(std::optional<std::string> value) {
  if (!value.has_value()) return {};
  std::string result = Trim(std::move(*value));
  if (result.size() > 2 && result[0] == '0' && (result[1] == 'x' || result[1] == 'X')) {
    result.erase(0, 2);
  }
  std::transform(result.begin(), result.end(), result.begin(),
                 [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
  if (result.size() != 4 ||
      !std::all_of(result.begin(), result.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; })) {
    return {};
  }
  return result;
}

struct PciName {
  std::string vendor;
  std::string device;
};

PciName FindPciName(std::string_view vendor_id, std::string_view device_id) {
  constexpr std::array<std::string_view, 3> kDatabases = {
      "/usr/share/hwdata/pci.ids",
      "/usr/share/misc/pci.ids",
      "/usr/share/pci.ids",
  };
  for (const std::string_view database : kDatabases) {
    std::ifstream input{std::string(database)};
    if (!input) continue;
    PciName result;
    bool matching_vendor = false;
    std::string line;
    while (std::getline(input, line)) {
      if (line.empty() || line[0] == '#') continue;
      if (line[0] != '\t') {
        if (matching_vendor) break;
        if (line.size() >= 6 && line.substr(0, 4) == vendor_id && line[4] == ' ' && line[5] == ' ') {
          matching_vendor = true;
          result.vendor = Trim(line.substr(6));
        }
        continue;
      }
      if (!matching_vendor || line.size() < 7 || line[1] == '\t') continue;
      if (line.substr(1, 4) == device_id && line[5] == ' ' && line[6] == ' ') {
        result.device = Trim(line.substr(7));
        return result;
      }
    }
    if (!result.vendor.empty()) return result;
  }
  return {};
}

std::string PciVendorFallback(std::string_view vendor_id) {
  if (vendor_id == "1002") return "AMD";
  if (vendor_id == "10de") return "NVIDIA";
  if (vendor_id == "8086") return "Intel";
  if (vendor_id == "13b5") return "Arm";
  if (vendor_id == "5143") return "Qualcomm";
  if (vendor_id == "14e4") return "Broadcom";
  if (vendor_id == "1af4") return "Virtio";
  if (vendor_id == "15ad") return "VMware";
  return "PCI " + std::string(vendor_id);
}

bool DeviceNodeName(std::string_view name, std::string_view prefix) {
  if (name.size() <= prefix.size() || name.substr(0, prefix.size()) != prefix) return false;
  return std::all_of(name.begin() + static_cast<std::ptrdiff_t>(prefix.size()), name.end(),
                     [](char character) { return std::isdigit(static_cast<unsigned char>(character)) != 0; });
}

}  // namespace

std::string Trim(std::string value) {
  const auto first =
      std::find_if_not(value.begin(), value.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
  const auto last =
      std::find_if_not(value.rbegin(), value.rend(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; })
          .base();
  if (first >= last) return {};
  value = std::string(first, last);
  for (char& character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (character == '"' || std::iscntrl(byte) != 0) character = ' ';
  }
  return value;
}

std::string CpuModel() {
  std::ifstream input("/proc/cpuinfo");
  std::string fallback;
  std::string line;
  while (std::getline(input, line)) {
    const std::size_t separator = line.find(':');
    if (separator == std::string::npos) continue;
    const std::string key = Trim(line.substr(0, separator));
    std::string value = Trim(line.substr(separator + 1));
    if (value.empty()) continue;
    if (key == "model name") return value;
    if (fallback.empty() && (key == "Hardware" || key == "Processor")) fallback = std::move(value);
  }
  if (!fallback.empty()) return fallback;
  return ReadFirstLine("/sys/devices/soc0/machine").value_or("unknown");
}

std::uint64_t TotalMemoryBytes() {
  std::ifstream input("/proc/meminfo");
  std::string key;
  std::uint64_t kibibytes = 0;
  while (input >> key) {
    if (key == "MemTotal:") {
      if (input >> kibibytes && kibibytes <= std::numeric_limits<std::uint64_t>::max() / 1024U) return kibibytes * 1024U;
      break;
    }
    input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
  }
  return 0;
}

std::string TotalMemory() {
  const std::uint64_t bytes = TotalMemoryBytes();
  return bytes == 0 ? "unknown" : std::to_string((bytes / 1024U + 512U) / 1024U) + "MiB";
}

GraphicsHardware DetectGraphicsHardware() {
  std::error_code error;
  std::vector<std::filesystem::path> render_nodes;
  std::vector<std::filesystem::path> card_nodes;
  for (std::filesystem::directory_iterator iterator("/sys/class/drm", error), end; !error && iterator != end;
       iterator.increment(error)) {
    const std::string name = iterator->path().filename().string();
    if (DeviceNodeName(name, "renderD")) {
      render_nodes.push_back(iterator->path());
    } else if (DeviceNodeName(name, "card")) {
      card_nodes.push_back(iterator->path());
    }
  }
  std::vector<std::filesystem::path>& nodes = render_nodes.empty() ? card_nodes : render_nodes;
  std::sort(nodes.begin(), nodes.end());

  std::vector<std::string> seen;
  std::vector<std::string> names;
  std::vector<std::string> drivers;
  for (const auto& node : nodes) {
    error.clear();
    const std::filesystem::path device = std::filesystem::canonical(node / "device", error);
    if (error) continue;
    const std::string identity = device.string();
    if (std::find(seen.begin(), seen.end(), identity) != seen.end()) continue;
    seen.push_back(identity);

    error.clear();
    std::string driver = std::filesystem::read_symlink(device / "driver", error).filename().string();
    if (driver.empty()) driver = ReadKey(device / "uevent", "DRIVER").value_or("unknown");
    const std::string vendor_id = HexId(ReadFirstLine(device / "vendor"));
    const std::string device_id = HexId(ReadFirstLine(device / "device"));
    std::string name = ReadFirstLine(device / "product_name").value_or(std::string());
    if (name.empty() && !vendor_id.empty() && !device_id.empty()) {
      const PciName pci = FindPciName(vendor_id, device_id);
      const std::string vendor = pci.vendor.empty() ? PciVendorFallback(vendor_id) : pci.vendor;
      name = vendor + (pci.device.empty() ? " device " + device_id : " " + pci.device);
    }
    if (name.empty()) name = driver;
    names.push_back(Trim(std::move(name)));
    drivers.push_back(Trim(std::move(driver)));
  }

  if (names.empty()) return {};
  GraphicsHardware result;
  result.devices.clear();
  result.drivers.clear();
  for (std::size_t index = 0; index < names.size(); ++index) {
    if (index != 0) {
      result.devices += "; ";
      result.drivers += "; ";
    }
    result.devices += names[index];
    result.drivers += drivers[index];
  }
  return result;
}

}  // namespace nightcap::runtime
