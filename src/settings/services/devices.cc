// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <map>

#include "nightcap/settings/services.h"

namespace nightcap::settings {
namespace {

bool HasValue(const std::vector<DeviceOption>& options, std::string_view value) {
  return std::ranges::any_of(options, [&](const DeviceOption& option) { return option.value == value; });
}

bool IsDeviceNumber(std::string_view value) {
  if (!value.starts_with("id:") || value.size() == 3) return false;
  return std::ranges::all_of(value.substr(3), [](char c) { return c >= '0' && c <= '9'; });
}

}

DeviceKind DeviceKindOf(const Setting& setting) {
  return setting.key == "audio.input_device" ? DeviceKind::kInput : DeviceKind::kOutput;
}

DeviceChoices MakeDeviceChoices(const Setting& setting, const Result<std::vector<std::string>>& devices,
                                std::string_view current) {
  DeviceChoices out;
  for (const Choice& choice : setting.choices) out.options.push_back({std::string(choice.value), std::string(choice.label)});
  std::map<std::string_view, int> seen;
  if (devices) {
    for (const std::string& name : *devices) ++seen[name];
    for (const std::string& name : *devices) {
      if (!name.empty() && seen[name] == 1 && !HasValue(out.options, name)) out.options.push_back({name, name});
    }
  } else {
    out.status = DeviceListStatus::kUnavailable;
  }
  if (current.empty() || HasValue(out.options, current)) return out;
  DeviceOption kept{std::string(current), std::string(current), DeviceMark::kNotFound};
  if (DeviceKindOf(setting) == DeviceKind::kInput && IsDeviceNumber(current)) {
    kept = {std::string(current), std::string(current.substr(3)), DeviceMark::kDeviceNumber};
  } else if (seen.contains(current)) {
    kept.mark = DeviceMark::kNotUnique;
  } else if (!devices) {
    kept.mark = DeviceMark::kNone;
  }
  out.options.push_back(std::move(kept));
  return out;
}

}
