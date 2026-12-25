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
#include <limits>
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

// A limb's, for a mesh not measured yet or that the CPU can't read.
constexpr float kUsualSize = 2.0F;
constexpr std::uint32_t kMeasuredAFrame = 16;
constexpr std::size_t kMostSizes = 4096;

// For how many frames without a ranking the player's place still finds them.
constexpr std::uint32_t kPlayerKept = 30;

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

float Distance(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

template <typename T>
bool Load(const Buffer& buffer, std::uint64_t at, T& out) {
    if (buffer.contents() == nullptr || at > buffer.length() || sizeof out > buffer.length() - at) return false;
    std::memcpy(&out, static_cast<const std::byte*>(buffer.contents()) + at, sizeof out);
    return true;
}

// The bone that moves vertex `index`, the first of four when weighted.
std::optional<std::uint32_t> BoneOf(const CharacterDraw& draw, std::int64_t index) {
    const CharacterVertices::Stream& stream = draw.vertices.streams[1];
    const Buffer& buffer = draw.streams[1].buffer != nullptr ? *draw.streams[1].buffer : *draw.streams[0].buffer;
    std::uint8_t bone = 0;
    if (stream.format != VK_FORMAT_R8G8B8A8_UINT ||
        !Load(buffer, draw.streams[1].offset + stream.offset + static_cast<std::uint64_t>(index) * stream.stride, bone))
        return std::nullopt;
    float looked_up = bone;
    if (draw.table.buffer != nullptr) std::memcpy(&looked_up, Bytes(draw.table) + bone * 32 + 28, sizeof looked_up);
    if (!(looked_up >= 0.0F && looked_up < static_cast<float>(CharacterMotion::kPoseRows / 3))) return std::nullopt;
    return static_cast<std::uint32_t>(looked_up);
}

// The diagonal of the box around some of its vertices, as they are posed.
std::optional<float> Measure(const CharacterDraw& draw) {
    constexpr std::uint32_t kSamples = 64;
    const CharacterVertices::Stream& stream = draw.vertices.streams[0];
    if (stream.format != VK_FORMAT_R32G32B32A32_SFLOAT && stream.format != VK_FORMAT_R32G32B32_SFLOAT) {
        return std::nullopt;
    }
    std::array<float, 3> least, most;
    least.fill(std::numeric_limits<float>::max());
    most.fill(std::numeric_limits<float>::lowest());
    const std::uint32_t samples = std::min(kSamples, draw.index_count);
    for (std::uint32_t i = 0; i < samples; ++i) {
        const std::uint64_t at = std::uint64_t{i} * draw.index_count / samples;
        std::uint32_t index = 0;
        std::uint16_t narrow = 0;
        if (draw.wide ? !Load(*draw.indices.buffer, draw.indices.offset + at * 4, index)
                      : !Load(*draw.indices.buffer, draw.indices.offset + at * 2, narrow)) {
            return std::nullopt;
        }
        const std::int64_t vertex = std::int64_t{draw.wide ? index : narrow} + draw.base_vertex;
        if (vertex < 0) return std::nullopt;
        std::array<float, 3> p;
        const std::optional<std::uint32_t> bone = BoneOf(draw, vertex);
        if (!bone ||
            !Load(*draw.streams[0].buffer,
                  draw.streams[0].offset + stream.offset + static_cast<std::uint64_t>(vertex) * stream.stride, p)) {
            return std::nullopt;
        }
        std::array<Row, 3> rows;
        std::memcpy(rows.data(), Bytes(draw.bones) + *bone * sizeof rows, sizeof rows);
        for (std::size_t r = 0; r < 3; ++r) {
            const float placed = rows[r][0] * p[0] + rows[r][1] * p[1] + rows[r][2] * p[2] + rows[r][3];
            least[r] = std::min(least[r], placed);
            most[r] = std::max(most[r], placed);
        }
    }
    const float size = Distance(most, least);
    return std::isfinite(size) ? std::optional(size) : std::nullopt;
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

void CharacterTracker::Forget() {
    before_.clear();
    player_.reset();
}

std::expected<CharacterTracker::Tracked*, CharacterTracker::Skip> CharacterTracker::Before(
    const Tracked& now, const std::array<float, 3>& camera_moved) {
    const auto same = std::ranges::equal_range(before_, now.key, {}, &Tracked::key);
    if (same.empty()) return std::unexpected(kNew);
    std::array<float, 3> place = now.place;
    for (std::size_t i = 0; i < 3; ++i) place[i] += camera_moved[i];
    Tracked* found = nullptr;
    float left_out = std::numeric_limits<float>::max();
    for (Tracked& other : same) {
        if (!other.posed) {
            left_out = std::min(left_out, Distance(place, other.place));
        } else if (found == nullptr) {
            found = &other;
        } else if (std::memcmp(rows_.all + other.at, rows_.all + found->at, kPoseBytes) != 0) {
            // One mesh drawn twice in one pose is still one character.
            return std::unexpected(kAmbiguous);
        }
    }
    if (found == nullptr) return std::unexpected(kNew);
    const float jump = Distance(place, found->place);
    if (!(jump <= kJump)) return std::unexpected(kJumped);
    // Nearer to a clone that was left out, so it is that one.
    if (left_out < jump) return std::unexpected(kNew);
    return found;
}

float CharacterTracker::Size(const CharacterDraw& draw, std::uint32_t& left) {
    const std::uint64_t key = Key(draw);
    if (const auto known = sizes_.find(key); known != sizes_.end()) return known->second;
    if (left == 0) return kUsualSize;
    --left;
    if (sizes_.size() >= kMostSizes) sizes_.clear();
    return sizes_[key] = Measure(draw).value_or(kUsualSize);
}

// The client's camera turns around the player, so theirs is the character that
// stays in the middle of the view, however far out it is.
void CharacterTracker::FindPlayer(const upscale::Camera& now) {
    const std::array<float, 3> origin = upscale::TakesWorldPositions(now) ? std::array<float, 3>{} : now.position;
    std::array<float, 3> last{};
    if (player_) last = {(*player_)[0] - origin[0], (*player_)[1] - origin[1], (*player_)[2] - origin[2]};
    const Candidate* same = nullptr;
    const Candidate* middle = nullptr;
    float same_moved = kJump, middle_aside = kReach;
    for (const Candidate& candidate : candidates_) {
        if (!(candidate.aside < kReach)) continue;
        if (const float moved = Distance(candidate.at, last); player_ && moved < same_moved) {
            same = &candidate;
            same_moved = moved;
        }
        if (candidate.aside < middle_aside) {
            middle = &candidate;
            middle_aside = candidate.aside;
        }
    }
    const Candidate* const found = same != nullptr ? same : middle;
    // In first person the client doesn't draw them, and the camera is their head.
    player_ = now.position;
    if (found != nullptr) {
        for (std::size_t i = 0; i < 3; ++i) (*player_)[i] = found->at[i] + origin[i];
    }
}

void CharacterTracker::Rank(const upscale::Camera& now) {
    FindPlayer(now);
    const std::array<float, 3> origin = upscale::TakesWorldPositions(now) ? std::array<float, 3>{} : now.position;
    std::array<float, 3> player = *player_;
    for (std::size_t i = 0; i < 3; ++i) player[i] -= origin[i];
    std::uint32_t left = kMeasuredAFrame;
    for (Candidate& candidate : candidates_) {
        // Near enough to nothing that the player's smallest piece beats anyone else.
        const float to_player = std::max(Distance(candidate.at, player) - kReach, 0.001F);
        candidate.worth = Size(*candidate.draw, left) / std::min(to_player, std::max(candidate.ahead, 1.0F));
    }
    std::ranges::sort(candidates_, std::greater{}, &Candidate::worth);
}

std::span<const CharacterTracker::Chosen> CharacterTracker::Follow(std::span<const CharacterDraw> draws,
                                                                   const Texture* depth, const upscale::Camera& now,
                                                                   const std::optional<upscale::Camera>& last,
                                                                   VkExtent2D render, CharacterMotion& motion,
                                                                   std::uint32_t poses, std::uint32_t most_triangles) {
    candidates_.clear();
    chosen_.clear();
    now_.clear();
    short_of_poses_ = short_of_triangles_ = false;
    if (!last) {
        Forget();
        ++cuts_;
    }
    const auto skip = [this](Skip why) { ++skipped_[why]; };

    const upscale::Matrix& m = now.view_projection;
    const float across = Length(m, 0), up = Length(m, 1);
    const float half_height = static_cast<float>(render.height) * 0.5F;
    std::uint64_t wanted = 0;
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
            const float aside = std::hypot(Along(m, 0, at) / across, Along(m, 1, at) / up);
            candidates_.push_back({&draw, at, pixels, w, aside});
            wanted += draw.index_count / 3;
        } else {
            skip(kSmall);
        }
    }
    const CharacterMotion::Rows rows = rows_ = motion.Begin(std::min<std::size_t>(candidates_.size(), poses));
    if (rows.fresh) before_.clear();
    const std::size_t kept = std::min<std::size_t>({candidates_.size(), poses, rows.poses});
    if (kept < candidates_.size() || wanted > most_triangles) {
        Rank(now);
        unranked_ = 0;
    } else if (++unranked_ > kPlayerKept) {
        player_.reset();
    }
    skipped_[kPastPoses] += candidates_.size() - kept;
    short_of_poses_ = kept < candidates_.size();

    std::array<float, 3> camera_moved{};
    if (last && !upscale::TakesWorldPositions(now)) {
        ++relative_;
        for (std::size_t i = 0; i < 3; ++i) camera_moved[i] = now.position[i] - last->position[i];
    }
    next_row_ = rows.first + CharacterMotion::kPosesAt;
    std::uint32_t triangles = 0;
    std::size_t i = 0;
    for (; i < kept; ++i) {
        // The rest aren't copied either, which is what they would cost the CPU.
        if (triangles >= most_triangles) {
            skipped_[kPastTriangles] += kept - i;
            short_of_triangles_ = true;
            break;
        }
        const CharacterDraw& draw = *candidates_[i].draw;
        const std::uint32_t at = next_row_;
        next_row_ += CharacterMotion::kPoseRows;
        Row* const pose = rows.all + at;
        std::memcpy(pose, Bytes(draw.bones), kPoseBytes);
        now_.push_back({Key(draw), at, false, true, candidates_[i].at});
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
    posed_ = now_.size();
    for (; i < candidates_.size(); ++i) now_.push_back({Key(*candidates_[i].draw), 0, false, false, candidates_[i].at});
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
            "other depth",   "off screen", "small",  "past the poses", "past the triangles", "new", "ambiguous",
            "drawn already", "same pose",  "jumped", "still"};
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
