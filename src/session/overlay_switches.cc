// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/overlay_switches.h"

#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "nightcap/config/config_file.h"

namespace nightcap::session {
namespace {

using overlay::Item;

struct Option {
    std::string_view saved;
    std::string_view name;
};

// In the order of config::KeysStyle, KeysPreset, KeysMouse and KeysDevice.
constexpr std::array<Option, 3> kStyles = {{{"keycaps", "Keycaps"}, {"outline", "Outline"}, {"pill", "Pill"}}};
constexpr std::array<Option, 3> kPresets = {{{"movement", "Movement"}, {"action", "Action"}, {"full", "Full"}}};
constexpr std::array<Option, 3> kMouse = {{{"off", "Off"}, {"clicks", "Clicks"}, {"movement", "Movement"}}};
constexpr std::array<Option, 3> kDevices = {{{"auto", "Auto"}, {"keys", "Keys"}, {"controller", "Controller"}}};

template <typename Value>
overlay::Choice ChoiceOf(std::string_view label, const std::array<Option, 3>& options, Value chosen) {
    overlay::Choice choice{label, {}, static_cast<std::size_t>(chosen)};
    for (const Option& option : options) choice.options.push_back(option.name);
    return choice;
}

std::uint32_t StatsParts(const config::OverlaySettings& settings) {
    return (settings.fps ? kFpsPart : 0U) | (settings.ping ? kPingPart : 0U);
}

void SetStats(config::OverlaySettings& settings, std::uint32_t parts) {
    settings.fps = (parts & kFpsPart) != 0;
    settings.ping = (parts & kPingPart) != 0;
}

// Both, if neither was ever on.
std::uint32_t LastParts(const overlay::Stack& stack) {
    const std::uint32_t last = stack.PartsOf(Item::kStats) & (kFpsPart | kPingPart);
    return last != 0 ? last : kFpsPart | kPingPart;
}

}

OverlaySwitches::OverlaySwitches(std::shared_ptr<overlay::Stack> stack)
    : stack_(std::move(stack)), wake_(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)), stats_parts_(LastParts(*stack_)) {}

overlay::Controls OverlaySwitches::Controls() {
    const auto self = shared_from_this();
    return {
        .toggled = [self] { self->Wake(); },
        .turn = [self](Item item, bool on) { self->Turn(item, on); },
        .choices = [self](Item item) { return self->Choices(item); },
        .choose = [self](Item item, std::size_t choice, std::size_t option) { self->Choose(item, choice, option); }};
}

void OverlaySwitches::Wake() const {
    const std::uint64_t one = 1;
    // Fails only when it is already readable.
    [[maybe_unused]] const ssize_t wrote = ::write(wake_.get(), &one, sizeof one);
}

void OverlaySwitches::Add(Change change) {
    {
        const std::lock_guard guard(lock_);
        change(wanted_);
        waiting_.push_back(std::move(change));
    }
    Wake();
}

std::vector<OverlaySwitches::Change> OverlaySwitches::Take() {
    std::uint64_t count = 0;
    [[maybe_unused]] const ssize_t got = ::read(wake_.get(), &count, sizeof count);
    const std::lock_guard guard(lock_);
    return std::exchange(waiting_, {});
}

void OverlaySwitches::Note(const config::OverlaySettings& now) {
    config::OverlaySettings wanted = now;
    {
        const std::lock_guard guard(lock_);
        for (const Change& change : waiting_) change(wanted);
        wanted_ = wanted;
    }
    const std::uint32_t parts = StatsParts(wanted);
    if (parts != 0) {
        stats_parts_ = parts;
        stack_->SetParts(Item::kStats, parts);
    }
    stack_->SetOn(Item::kLocation, wanted.location);
    stack_->SetOn(Item::kStats, parts != 0);
    stack_->SetOn(Item::kKeys, wanted.keys);
}

config::OverlaySettings OverlaySwitches::Previewed(config::OverlaySettings settings) const {
    settings.location = settings.keys = true;
    if (StatsParts(settings) == 0) SetStats(settings, stats_parts_);
    return settings;
}

void OverlaySwitches::Turn(Item item, bool on) {
    switch (item) {
    case Item::kLocation: Add([on](config::OverlaySettings& settings) { settings.location = on; }); break;
    case Item::kKeys: Add([on](config::OverlaySettings& settings) { settings.keys = on; }); break;
    case Item::kStats:
        Add([parts = on ? stats_parts_.load() : 0U](config::OverlaySettings& settings) { SetStats(settings, parts); });
        break;
    }
}

std::vector<overlay::Choice> OverlaySwitches::Choices(Item item) const {
    const std::lock_guard guard(lock_);
    if (item == Item::kLocation) return {{"Country flag", {}, wanted_.location_flag ? 1U : 0U}};
    if (item == Item::kStats) return {{"Ping", {}, wanted_.ping ? 1U : 0U}, {"FPS", {}, wanted_.fps ? 1U : 0U}};
    if (item != Item::kKeys) return {};
    return {
        ChoiceOf("Style", kStyles, wanted_.keys_style), ChoiceOf("Keys", kPresets, wanted_.keys_preset),
        ChoiceOf("Mouse", kMouse, wanted_.keys_mouse), ChoiceOf("Device", kDevices, wanted_.keys_device)};
}

void OverlaySwitches::Choose(Item item, std::size_t choice, std::size_t option) {
    if (item == Item::kLocation && choice == 0) {
        Add([on = option != 0](config::OverlaySettings& settings) { settings.location_flag = on; });
        return;
    }
    if (item == Item::kStats && choice < 2) {
        Add([choice, on = option != 0](config::OverlaySettings& settings) {
            (choice == 0 ? settings.ping : settings.fps) = on;
        });
        const bool any = [this] {
            const std::lock_guard guard(lock_);
            return StatsParts(wanted_) != 0;
        }();
        // With neither left it is off, which edit mode shows at once.
        if (!any) stack_->Switch(item, false);
        return;
    }
    if (item != Item::kKeys || option >= 3) return;
    Add([choice, option](config::OverlaySettings& settings) {
        if (choice == 0) settings.keys_style = static_cast<config::KeysStyle>(option);
        if (choice == 1) settings.keys_preset = static_cast<config::KeysPreset>(option);
        if (choice == 2) settings.keys_mouse = static_cast<config::KeysMouse>(option);
        if (choice == 3) settings.keys_device = static_cast<config::KeysDevice>(option);
    });
}

std::vector<config::Edit> EditsBetween(const config::OverlaySettings& before, const config::OverlaySettings& after) {
    std::vector<config::Edit> edits;
    const auto flag = [&](const char* key, bool was, bool is) {
        if (was != is) edits.push_back({key, is ? "true" : "false"});
    };
    const auto name = [&](const char* key, const std::array<Option, 3>& options, auto was, auto is) {
        if (was != is) edits.push_back({key, std::string(options[static_cast<std::size_t>(is)].saved)});
    };
    flag("overlay.location", before.location, after.location);
    flag("overlay.location_flag", before.location_flag, after.location_flag);
    flag("overlay.fps", before.fps, after.fps);
    flag("overlay.ping", before.ping, after.ping);
    flag("overlay.keys", before.keys, after.keys);
    name("overlay.keys_style", kStyles, before.keys_style, after.keys_style);
    name("overlay.keys_preset", kPresets, before.keys_preset, after.keys_preset);
    name("overlay.keys_mouse", kMouse, before.keys_mouse, after.keys_mouse);
    name("overlay.keys_device", kDevices, before.keys_device, after.keys_device);
    return edits;
}

std::string SaveOverlayEdits(const std::filesystem::path& file, const std::vector<config::Edit>& edits) {
    std::string error;
    // It refuses when one of these keys changed since the read. This click is the newer change, so read it again.
    for (int attempt = 0; attempt < config::kSaveAttempts; ++attempt) {
        const config::ConfigText disk = config::ReadConfigText(file);
        if (!disk) return disk.error;
        const config::TextEdit saved = config::SaveConfigEdits(file, disk.text, edits);
        if (saved) return {};
        error = saved.error;
    }
    return error;
}

}
