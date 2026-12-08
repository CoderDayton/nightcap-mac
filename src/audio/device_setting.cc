// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/device_setting.h"

#include <optional>

namespace nightcap::audio {

namespace {

constexpr std::string_view kDefault = "default";
constexpr std::string_view kIdPrefix = "id:";

const char* noun(Direction direction) { return direction == Direction::kPlayback ? "audio output" : "audio input"; }

std::string quoted(std::string_view text) { return "\"" + std::string(text) + "\""; }

std::optional<std::uint32_t> parse_id(std::string_view digits) {
    if (digits.empty()) return std::nullopt;
    std::uint64_t value = 0;
    for (const char c : digits) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
        if (value > 0xffffffffu) return std::nullopt;
    }
    if (value == 0) return std::nullopt;
    return static_cast<std::uint32_t>(value);
}

}

Result<void> validate_setting(std::string_view setting) {
    if (setting.empty()) return fail("audio device setting is empty");
    if (setting.size() > kMaxSettingBytes) {
        return fail("audio device setting is " + std::to_string(setting.size()) + " bytes, longer than " +
                    std::to_string(kMaxSettingBytes));
    }
    for (std::size_t i = 0; i < setting.size(); ++i) {
        const auto byte = static_cast<unsigned char>(setting[i]);
        if (byte < 0x20 || byte == 0x7f) {
            return fail("audio device setting has a control byte (0x" + std::string(1, "0123456789abcdef"[byte >> 4]) +
                        std::string(1, "0123456789abcdef"[byte & 0xf]) + ") at offset " + std::to_string(i));
        }
    }
    return {};
}

Result<DeviceChoice> match_setting(Direction direction, std::string_view setting,
                                   std::span<const DeviceEntry> devices) {
    NIGHTCAP_TRY_VOID(validate_setting(setting));
    if (setting == kDefault) return DeviceChoice{};

    if (direction == Direction::kRecording && setting.starts_with(kIdPrefix)) {
        const auto id = parse_id(setting.substr(kIdPrefix.size()));
        if (!id)
            return fail(std::string("invalid ") + noun(direction) + " id " + quoted(setting) +
                        ": expected id:<nonzero 32-bit decimal number>");
        for (const DeviceEntry& device : devices) {
            if (device.id == *id) return DeviceChoice{false, device.id, device.name};
        }
        return fail(std::string(noun(direction)) + " device " + quoted(setting) + " is unavailable");
    }

    const DeviceEntry* found = nullptr;
    for (const DeviceEntry& device : devices) {
        if (device.name != setting) continue;
        if (found != nullptr) {
            return fail(std::string("more than one ") + noun(direction) + " device is named " + quoted(setting) +
                        (direction == Direction::kPlayback ? "; use default" : "; pick one with id:<number>"));
        }
        found = &device;
    }
    if (found == nullptr) return fail(std::string(noun(direction)) + " device " + quoted(setting) + " is unavailable");
    return DeviceChoice{false, found->id, found->name};
}

}
