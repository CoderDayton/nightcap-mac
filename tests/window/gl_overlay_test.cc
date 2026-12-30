// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/gl_overlay.h"

#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

#include "nightcap/graphics/overlay_source.h"
#include "window/window.h"

namespace nightcap::window {
namespace {

template <typename Fn>
Fn Proc(const char* name) {
    return reinterpret_cast<Fn>(SDL_GL_GetProcAddress(name));
}
#define NIGHTCAP_GL(name) const auto name = Proc<decltype(&::name)>(#name)

class FixedSource : public graphics::OverlaySource {
public:
    explicit FixedSource(graphics::OverlayFrame frame)
        : frame_(std::make_shared<graphics::OverlayFrame>(std::move(frame))) {}
    void NoteView(std::uint32_t width, std::uint32_t height, float) override { viewed = {width, height}; }
    std::shared_ptr<const graphics::OverlayFrame> Frame() const override { return frame_; }
    std::pair<std::uint32_t, std::uint32_t> viewed{};

private:
    std::shared_ptr<graphics::OverlayFrame> frame_;
};

graphics::OverlayLayer Solid(std::uint64_t id, std::uint32_t size, std::array<std::uint8_t, 4> rgba, int x, int y,
                             float opacity) {
    auto bitmap = std::make_shared<graphics::OverlayBitmap>();
    bitmap->id = id;
    bitmap->width = bitmap->height = size;
    for (std::uint32_t i = 0; i < size * size; ++i) bitmap->rgba.insert(bitmap->rgba.end(), rgba.begin(), rgba.end());
    return {bitmap, x, y, opacity};
}

// The overlay lands where the Vulkan compositor puts it, top-left origin, and the game's state survives it.
TEST(GlOverlay, DrawsLayersAndRestoresTheGamesState) {
    if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a window";
    ASSERT_TRUE(host::Start(64, 48, "Nightcap GL overlay"));
    struct Stopper {
        ~Stopper() {
            graphics::SetOverlaySource(nullptr);
            host::Stop();
        }
    } stopper;
    WindowOptions options;
    options.title = "client";
    options.width = 64;
    options.height = 48;
    options.surface = Surface::kOpenGl;
    const std::uint32_t id = host::OpenWindow(options);
    ASSERT_NE(id, 0U);
    void* context = host::MakeGlContext(id, 3, 2);
    ASSERT_NE(context, nullptr);
    ASSERT_TRUE(host::BindGlContext(id, context));
    SDL_Window* window = host::SdlWindowOf(id);
    int width = 0, height = 0;
    ASSERT_TRUE(SDL_GetWindowSizeInPixels(window, &width, &height));

    NIGHTCAP_GL(glClearColor);
    NIGHTCAP_GL(glClear);
    NIGHTCAP_GL(glReadPixels);
    NIGHTCAP_GL(glEnable);
    NIGHTCAP_GL(glDisable);
    NIGHTCAP_GL(glIsEnabled);
    NIGHTCAP_GL(glViewport);
    NIGHTCAP_GL(glGetIntegerv);
    NIGHTCAP_GL(glActiveTexture);
    NIGHTCAP_GL(glGenTextures);
    NIGHTCAP_GL(glBindTexture);
    NIGHTCAP_GL(glPixelStorei);
    NIGHTCAP_GL(glBlendFunc);
    glClearColor(0.0F, 0.0F, 1.0F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    GLuint game_texture = 0;
    glGenTextures(1, &game_texture);
    glBindTexture(GL_TEXTURE_2D, game_texture);
    glActiveTexture(GL_TEXTURE3);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);
    glViewport(1, 2, 3, 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);

    graphics::OverlayFrame frame;
    frame.layers[0] = Solid(1, 4, {255, 0, 0, 255}, 10, 20, 1.0F);
    frame.layers[1] = Solid(2, 2, {255, 255, 255, 255}, 30, 5, 0.5F);
    frame.layers[2] = Solid(3, 1, {0, 255, 0, 255}, 40, 30, 1.0F);
    frame.layers[2].width = 20;
    frame.layers[2].height = 10;
    frame.layers[3] = Solid(4, 4, {255, 0, 0, 255}, 2, 30, 1.0F);
    auto halves = std::make_shared<graphics::OverlayBitmap>(*frame.layers[3].bitmap);
    for (std::size_t i = 0; i < halves->rgba.size(); i += 4) {
        if (i / 4 % 4 >= 2) halves->rgba[i + 1] = 255;
    }
    frame.layers[3].bitmap = halves;
    frame.layers[3].width = 10;
    frame.layers[3].pieces = std::make_shared<const std::vector<graphics::OverlayPiece>>(
        std::vector<graphics::OverlayPiece>{{2, 0, 2, 2, 5, 1, 1.0F}});
    frame.count = 4;
    const auto source = std::make_shared<FixedSource>(frame);
    graphics::SetOverlaySource(source);
    DrawGlOverlay(window);

    const auto pixel = [&](int x, int y) {
        std::array<std::uint8_t, 4> rgba{};
        glReadPixels(x, height - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        return rgba;
    };
    using Rgba = std::array<std::uint8_t, 4>;
    EXPECT_EQ(pixel(10, 20), (Rgba{255, 0, 0, 255}));
    EXPECT_EQ(pixel(13, 23), (Rgba{255, 0, 0, 255}));
    EXPECT_EQ(pixel(14, 20), (Rgba{0, 0, 255, 255}));
    EXPECT_EQ(pixel(10, 19), (Rgba{0, 0, 255, 255}));
    EXPECT_EQ(pixel(59, 39), (Rgba{0, 255, 0, 255}));
    EXPECT_EQ(pixel(60, 39), (Rgba{0, 0, 255, 255}));
    EXPECT_EQ(pixel(2, 30), (Rgba{0, 0, 255, 255}));
    EXPECT_EQ(pixel(7, 31), (Rgba{255, 255, 0, 255}));
    EXPECT_EQ(pixel(8, 32), (Rgba{255, 255, 0, 255}));
    EXPECT_EQ(pixel(9, 32), (Rgba{0, 0, 255, 255}));
    const Rgba half = pixel(31, 6);
    EXPECT_NEAR(half[0], 128, 2);
    EXPECT_NEAR(half[1], 128, 2);
    EXPECT_EQ(half[2], 255);
    EXPECT_EQ(source->viewed, (std::pair<std::uint32_t, std::uint32_t>(width, height)));

    GLint value = 0, viewport[4] = {};
    EXPECT_EQ(glIsEnabled(GL_DEPTH_TEST), GL_TRUE);
    EXPECT_EQ(glIsEnabled(GL_BLEND), GL_FALSE);
    EXPECT_EQ(glIsEnabled(GL_SCISSOR_TEST), GL_FALSE);
    glGetIntegerv(GL_VIEWPORT, viewport);
    EXPECT_EQ(viewport[0], 1);
    EXPECT_EQ(viewport[3], 4);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &value);
    EXPECT_EQ(value, GL_TEXTURE3);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &value);
    EXPECT_EQ(static_cast<GLuint>(value), game_texture);
    glGetIntegerv(GL_BLEND_SRC_RGB, &value);
    EXPECT_EQ(value, GL_ONE);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &value);
    EXPECT_EQ(value, 8);
    glGetIntegerv(GL_CURRENT_PROGRAM, &value);
    EXPECT_EQ(value, 0);

    host::BindGlContext(id, nullptr);
    host::DropGlContext(context);
    host::CloseWindow(id);
}

}  // namespace
}  // namespace nightcap::window
