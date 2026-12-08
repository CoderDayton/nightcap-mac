// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <map>

#include "nightcap/graphics/gpu_value.h"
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
    if (setting.key == "graphics.gpu") return DeviceKind::kGpu;
    return setting.key == "audio.input_device" ? DeviceKind::kInput : DeviceKind::kOutput;
}

DeviceChoices MakeDeviceChoices(const Setting& setting, const Result<std::vector<std::string>>& devices,
                                std::string_view current) {
    DeviceChoices out;
    for (const Choice& choice : setting.choices)
        out.options.push_back({std::string(choice.value), std::string(choice.label)});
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

DeviceChoices MakeGpuChoices(const Setting& setting, const Result<std::vector<DeviceOption>>& gpus,
                             std::string_view current) {
    DeviceChoices out;
    for (const Choice& choice : setting.choices)
        out.options.push_back({std::string(choice.value), std::string(choice.label)});
    if (gpus) {
        for (const DeviceOption& gpu : *gpus) {
            if (!HasValue(out.options, gpu.value)) out.options.push_back(gpu);
        }
    } else {
        out.status = DeviceListStatus::kUnavailable;
    }
    if (current.empty() || HasValue(out.options, current)) return out;
    const graphics::GpuValue saved = graphics::ParseGpuValue(current);
    DeviceOption kept{std::string(current), std::string(saved.name), gpus ? DeviceMark::kNotFound : DeviceMark::kNone};
    if (gpus) {
        const auto count = [&](auto matches) {
            return std::ranges::count_if(
                *gpus, [&](const DeviceOption& gpu) { return matches(graphics::ParseGpuValue(gpu.value).name); });
        };
        const auto whole = count([&](std::string_view name) { return name == saved.name; });
        const auto part = count([&](std::string_view name) { return name.find(saved.name) != std::string_view::npos; });
        // As PickDevice: an id that isn't here falls to its whole name; a bare name may match in part.
        if (!saved.id.empty() && whole > 0) {
            kept.mark = DeviceMark::kSameModel;
        } else if (saved.id.empty() && whole > 1) {
            kept.mark = DeviceMark::kNotUnique;
        } else if (saved.id.empty() && (whole == 1 || (whole == 0 && part > 0))) {
            kept.mark = DeviceMark::kByName;
        }
    }
    out.options.push_back(std::move(kept));
    return out;
}

}
