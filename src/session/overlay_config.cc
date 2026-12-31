// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/overlay_config.h"

#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string_view>

#include "nightcap/config/load.h"

namespace nightcap::session {
namespace {

class NoEnvironment final : public runtime::Environment {
public:
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

const char* OnOff(bool on) { return on ? "on" : "off"; }

}

const char* OverlayPositionName(config::OverlayPosition position) {
    switch (position) {
    case config::OverlayPosition::kTopCenter: return "top_center";
    case config::OverlayPosition::kTopRight: return "top_right";
    case config::OverlayPosition::kBottomLeft: return "bottom_left";
    case config::OverlayPosition::kBottomCenter: return "bottom_center";
    case config::OverlayPosition::kBottomRight: return "bottom_right";
    }
    return "bottom_left";
}

bool SameOverlay(const config::OverlaySettings& a, const config::OverlaySettings& b) {
    return a.location == b.location && a.location_flag == b.location_flag && a.location_offset == b.location_offset &&
           a.fps == b.fps && a.ping == b.ping && a.position == b.position &&
           a.update_interval_ms == b.update_interval_ms && a.edit_key == b.edit_key && a.keys == b.keys &&
           a.keys_style == b.keys_style && a.keys_preset == b.keys_preset && a.keys_mouse == b.keys_mouse &&
           a.keys_device == b.keys_device && a.keys_controller == b.keys_controller;
}

bool AnyOverlay(const config::OverlaySettings& settings) { return settings.location || settings.fps || settings.ping; }

std::string DescribeOverlay(const config::OverlaySettings& settings) {
    return std::string("  [server-info] location ") + OnOff(settings.location) + ", flag " +
           OnOff(settings.location_flag) + ", fps " + OnOff(settings.fps) + ", ping " + OnOff(settings.ping) +
           ", stats at " + OverlayPositionName(settings.position) + ", location offset " +
           std::to_string(settings.location_offset) + ", every " + std::to_string(settings.update_interval_ms) + " ms";
}

Result<config::OverlaySettings> ReadOverlaySettings(const std::filesystem::path& file) {
    const config::LoadResult loaded = config::Load(NoEnvironment{}, file);
    if (!loaded) return fail(loaded.error);
    for (const config::IgnoredKey& ignored : loaded.ignored) {
        if (ignored.key.starts_with("overlay.") && !ignored.unknown_key)
            return fail(ignored.key + ": " + ignored.reason);
    }
    return loaded.settings.overlay;
}

OverlayConfigReloader::OverlayConfigReloader(std::filesystem::path file, const config::OverlaySettings& launched)
    : file_(std::move(file)), stamp_(Take(file_)), seen_(launched) {
    if (stamp_) {
        if (Result<config::OverlaySettings> read = ReadOverlaySettings(file_)) seen_ = *read;
    }
}

std::optional<OverlayConfigReloader::Stamp> OverlayConfigReloader::Take(const std::filesystem::path& file) {
    struct stat info{};
    if (::stat(file.c_str(), &info) != 0) return std::nullopt;
    return Stamp{
        static_cast<std::int64_t>(info.st_mtim.tv_sec), static_cast<std::int64_t>(info.st_mtim.tv_nsec),
        static_cast<std::int64_t>(info.st_size), static_cast<std::uint64_t>(info.st_ino)};
}

std::optional<config::OverlaySettings> OverlayConfigReloader::Reload(const config::OverlaySettings& current,
                                                                     std::string* error) {
    if (error != nullptr) error->clear();
    const std::optional<Stamp> stamp = Take(file_);
    if (!stamp || stamp == stamp_) return std::nullopt;
    stamp_ = stamp;
    const Result<config::OverlaySettings> read = ReadOverlaySettings(file_);
    if (!read) {
        if (error != nullptr) *error = read.error().message;
        return std::nullopt;
    }
    config::OverlaySettings next = current;
    if (read->location != seen_.location) next.location = read->location;
    if (read->location_flag != seen_.location_flag) next.location_flag = read->location_flag;
    if (read->location_offset != seen_.location_offset) next.location_offset = read->location_offset;
    if (read->fps != seen_.fps) next.fps = read->fps;
    if (read->ping != seen_.ping) next.ping = read->ping;
    if (read->position != seen_.position) next.position = read->position;
    if (read->update_interval_ms != seen_.update_interval_ms) next.update_interval_ms = read->update_interval_ms;
    if (read->edit_key != seen_.edit_key) next.edit_key = read->edit_key;
    if (read->keys != seen_.keys) next.keys = read->keys;
    if (read->keys_style != seen_.keys_style) next.keys_style = read->keys_style;
    if (read->keys_preset != seen_.keys_preset) next.keys_preset = read->keys_preset;
    if (read->keys_mouse != seen_.keys_mouse) next.keys_mouse = read->keys_mouse;
    if (read->keys_device != seen_.keys_device) next.keys_device = read->keys_device;
    if (read->keys_controller != seen_.keys_controller) next.keys_controller = read->keys_controller;
    seen_ = *read;
    if (SameOverlay(next, current)) return std::nullopt;
    return next;
}

Result<std::unique_ptr<FileWatch>> FileWatch::Create(const std::filesystem::path& file) {
    UniqueFd inotify(::inotify_init1(IN_NONBLOCK | IN_CLOEXEC));
    if (inotify.get() < 0) return fail(std::string("inotify: ") + std::strerror(errno));
    const std::filesystem::path folder = file.parent_path().empty() ? std::filesystem::path(".") : file.parent_path();
    constexpr std::uint32_t kEvents = IN_CLOSE_WRITE | IN_MOVED_TO | IN_MODIFY | IN_CREATE | IN_DELETE | IN_MOVED_FROM;
    if (::inotify_add_watch(inotify.get(), folder.c_str(), kEvents) < 0) {
        return fail("cannot watch " + folder.string() + ": " + std::strerror(errno));
    }
    return std::unique_ptr<FileWatch>(new FileWatch(std::move(inotify), file.filename().string()));
}

bool FileWatch::Drain() {
    bool changed = false;
    alignas(inotify_event) char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(inotify_.get(), buffer, sizeof buffer);
        if (got <= 0) break;
        for (ssize_t at = 0; at < got;) {
            inotify_event event{};
            std::memcpy(&event, buffer + at, sizeof event);
            const std::string_view name(buffer + at + sizeof event, ::strnlen(buffer + at + sizeof event, event.len));
            if ((event.mask & IN_Q_OVERFLOW) != 0 || name == name_) changed = true;
            at += static_cast<ssize_t>(sizeof event + event.len);
        }
    }
    return changed;
}

}
