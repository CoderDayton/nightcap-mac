// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/spot.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <string_view>
#include <utility>

#include "nightcap/runtime/text_file.h"

namespace nightcap::overlay {
namespace {

using json = nlohmann::json;

constexpr std::array<std::string_view, kItemCount> kItemNames = {"location", "stats"};
constexpr std::array<std::string_view, 3> kEdgeNames = {"near", "middle", "far"};
constexpr float kFarthest = 20'000.0F;
constexpr std::size_t kLargestFile = 64 * 1024;

std::pair<Edge, float> Along(std::int32_t at, std::uint32_t size, std::uint32_t view, float scale) {
    const double middle = at + size / 2.0;
    const auto points = [&](double pixels) { return static_cast<float>(pixels / static_cast<double>(scale)); };
    if (middle < view / 3.0) return {Edge::kNear, points(at)};
    if (middle > view * 2.0 / 3.0) return {Edge::kFar, points(static_cast<double>(view) - at - size)};
    return {Edge::kMiddle, points(middle - view / 2.0)};
}

std::int32_t Back(Edge edge, float points, std::uint32_t size, std::uint32_t view, float scale) {
    const double pixels = static_cast<double>(points) * static_cast<double>(scale);
    double at = pixels;
    if (edge == Edge::kFar) at = static_cast<double>(view) - size - pixels;
    if (edge == Edge::kMiddle) at = (static_cast<double>(view) - size) / 2.0 + pixels;
    const double room = std::max(0.0, static_cast<double>(view) - size);
    return static_cast<std::int32_t>(std::lround(std::clamp(at, 0.0, room)));
}

std::optional<Edge> ReadEdge(const json& entry, const char* key) {
    const auto found = entry.find(key);
    if (found == entry.end() || !found->is_string()) return std::nullopt;
    const auto name = std::ranges::find(kEdgeNames, found->get<std::string>());
    if (name == kEdgeNames.end()) return std::nullopt;
    return static_cast<Edge>(name - kEdgeNames.begin());
}

std::optional<float> ReadDistance(const json& entry, const char* key) {
    const auto found = entry.find(key);
    if (found == entry.end() || !found->is_number()) return std::nullopt;
    const float points = found->get<float>();
    if (!std::isfinite(points) || std::abs(points) > kFarthest) return std::nullopt;
    return points;
}

std::optional<Spot> ReadSpot(const json& entry) {
    if (!entry.is_object()) return std::nullopt;
    const std::optional<Edge> x_edge = ReadEdge(entry, "x_edge"), y_edge = ReadEdge(entry, "y_edge");
    const std::optional<float> x = ReadDistance(entry, "x"), y = ReadDistance(entry, "y");
    const auto base = entry.find("base");
    if (!x_edge || !y_edge || !x || !y || base == entry.end() || !base->is_string()) return std::nullopt;
    return Spot{*x_edge, *x, *y_edge, *y, base->get<std::string>()};
}

}

Spot SpotOf(const Rect& item, Size view, float scale) {
    const auto [x_edge, x] = Along(item.x, item.width, view.width, scale);
    const auto [y_edge, y] = Along(item.y, item.height, view.height, scale);
    return Spot{x_edge, x, y_edge, y, {}};
}

Rect PlaceAt(const Spot& spot, Size item, Size view, float scale) {
    return Rect{
        Back(spot.x_edge, spot.x, item.width, view.width, scale),
        Back(spot.y_edge, spot.y, item.height, view.height, scale), item.width, item.height};
}

Result<Spots> LoadSpots(const std::filesystem::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, kLargestFile);
    if (!read) return fail(read.error);
    Spots spots;
    if (read.missing) return spots;
    const json root = json::parse(read.text, nullptr, false);
    if (!root.is_object()) return fail(file.string() + " is not a JSON object");
    for (std::size_t i = 0; i < kItemCount; ++i) {
        if (const auto entry = root.find(kItemNames[i]); entry != root.end()) spots[i] = ReadSpot(*entry);
    }
    return spots;
}

Result<void> SaveSpots(const std::filesystem::path& file, const Spots& spots) {
    json root = json::object();
    for (std::size_t i = 0; i < kItemCount; ++i) {
        if (!spots[i]) continue;
        root[std::string(kItemNames[i])] = {
            {"x_edge", kEdgeNames[static_cast<std::size_t>(spots[i]->x_edge)]},
            {"x", spots[i]->x},
            {"y_edge", kEdgeNames[static_cast<std::size_t>(spots[i]->y_edge)]},
            {"y", spots[i]->y},
            {"base", spots[i]->base}};
    }
    return runtime::AtomicWritePrivate(file, root.dump(2) + "\n");
}

}
