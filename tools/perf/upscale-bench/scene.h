// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// An analytic 3D scene for judging anti-aliasing: thin wires, poles, sloped
// edges and fine stripes at known depths, so a frame drawn with one sample a
// pixel can be compared with one averaged over many.

#ifndef NIGHTCAP_TOOLS_UPSCALE_BENCH_SCENE_H_
#define NIGHTCAP_TOOLS_UPSCALE_BENCH_SCENE_H_

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace nightcap::upscale::bench {

struct Shot {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // The camera's x; it looks down -z with a 90 degree field of view.
    float camera_x = 0.0F;
    // In pixels, x right and y down: the image moves by it, as in game.
    std::array<float, 2> jitter{};
    // World x of a character at z = -4, if there is one.
    std::optional<float> walker{};
    // How far the camera and the walker moved since the last frame.
    float camera_moved = 0.0F;
    float walker_moved = 0.0F;
};

// One sample a pixel: A2B10G10R10 colour, reverse-Z depth (0.1 / distance)
// and, four half floats each, the walker's motion as SceneInputs::own_motion.
void DrawAliased(const Shot& shot, std::uint32_t* colour, float* depth, std::uint16_t* motion);

// Up to 65504, rounded to the nearest.
std::uint16_t ToHalf(float value);

// `grid` x `grid` samples a pixel, unjittered, as 8-bit RGB; alpha is how
// much of the pixel the walker covers.
std::vector<std::uint8_t> DrawReference(const Shot& shot, int grid);

}  // namespace nightcap::upscale::bench

#endif
