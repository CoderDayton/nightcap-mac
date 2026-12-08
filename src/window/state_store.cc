// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/state_store.h"

#include <sys/stat.h>

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>

#include "nightcap/runtime/text_file.h"

namespace nightcap::window {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr std::size_t kMaxStateBytes = 32 * 1024;
constexpr int kMaxSide = 16384;
constexpr int kMaxCoordinate = 131072;

std::optional<int> IntOf(const json& object, const char* key) {
    const auto found = object.find(key);
    if (found == object.end()) return std::nullopt;
    if (found->is_number_unsigned()) {
        const auto value = found->get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>(INT_MAX)) return std::nullopt;
        return static_cast<int>(value);
    }
    if (!found->is_number_integer()) return std::nullopt;
    const auto value = found->get<std::int64_t>();
    if (value < INT_MIN || value > INT_MAX) return std::nullopt;
    return static_cast<int>(value);
}

std::optional<bool> BoolOf(const json& object, const char* key) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_boolean()) return std::nullopt;
    return found->get<bool>();
}

bool InRange(const WindowPlacement& p) {
    if (p.size.width < kSmallestWindow.width || p.size.width > kMaxSide) return false;
    if (p.size.height < kSmallestWindow.height || p.size.height > kMaxSide) return false;
    if (p.sized_for && (p.sized_for->width <= 0 || p.sized_for->height <= 0)) return false;
    const auto far = [](int v) { return v < -kMaxCoordinate || v > kMaxCoordinate; };
    if (p.position && (far(p.position->x) || far(p.position->y))) return false;
    return true;
}

Result<void> CheckPath(const fs::path& path) {
    if (!path.is_absolute()) return fail("window state path must be absolute");
    return {};
}

void RemoveOrphans(const fs::path& target) {
    const std::string prefix = "." + target.filename().string() + ".tmp.";
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(target.parent_path(), error)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with(prefix) && entry.is_regular_file(error)) fs::remove(entry.path(), error);
    }
}

}

bool SavedSizeFits(const WindowPlacement& placement, PixelSize configured) { return placement.sized_for == configured; }

LaunchLayout LaunchLayoutFor(const WindowPlacement& placement) {
    switch (placement.mode) {
    case WindowMode::kFullscreen: return LaunchLayout::kCreateFullscreen;
    case WindowMode::kMaximized: return LaunchLayout::kMaximizeOnceSized;
    case WindowMode::kWindowed: break;
    }
    return LaunchLayout::kAsCreated;
}

std::string EncodePlacement(const WindowPlacement& placement) {
    json windowed = {
        {"width", placement.size.width},
        {"height", placement.size.height},
        {"has_position", placement.position.has_value()}};
    if (placement.position) {
        windowed["x"] = placement.position->x;
        windowed["y"] = placement.position->y;
    }
    json root = {
        {"schema_version", 1},
        {"fullscreen", placement.mode == WindowMode::kFullscreen},
        {"maximized", placement.mode == WindowMode::kMaximized},
        {"windowed", std::move(windowed)}};
    if (placement.sized_for) {
        root["configured"] = {{"width", placement.sized_for->width}, {"height", placement.sized_for->height}};
    }
    return root.dump();
}

Result<WindowPlacement> DecodePlacement(std::string_view text) {
    const json root = json::parse(text.begin(), text.end(), nullptr, false, true);
    if (!root.is_object()) return fail("window state is not a JSON object");
    const auto windowed = root.find("windowed");
    const std::optional<int> version = IntOf(root, "schema_version");
    if (version != 1 || windowed == root.end() || !windowed->is_object()) {
        return fail("window state has an unsupported schema");
    }
    const std::optional<int> width = IntOf(*windowed, "width");
    const std::optional<int> height = IntOf(*windowed, "height");
    const std::optional<bool> has_position = BoolOf(*windowed, "has_position");
    const std::optional<bool> fullscreen = BoolOf(root, "fullscreen");
    const std::optional<bool> maximized = BoolOf(root, "maximized");
    if (!width || !height || !has_position || !fullscreen || !maximized) {
        return fail("window state has an unsupported schema");
    }
    WindowPlacement placement;
    placement.size = PixelSize{*width, *height};
    placement.mode = *fullscreen  ? WindowMode::kFullscreen
                     : *maximized ? WindowMode::kMaximized
                                  : WindowMode::kWindowed;
    if (*has_position) {
        const std::optional<int> x = IntOf(*windowed, "x");
        const std::optional<int> y = IntOf(*windowed, "y");
        if (!x || !y) return fail("window state position is incomplete");
        placement.position = ScreenPoint{*x, *y};
    }
    if (const auto configured = root.find("configured"); configured != root.end()) {
        const std::optional<int> cw = configured->is_object() ? IntOf(*configured, "width") : std::nullopt;
        const std::optional<int> ch = configured->is_object() ? IntOf(*configured, "height") : std::nullopt;
        if (!cw || !ch) return fail("window state configured size is malformed");
        placement.sized_for = PixelSize{*cw, *ch};
    }
    if (!InRange(placement)) return fail("window state geometry is out of range");
    return placement;
}

Result<std::optional<WindowPlacement>> LoadPlacement(const fs::path& path) {
    NIGHTCAP_TRY_VOID(CheckPath(path));
    const runtime::TextRead read = runtime::ReadTextFile(path, true, kMaxStateBytes);
    if (!read) return fail("cannot safely read window state: " + read.error);
    if (read.missing) return std::optional<WindowPlacement>{};
    if (read.text.size() > kMaxStateBytes) return fail("window state is not a bounded regular file");
    NIGHTCAP_TRY(placement, DecodePlacement(read.text));
    return std::optional<WindowPlacement>(placement);
}

Result<void> StorePlacement(const fs::path& path, const WindowPlacement& placement) {
    NIGHTCAP_TRY_VOID(CheckPath(path));
    if (!InRange(placement)) return fail("window state geometry is out of range");
    NIGHTCAP_TRY_VOID_IN(runtime::EnsurePrivateDirectory(path.parent_path(), runtime::ExistingDirectory::kKeepMode),
                         std::string("cannot create window state directory"));
    struct stat info{};
    if (::lstat(path.c_str(), &info) == 0) {
        if (S_ISLNK(info.st_mode)) return fail("window state target is a symlink");
    } else if (errno != ENOENT) {
        return fail(runtime::ErrnoMessage("cannot inspect window state target", errno));
    }
    NIGHTCAP_TRY_VOID_IN(runtime::AtomicWritePrivate(path, EncodePlacement(placement)),
                         std::string("cannot atomically store window state"));
    return {};
}

PlacementSaver::PlacementSaver(fs::path path)
    : path_(std::move(path)), worker_([this](std::stop_token stop) { Work(std::move(stop)); }) {}

PlacementSaver::~PlacementSaver() {
    (void)Drain();
    worker_.request_stop();
}

void PlacementSaver::Queue(const WindowPlacement& placement) {
    {
        const std::lock_guard hold(guard_);
        pending_ = placement;
        ++queued_;
    }
    progress_.notify_all();
}

Result<void> PlacementSaver::Drain() {
    std::unique_lock hold(guard_);
    progress_.wait(hold, [this] { return settled_ == queued_; });
    if (latest_error_) return std::unexpected(*latest_error_);
    return {};
}

std::optional<Error> PlacementSaver::TakeError() {
    const std::lock_guard hold(guard_);
    return std::exchange(unseen_error_, std::nullopt);
}

std::uint64_t PlacementSaver::write_count() const {
    const std::lock_guard hold(guard_);
    return written_;
}

void PlacementSaver::Work(std::stop_token stop) {
    std::unique_lock hold(guard_);
    while (progress_.wait(hold, stop, [this] { return pending_.has_value(); })) {
        const WindowPlacement placement = *std::exchange(pending_, std::nullopt);
        const std::uint64_t ticket = queued_;
        const bool sweep = !std::exchange(swept_, true);
        hold.unlock();
        if (sweep) RemoveOrphans(path_);
        const Result<void> stored = StorePlacement(path_, placement);
        hold.lock();
        settled_ = ticket;
        if (stored) {
            ++written_;
            latest_error_.reset();
        } else {
            latest_error_ = stored.error();
            unseen_error_ = stored.error();
        }
        progress_.notify_all();
    }
}

}
