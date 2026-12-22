// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "character_tracker.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <functional>
#include <utility>

#include "bindings.h"

namespace nightcap::metal {

namespace {

using upscale::CharacterMotion;
using Row = CharacterMotion::Row;

constexpr std::size_t kPoseBytes = CharacterMotion::kPoseRows * sizeof(Row);
static_assert(kPoseBytes == CharacterVertices::kBonesBytes);

// How far a vertex sits from its bone's origin at most, in studs.
constexpr float kReach = 4.0F;

const std::byte* Bytes(const CharacterDraw::Place& place) {
    return static_cast<const std::byte*>(place.buffer->contents()) + place.offset;
}

std::uint64_t Mix(std::uint64_t hash, std::uint64_t value) {
    hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2);
    return hash * 0xFF51AFD7ED558CCDULL;
}

std::uint64_t Key(const CharacterDraw& draw) {
    std::uint64_t key = Mix(reinterpret_cast<std::uintptr_t>(draw.indices.buffer.get()), draw.indices.offset);
    key = Mix(key, (std::uint64_t{draw.index_count} << 32) | std::bit_cast<std::uint32_t>(draw.base_vertex));
    return Mix(key, draw.mesh);
}

float Along(const upscale::Matrix& m, std::size_t row, const std::array<float, 3>& p) {
    return m[row * 4] * p[0] + m[row * 4 + 1] * p[1] + m[row * 4 + 2] * p[2] + m[row * 4 + 3];
}

float Length(const upscale::Matrix& m, std::size_t row) {
    return std::hypot(m[row * 4], m[row * 4 + 1], m[row * 4 + 2]);
}

// Whether any bone's vertices can have gone this many studs.
bool Moved(const Row* now, const Row* before, const std::array<float, 3>& camera_moved, float studs) {
    for (std::size_t bone = 0; bone < CharacterMotion::kPoseRows; bone += 3) {
        float sum = 0.0F;
        for (std::size_t r = 0; r < 3; ++r) {
            const Row& a = now[bone + r];
            const Row& b = before[bone + r];
            sum += (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) * kReach +
                   std::abs(a[3] - b[3] + camera_moved[r]);
        }
        // Not a number, from a bone the mesh lacks, compares false.
        if (sum >= studs) return true;
    }
    return false;
}

}  // namespace

std::optional<CharacterDraw> NoteCharacter(const CharacterVertices& vertices, std::uint32_t fetched,
                                           const StageBindings& vertex) {
    const auto readable = [](const StageBindings::BufferBinding& bound, std::uint64_t bytes) {
        return bound.buffer != nullptr && bound.buffer->contents() != nullptr &&
               bound.offset <= bound.buffer->length() && bytes <= bound.buffer->length() - bound.offset;
    };
    const auto& bones = vertex.buffers[CharacterVertices::kBonesSlot];
    const auto& table = vertex.buffers[CharacterVertices::kTableSlot];
    if (!readable(bones, CharacterVertices::kBonesBytes)) return std::nullopt;
    if (vertices.table && !vertices.weighted && !readable(table, CharacterVertices::kTableBytes)) return std::nullopt;
    CharacterDraw out;
    out.vertices = vertices;
    out.bones = {bones.buffer, bones.offset};
    if (vertices.table && !vertices.weighted) out.table = {table.buffer, table.offset};
    const std::size_t streams = vertices.weighted ? 3 : 2;
    for (std::size_t i = 0; i < streams; ++i) {
        const auto& bound = vertex.buffers[vertices.streams[i].slot];
        // One interleaved buffer is held once.
        const bool again = i > 0 && vertices.streams[i].slot == vertices.streams[0].slot;
        out.streams[i] = {again ? nullptr : bound.buffer, bound.offset};
    }
    for (std::uint32_t left = fetched; left != 0; left &= left - 1) {
        const auto& bound = vertex.buffers[static_cast<std::size_t>(std::countr_zero(left))];
        out.mesh = Mix(Mix(out.mesh, reinterpret_cast<std::uintptr_t>(bound.buffer.get())), bound.offset);
    }
    return out;
}

void CharacterTracker::Forget() { before_.clear(); }

std::expected<CharacterTracker::Tracked*, CharacterTracker::Skip> CharacterTracker::Before(
    const Tracked& now, const std::array<float, 3>& camera_moved) {
    const auto same = std::ranges::equal_range(before_, now.key, {}, &Tracked::key);
    if (same.empty()) return std::unexpected(kNew);
    const Row* const pose = rows_.all + now.at;
    const Row* const old = rows_.all + same.front().at;
    // One mesh drawn twice in one pose is still one character.
    for (const Tracked& other : same) {
        if (std::memcmp(rows_.all + other.at, old, kPoseBytes) != 0) return std::unexpected(kAmbiguous);
    }
    const float jump = std::hypot(pose[0][3] - old[0][3] + camera_moved[0], pose[1][3] - old[1][3] + camera_moved[1],
                                  pose[2][3] - old[2][3] + camera_moved[2]);
    if (!(jump <= kJump)) return std::unexpected(kJumped);
    return &same.front();
}

std::span<const CharacterTracker::Chosen> CharacterTracker::Follow(std::span<const CharacterDraw> draws,
                                                                   const Texture* depth, const upscale::Camera& now,
                                                                   const std::optional<upscale::Camera>& last,
                                                                   VkExtent2D render, CharacterMotion::Rows rows) {
    rows_ = rows;
    candidates_.clear();
    chosen_.clear();
    now_.clear();
    if (!last) {
        Forget();
        ++cuts_;
    }
    const auto skip = [this](Skip why) { ++skipped_[why]; };

    const upscale::Matrix& m = now.view_projection;
    const float across = Length(m, 0), up = Length(m, 1);
    const float half_height = static_cast<float>(render.height) * 0.5F;
    for (const CharacterDraw& draw : draws) {
        if (draw.depth != depth) {
            skip(kOtherDepth);
            continue;
        }
        std::array<Row, 3> bone;
        std::memcpy(bone.data(), Bytes(draw.bones), sizeof bone);
        const std::array<float, 3> at{bone[0][3], bone[1][3], bone[2][3]};
        const float w = Along(m, 3, at);
        // Behind the camera, or past the screen's edges by more than it can reach.
        if (!(w > -kReach) || std::abs(Along(m, 0, at)) > w + kReach * (across + 1.0F) ||
            std::abs(Along(m, 1, at)) > w + kReach * (up + 1.0F)) {
            skip(kOffScreen);
            continue;
        }
        const float pixels = up * half_height / std::max(w, 1.0F);
        if (pixels >= kSmallest) {
            candidates_.push_back({&draw, pixels});
        } else {
            skip(kSmall);
        }
    }
    const std::size_t kept = std::min<std::size_t>(candidates_.size(), CharacterMotion::kMostDraws);
    std::ranges::partial_sort(candidates_, candidates_.begin() + static_cast<std::ptrdiff_t>(kept), std::greater{},
                              &Candidate::pixels_a_stud);
    skipped_[kPastMostDraws] += candidates_.size() - kept;
    candidates_.resize(kept);

    std::array<float, 3> camera_moved{};
    if (last && !upscale::TakesWorldPositions(now)) {
        ++relative_;
        for (std::size_t i = 0; i < 3; ++i) camera_moved[i] = now.position[i] - last->position[i];
    }
    next_row_ = rows.first + CharacterMotion::kCameraRows;
    std::uint32_t triangles = 0;
    for (std::size_t i = 0; i < kept; ++i) {
        const CharacterDraw& draw = *candidates_[i].draw;
        const std::uint32_t at = next_row_;
        next_row_ += CharacterMotion::kPoseRows;
        Row* const pose = rows.all + at;
        std::memcpy(pose, Bytes(draw.bones), kPoseBytes);
        now_.push_back({Key(draw), at});
        if (triangles >= kMostTriangles) {
            skip(kPastMostTriangles);
            continue;
        }
        const std::expected<Tracked*, Skip> match = Before(now_.back(), camera_moved);
        if (!match) {
            skip(match.error());
            continue;
        }
        Tracked* const found = *match;
        if (found->drawn) {
            skip(kDrawnAlready);
            continue;
        }
        const Row* const old = rows.all + found->at;
        if (std::memcmp(pose, old, kPoseBytes) == 0) {
            skip(kSamePose);
            continue;
        }
        if (!Moved(pose, old, camera_moved, kStillPixels / candidates_[i].pixels_a_stud)) {
            skip(kStill);
            continue;
        }
        found->drawn = true;
        triangles += draw.index_count / 3;
        chosen_.push_back({&draw, at, found->at});
    }
    std::ranges::sort(now_, {}, &Tracked::key);
    seen_ += draws.size();
    triangles_ += triangles;
    Report(chosen_.size());
    return chosen_;
}

std::span<const upscale::CharacterMesh> CharacterTracker::Meshes() {
    meshes_.clear();
    std::vector<std::pair<const std::byte*, std::uint32_t>> tables;
    for (const Chosen& chosen : chosen_) {
        const CharacterDraw& draw = *chosen.draw;
        upscale::CharacterMesh mesh;
        if (draw.table.buffer != nullptr) {
            const std::byte* const bytes = Bytes(draw.table);
            const auto known = std::ranges::find(tables, bytes, &std::pair<const std::byte*, std::uint32_t>::first);
            if (known != tables.end()) {
                mesh.table = known->second;
            } else {
                if (tables.size() == CharacterMotion::kMostTables) continue;
                mesh.table = next_row_;
                for (std::uint32_t part = 0; part < CharacterMotion::kTableRows * 4; ++part) {
                    std::memcpy(&rows_.all[next_row_ + part / 4][part % 4], bytes + part * 32 + 28, sizeof(float));
                }
                next_row_ += CharacterMotion::kTableRows;
                tables.emplace_back(bytes, mesh.table);
            }
        }
        mesh.now = chosen.now;
        mesh.before = chosen.before;
        mesh.weighted = draw.vertices.weighted;
        const std::size_t streams = mesh.weighted ? 3 : 2;
        for (std::size_t i = 0; i < streams; ++i) {
            const CharacterDraw::Place& place = draw.streams[i];
            const CharacterVertices::Stream& stream = draw.vertices.streams[i];
            const Buffer& buffer = place.buffer != nullptr ? *place.buffer : *draw.streams[0].buffer;
            mesh.streams[i] = {buffer.handle(), place.offset + stream.offset, stream.stride, stream.format};
        }
        mesh.indices = draw.indices.buffer->handle();
        mesh.index_offset = draw.indices.offset;
        mesh.index_type = draw.wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
        mesh.index_count = draw.index_count;
        mesh.base_vertex = draw.base_vertex;
        mesh.cull = draw.cull;
        mesh.front = draw.winding == 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        meshes_.push_back(mesh);
    }
    return meshes_;
}

void CharacterTracker::Advance() { std::swap(now_, before_); }

void CharacterTracker::Report(std::size_t drawn) {
    picked_ += drawn;
    constexpr std::uint64_t kEvery = 1800;
    if (++frames_ % kEvery != 0) return;
    std::fprintf(stderr, "[upscale] character motion: %.1f of %.1f character draws a frame, %.0f triangles\n",
                 static_cast<double>(std::exchange(picked_, 0)) / kEvery,
                 static_cast<double>(std::exchange(seen_, 0)) / kEvery,
                 static_cast<double>(std::exchange(triangles_, 0)) / kEvery);
    static const bool detailed = std::getenv("NIGHTCAP_GPU_REPORT") != nullptr;
    if (detailed) {
        constexpr std::array<const char*, kSkips> kNames{
            "other depth", "off screen", "small",         "past the draw limit", "past the triangle limit",
            "new",         "ambiguous",  "drawn already", "same pose",           "jumped",
            "still"};
        std::fprintf(stderr, "[upscale]   skipped a frame:");
        for (std::size_t i = 0; i < kSkips; ++i) {
            std::fprintf(stderr, "%s %s %.1f", i == 0 ? "" : ",", kNames[i], static_cast<double>(skipped_[i]) / kEvery);
        }
        std::fprintf(stderr, "; %llu cuts, %llu camera-relative frames of %llu\n",
                     static_cast<unsigned long long>(cuts_), static_cast<unsigned long long>(relative_),
                     static_cast<unsigned long long>(kEvery));
    }
    skipped_ = {};
    cuts_ = relative_ = 0;
}

}  // namespace nightcap::metal
