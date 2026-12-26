// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "part_tracker.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <tuple>
#include <utility>

#include "bindings.h"
#include "character_tracker.h"

namespace nightcap::metal {

namespace {

using upscale::CharacterMotion;
using Row = CharacterMotion::Row;

// One item of the client's upload.
struct Item {
    std::uint32_t slot;
    std::array<std::uint32_t, 3> unused;
    std::array<Row, 3> rows;
    std::array<float, 4> scale;
    std::array<float, 12> rest;
};
static_assert(sizeof(Item) == ComputePipeline::kPartUploadBytes);

constexpr std::uint32_t kMostSlots = 1U << 20;

// How far a part's vertices sit from its origin at most, in studs, unless it
// is scaled to more.
constexpr float kReach = 4.0F;

const std::byte* Readable(const std::shared_ptr<Buffer>& buffer, std::uint64_t offset) {
    if (buffer == nullptr || buffer->contents() == nullptr || offset >= buffer->length()) return nullptr;
    return static_cast<const std::byte*>(buffer->contents()) + offset;
}

std::uint64_t Mix(std::uint64_t hash, std::uint64_t value) {
    hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2);
    return hash * 0xFF51AFD7ED558CCDULL;
}

// Plain blocks all share one mesh, so the size counts too.
std::uint64_t Key(const PartDraw& draw) {
    std::uint64_t key = Mix(reinterpret_cast<std::uintptr_t>(draw.indices.get()), draw.indices_offset);
    key = Mix(key, (std::uint64_t{draw.index_count} << 32) | std::bit_cast<std::uint32_t>(draw.base_vertex));
    key = Mix(Mix(key, reinterpret_cast<std::uintptr_t>(draw.positions.get())), draw.positions_offset);
    for (const float size : draw.place.scale) key = Mix(key, std::bit_cast<std::uint32_t>(size));
    return key;
}

float Reach(const PartPlace& place) {
    return std::max({kReach, std::abs(place.scale[0]), std::abs(place.scale[1]), std::abs(place.scale[2])});
}

float Along(const upscale::Matrix& m, std::size_t row, const std::array<float, 3>& p) {
    return m[row * 4] * p[0] + m[row * 4 + 1] * p[1] + m[row * 4 + 2] * p[2] + m[row * 4 + 3];
}

float Length(const upscale::Matrix& m, std::size_t row) {
    return std::hypot(m[row * 4], m[row * 4 + 1], m[row * 4 + 2]);
}

float DistanceSquared(const PartPlace& a, const PartPlace& b) {
    const float x = a.rows[0][3] - b.rows[0][3], y = a.rows[1][3] - b.rows[1][3], z = a.rows[2][3] - b.rows[2][3];
    return x * x + y * y + z * z;
}

// The furthest any vertex can have gone, in studs.
float Moved(const PartPlace& now, const PartPlace& before) {
    float sum = 0.0F;
    for (std::size_t r = 0; r < 3; ++r) {
        const Row& a = now.rows[r];
        const Row& b = before.rows[r];
        sum += (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) * Reach(now) +
               std::abs(a[3] - b[3]);
    }
    return sum;
}

void Write(Row* out, const PartPlace& place) {
    for (std::size_t r = 0; r < 3; ++r) {
        const Row& row = place.rows[r];
        out[r] = {row[0] * place.scale[0], row[1] * place.scale[1], row[2] * place.scale[2], row[3]};
    }
}

}  // namespace

void PartUploads::Note(const StageBindings& kernel, std::uint64_t items) {
    const auto& bound = kernel.buffers[ComputePipeline::kPartUploadSlot];
    const std::byte* const bytes = Readable(bound.buffer, bound.offset);
    if (bytes == nullptr) return;
    items = std::min(items, (bound.buffer->length() - bound.offset) / sizeof(Item));
    const std::lock_guard guard(lock_);
    for (std::uint64_t i = 0; i < items && !too_many_; ++i) {
        Item item;
        std::memcpy(&item, bytes + i * sizeof(Item), sizeof item);
        float size = 0.0F;
        for (const Row& row : item.rows) {
            for (const float value : row) size += std::abs(value);
        }
        // The last threadgroup can run past the client's items.
        if (item.slot >= kMostSlots || !std::isfinite(size) || size == 0.0F) continue;
        if (item.slot >= at_.size()) at_.resize(std::bit_ceil(item.slot + 1));
        std::uint16_t& at = at_[item.slot];
        if (at == 0) {
            // The client is loading a map.
            if (uploads_.size() == kMost) {
                too_many_ = true;
                break;
            }
            uploads_.emplace_back();
            at = static_cast<std::uint16_t>(uploads_.size());
        }
        uploads_[at - 1U] = {item.slot, {item.rows, {item.scale[0], item.scale[1], item.scale[2]}}};
    }
}

void PartUploads::Collect(const PartVertices& vertices, const StageBindings& vertex, std::uint32_t first,
                          std::uint32_t instances, const PartDraw& draw, std::vector<PartDraw>& out) {
    const std::lock_guard guard(lock_);
    if (uploads_.empty() || too_many_) return;
    const auto& bound = vertex.buffers[vertices.slots.slot];
    const std::uint64_t stride = vertices.slots.stride;
    const std::uint64_t offset = bound.offset + vertices.slots.offset + first * stride;
    const std::byte* const bytes = Readable(bound.buffer, offset);
    if (bytes == nullptr || (instances - 1) * stride + sizeof(std::uint32_t) > bound.buffer->length() - offset) return;
    const auto& positions = vertex.buffers[vertices.position.slot];
    for (std::uint32_t i = 0; i < instances; ++i) {
        std::uint32_t slot = 0;
        std::memcpy(&slot, bytes + i * stride, sizeof slot);
        if (slot >= at_.size() || at_[slot] == 0) continue;
        PartDraw& part = out.emplace_back(draw);
        part.positions = positions.buffer;
        part.positions_offset = positions.offset + vertices.position.offset;
        part.stride = vertices.position.stride;
        part.format = vertices.position.format;
        part.slot = slot;
        part.place = uploads_[at_[slot] - 1U].place;
    }
}

void PartUploads::Clear() {
    const std::lock_guard guard(lock_);
    for (const Upload& upload : uploads_) at_[upload.slot] = 0;
    uploads_.clear();
    too_many_ = false;
}

void PartTracker::Match(std::span<const Seen> seen, std::span<Known> known) {
    pairs_.clear();
    if (seen.size() * known.size() > kMostPairs) {
        for (Known& was : known) was.frame = 0;
    } else {
        for (std::uint32_t i = 0; i < seen.size(); ++i) {
            for (std::uint32_t k = 0; k < known.size(); ++k) {
                const float distance = DistanceSquared(seen[i].draw->place, known[k].place);
                if (distance <= CharacterTracker::kJump * CharacterTracker::kJump) pairs_.push_back({distance, i, k});
            }
        }
    }
    std::ranges::sort(pairs_, {}, [](const Pair& pair) { return std::tuple(pair.distance, pair.seen, pair.known); });
    std::vector<bool> placed(seen.size());
    for (const Pair& pair : pairs_) {
        Known& was = known[pair.known];
        if (placed[pair.seen] || was.frame == frame_) continue;
        placed[pair.seen] = true;
        const PartDraw* const draw = seen[pair.seen].draw;
        candidates_.push_back({draw, was.place});
        was.place = draw->place;
        was.frame = frame_;
    }
    for (std::size_t i = 0; i < seen.size(); ++i) {
        if (!placed[i]) added_.push_back({seen[i].key, frame_, seen[i].draw->place});
    }
}

std::span<const PartDraw* const> PartTracker::Follow(std::span<const PartDraw> draws, const Texture* depth,
                                                     const upscale::Camera& now,
                                                     const std::optional<upscale::Camera>& last, VkExtent2D render,
                                                     std::uint32_t budget) {
    ++frame_;
    candidates_.clear();
    chosen_.clear();
    seen_.clear();
    added_.clear();
    picked_triangles_ = 0;
    short_of_ = false;
    if (!last || !upscale::TakesWorldPositions(now)) Forget();
    if (!upscale::TakesWorldPositions(now)) return chosen_;

    for (const PartDraw& draw : draws) {
        if (draw.depth == depth) seen_.push_back({Key(draw), &draw});
    }
    // A part the scene drew twice is one part.
    const auto name = [](const Seen& seen) { return std::pair(seen.key, seen.draw->slot); };
    std::ranges::sort(seen_, {}, name);
    const auto again = std::ranges::unique(seen_, {}, name);
    seen_.erase(again.begin(), again.end());
    for (std::size_t from = 0, to = 0; from < seen_.size(); from = to) {
        while (to < seen_.size() && seen_[to].key == seen_[from].key) ++to;
        const auto same = std::ranges::equal_range(known_, seen_[from].key, {}, &Known::key);
        Match(std::span(seen_).subspan(from, to - from), {same.begin(), same.end()});
    }
    std::erase_if(known_, [this](const Known& known) { return known.frame + kRememberedFrames < frame_; });
    known_.insert(known_.end(), added_.begin(), added_.end());
    std::ranges::sort(known_, {}, &Known::key);

    const upscale::Matrix& m = now.view_projection;
    const float across = Length(m, 0), up = Length(m, 1);
    const float half_height = static_cast<float>(render.height) * 0.5F;
    std::erase_if(candidates_, [&](Candidate& candidate) {
        const PartPlace& place = candidate.draw->place;
        const std::array<float, 3> at{place.rows[0][3], place.rows[1][3], place.rows[2][3]};
        const float reach = Reach(place);
        const float w = Along(m, 3, at);
        if (!(w > -reach) || std::abs(Along(m, 0, at)) > w + reach * (across + 1.0F) ||
            std::abs(Along(m, 1, at)) > w + reach * (up + 1.0F)) {
            return true;
        }
        candidate.pixels_a_stud = up * half_height / std::max(w, 1.0F);
        return candidate.pixels_a_stud < CharacterTracker::kSmallest ||
               Moved(place, candidate.before) * candidate.pixels_a_stud < CharacterTracker::kStillPixels;
    });
    std::ranges::sort(candidates_, std::greater{}, &Candidate::pixels_a_stud);
    for (const Candidate& candidate : candidates_) {
        if (chosen_.size() == CharacterMotion::kMostParts) break;
        if (picked_triangles_ >= budget) {
            short_of_ = true;
            break;
        }
        picked_triangles_ += candidate.draw->index_count / 3;
        chosen_.push_back(candidate.draw);
    }
    triangles_ += picked_triangles_;
    Report(seen_.size());
    return chosen_;
}

void PartTracker::AddMeshes(CharacterMotion::Rows rows, std::vector<upscale::CharacterMesh>& out) const {
    if (chosen_.empty()) return;
    // A part has one bone, so its table sends whatever part number is read to it.
    const std::uint32_t table = rows.first + CharacterMotion::kPartsAt;
    std::memset(rows.all + table, 0, CharacterMotion::kTableRows * sizeof(Row));
    std::uint32_t at = table + CharacterMotion::kTableRows;
    for (std::size_t i = 0; i < chosen_.size(); ++i) {
        const PartDraw& draw = *chosen_[i];
        Write(rows.all + at, draw.place);
        Write(rows.all + at + 3, candidates_[i].before);
        upscale::CharacterMesh mesh;
        mesh.streams[0] = {draw.positions->handle(), draw.positions_offset, draw.stride, draw.format};
        mesh.streams[1] = {draw.positions->handle(), draw.positions_offset, draw.stride, VK_FORMAT_R8G8B8A8_UINT};
        mesh.indices = draw.indices->handle();
        mesh.index_offset = draw.indices_offset;
        mesh.index_type = draw.wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
        mesh.index_count = draw.index_count;
        mesh.base_vertex = draw.base_vertex;
        mesh.cull = draw.cull;
        mesh.front = draw.winding == 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        mesh.now = at;
        mesh.before = at + 3;
        mesh.table = table;
        out.push_back(mesh);
        at += CharacterMotion::kPartRows;
    }
}

void PartTracker::Report(std::size_t moved) {
    moved_ += moved;
    picked_ += chosen_.size();
    constexpr std::uint64_t kEvery = 1800;
    if (frame_ % kEvery != 0) return;
    std::fprintf(stderr, "[upscale] part motion: %.1f of %.1f moved parts a frame, %.0f triangles\n",
                 static_cast<double>(std::exchange(picked_, 0)) / kEvery,
                 static_cast<double>(std::exchange(moved_, 0)) / kEvery,
                 static_cast<double>(std::exchange(triangles_, 0)) / kEvery);
}

}  // namespace nightcap::metal
