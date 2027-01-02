// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL_video.h>
#include <dlfcn.h>
#include <gtest/gtest.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <thread>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"
#include "test_backends.h"

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
#include <unistd.h>

#include <vector>

#include "catalog.h"
#include "darwin/appkit/ak.h"
#include "graphics/metal.h"
#include "nightcap/darwin/texture_overrides.h"
#include "nightcap/graphics/texture_override.h"
#include "nightcap/metal/resources.h"
#include "png_io.h"
#endif

#if NIGHTCAP_TEST_ASSEMBLES_SHADERS
#include "../air/assembly.h"
#include "../metal/test_shaders.h"
#endif

namespace {
std::atomic<int> g_present_call_us{0};
std::atomic<int> g_next_present_call_us{0};
}

// Stands in for a driver whose present call is slow, as on some laptops.
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
    static const auto real = reinterpret_cast<PFN_vkQueuePresentKHR>(::dlsym(RTLD_NEXT, "vkQueuePresentKHR"));
    const int once_us = g_next_present_call_us.exchange(0);
    std::this_thread::sleep_for(std::chrono::microseconds(once_us > 0 ? once_us : g_present_call_us.load()));
    return real(queue, info);
}

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinMetal : public ::testing::Test {
protected:
    void Load(bool metal) {
        setenv("NIGHTCAP_METAL", metal ? "1" : "0", 1);
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_appkit());
        linker_->add_host_library(make_quartzcore());
        linker_->add_host_library(make_metal());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "metal_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("metal_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
    }

    // With a real window system, so the Metal layer has a window to draw to.
    void LoadWithGpu() {
        if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to use the GPU";
        if (testing::SdlTestBackend() == nullptr) GTEST_SKIP() << "no SDL3 backend";
        mtl::forget_device_failure_for_testing();
        set_metal_encode_thread(std::getenv("NIGHTCAP_TEST_ENCODE_THREAD") != nullptr);
        Load(true);
        ASSERT_EQ(call("_probe_has_device"), 1);
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinMetal, NoDeviceUnlessAskedFor) {
    Load(false);
    EXPECT_EQ(call("_probe_has_device"), 0);
    EXPECT_EQ(call("_probe_all_devices"), 0);
}

TEST_F(DarwinMetal, AMetalLayerStartsOpaque) {
    Load(false);
    EXPECT_EQ(call("_probe_new_layer_is_opaque"), 1);
}

TEST_F(DarwinMetal, DescriptorsWorkWithoutADevice) {
    Load(false);
    EXPECT_EQ(call("_probe_descriptor_defaults"), 1);
    EXPECT_EQ(call("_probe_descriptor_factories"), 1);
    EXPECT_EQ(call("_probe_pass_defaults"), 1);
}

TEST_F(DarwinMetal, DeviceAnswersTheStartupQueries) {
    LoadWithGpu();
    if (IsSkipped()) return;
    EXPECT_EQ(call("_probe_capabilities"), 0x3FF);
    EXPECT_EQ(call("_probe_all_devices"), 1);
    EXPECT_EQ(call("_probe_unknown_message"), 1);
}

TEST_F(DarwinMetal, MakesTexturesBuffersAndQueues) {
    LoadWithGpu();
    if (IsSkipped()) return;
    EXPECT_EQ(call("_probe_texture"), 1);
    EXPECT_EQ(call("_probe_bad_texture"), 1);
    EXPECT_EQ(call("_probe_buffers"), 1);
    EXPECT_EQ(call("_probe_queue"), 1);
}

TEST_F(DarwinMetal, CommandBuffersClearCopyAndRunTheirHandlers) {
    LoadWithGpu();
    if (IsSkipped()) return;
    EXPECT_EQ(call("_probe_clear_and_read"), 1);
    EXPECT_EQ(call("_probe_bad_pass"), 1);
    EXPECT_EQ(call("_probe_blit_upload"), 1);
    EXPECT_EQ(call("_probe_blit_buffers"), 1);
    EXPECT_EQ(call("_probe_replace_region"), 1);
}

TEST_F(DarwinMetal, LayerGivesDrawablesOfItsWindowAndFollowsItsSize) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    const auto frames = probe<int (*)(int)>(linker_, "_probe_layer_frames");
    const auto resize = probe<void (*)(int, int)>(linker_, "_probe_layer_resize");
    ASSERT_TRUE(frames != nullptr && resize != nullptr);
    EXPECT_EQ(frames(10), 10);
    EXPECT_EQ(call("_probe_layer_width"), 640);
    resize(320, 200);
    EXPECT_EQ(frames(3), 3);
    EXPECT_EQ(call("_probe_layer_width"), 320);
    resize(640, 360);  // back to the window's size; on X11 this drops the scaler's images
    EXPECT_EQ(frames(3), 3);
    EXPECT_EQ(call("_probe_layer_width"), 640);
    resize(320, 200);
    EXPECT_EQ(frames(3), 3);
    EXPECT_EQ(call("_probe_layer_width"), 320);
    EXPECT_EQ(call("_probe_layer_close"), 1);
}

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
// The client sizes the layer and makes its targets before it asks for the first drawable.
TEST_F(DarwinMetal, TargetsMadeBeforeTheFirstFrameFollowTheRenderScale) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    const auto make = probe<void* (*)()>(linker_, "_probe_window_target");
    ASSERT_NE(make, nullptr);
    set_metal_render_scale(50);
    const std::shared_ptr<metal::Texture> texture = mtl::texture_of(static_cast<fnd::Id>(make()));
    set_metal_render_scale(100);
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->asked().width, 640U);
    EXPECT_EQ(texture->descriptor().width, 320U);
    EXPECT_EQ(texture->descriptor().height, 180U);
}
#endif

TEST_F(DarwinMetal, AStudioLayerDrawsInTheWindowItsViewMovedTo) {
    LoadWithGpu();
    if (IsSkipped()) return;
    use_host_displays(true);
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    const auto frames = probe<int (*)(int)>(linker_, "_probe_layer_frames");
    const auto move = probe<void (*)()>(linker_, "_probe_layer_change_window");
    ASSERT_TRUE(frames != nullptr && move != nullptr);
    EXPECT_EQ(frames(3), 3);
    move();
    EXPECT_EQ(frames(3), 3);
    use_host_displays(false);
}

TEST_F(DarwinMetal, SplitLayersStackAsTheirViewsAndLeaveWithThem) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    // Before anything is drawn: a skip with frames still queued exits while they are being presented.
    if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "needs a Wayland window";
    ASSERT_EQ(call("_probe_panel_setup"), 1);
    const auto layer = [&](const char* name) { return static_cast<fnd::Id>(probe<void* (*)()>(linker_, name)()); };
    const fnd::Id content = layer("_probe_content_layer");
    const fnd::Id panel = layer("_probe_panel_layer");
    const auto hide = probe<void (*)(int)>(linker_, "_probe_panel_hide");
    const auto remove = probe<void (*)()>(linker_, "_probe_panel_remove");
    ASSERT_TRUE(hide != nullptr && remove != nullptr);
    using Layers = std::vector<fnd::Id>;

    EXPECT_EQ(mtl::layers_over_window(), (Layers{content, panel})) << "a subview's layer is over its parent's";
    hide(1);
    EXPECT_EQ(mtl::layers_over_window(), (Layers{content})) << "a hidden view that draws no more";
    hide(0);
    EXPECT_EQ(mtl::layers_over_window(), (Layers{content, panel}));
    remove();
    EXPECT_EQ(mtl::layers_over_window(), (Layers{content}));
}

class GreenPage final : public ak::Overlay {
public:
    void placed(std::optional<ak::Size>, double) override {}
    void paint(std::uint32_t* pixels, int width, int, int x, int y, graphics::Box box) override {
        for (int row = y + box.y0; row < y + box.y1; ++row)
            std::fill_n(pixels + row * width + x + box.x0, box.x1 - box.x0, 0xff00ff00u);
    }
    void pointer_left() override {}
    void keys_left() override {}
    void keyboard_layout_changed() override {}
};

// Studio's Creator Store: a web page over a panel the GPU draws.
TEST_F(DarwinMetal, APageShowsOverTheLayersItsViewIsOver) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    // Before anything is drawn: a skip with frames still queued exits while they are being presented.
    if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "needs a Wayland window";
    ASSERT_EQ(call("_probe_panel_setup"), 1);
    const auto layer = [&](const char* name) { return static_cast<fnd::Id>(probe<void* (*)()>(linker_, name)()); };
    const fnd::Id content = layer("_probe_content_layer");
    const fnd::Id panel = layer("_probe_panel_layer");
    const auto hide = probe<void (*)(int)>(linker_, "_probe_panel_hide");
    ASSERT_NE(hide, nullptr);
    using Shown = std::vector<fnd::Id>;

    fnd::Id page = fnd::msg<fnd::Id, ak::Rect>(fnd::msg(fnd::as_id(objc::class_named("NSView")), "alloc"),
                                               "initWithFrame:", ak::rect_of(40, 40, 200, 200));
    fnd::msg<void>(ak::S(ak::S(panel).layer_host).superview, "addSubview:", page);
    const auto shown = [&] {
        Shown over = mtl::layers_over_window();
        std::erase_if(over, [&](fnd::Id id) { return id != content && id != panel && id != page; });
        return over;
    };
    GreenPage green;
    ak::set_overlay(page, &green);
    hide(0);
    hide(0);
    EXPECT_EQ(shown(), (Shown{content, panel, page}));
    fnd::msg<void, signed char>(page, "setHidden:", 1);
    hide(0);
    EXPECT_EQ(shown(), (Shown{content, panel}));
    fnd::msg<void, signed char>(page, "setHidden:", 0);
    hide(0);
    EXPECT_EQ(shown(), (Shown{content, panel, page}));
    ak::set_overlay(page, nullptr);
    EXPECT_EQ(shown(), (Shown{content, panel}));
    fnd::msg<void>(page, "removeFromSuperview");
    objc::release(page);
}

// Studio's Manage audience: the GPU draws the whole window before its page is there.
TEST_F(DarwinMetal, APageShowsInAWindowALayerAlreadyFills) {
    LoadWithGpu();
    if (IsSkipped()) return;
    use_host_displays(true);
    const std::shared_ptr<void> player_again(nullptr, [](void*) { use_host_displays(false); });
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    const auto frames = probe<int (*)(int)>(linker_, "_probe_layer_frames");
    ASSERT_NE(frames, nullptr);
    ASSERT_EQ(frames(2), 2);
    const auto content = static_cast<fnd::Id>(probe<void* (*)()>(linker_, "_probe_content_layer")());
    ASSERT_FALSE(std::ranges::contains(mtl::layers_over_window(), content)) << "the layer has the window to itself";

    fnd::Id page = fnd::msg<fnd::Id, ak::Rect>(fnd::msg(fnd::as_id(objc::class_named("NSView")), "alloc"),
                                               "initWithFrame:", ak::rect_of(0, 0, 640, 360));
    fnd::msg<void>(ak::S(content).layer_host, "addSubview:", page);
    GreenPage green;
    ak::set_overlay(page, &green);
    for (int i = 0; i < 20; ++i) {
        frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::vector<fnd::Id> shown = mtl::layers_over_window();
    std::erase_if(shown, [&](fnd::Id id) { return id != content && id != page; });
    EXPECT_EQ(shown, (std::vector<fnd::Id>{content, page}));
    ak::set_overlay(page, nullptr);
    fnd::msg<void>(page, "removeFromSuperview");
    objc::release(page);
}

TEST_F(DarwinMetal, TimedPresentsWaitForTheirTimeAndReportWhenTheyWereShown) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    EXPECT_EQ(call("_probe_layer_timed"), 1);
}

TEST_F(DarwinMetal, MinimumDurationPresentsNeverComeSoonerThanAsked) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    const int interval_us = call("_probe_layer_paced");
    std::printf("  1/60 s minimum: %d us between frames\n", interval_us);
    EXPECT_GE(interval_us, 16600);
}

TEST_F(DarwinMetal, OneSlowPresentCallDoesNotBringTheNextFrameEarly) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    g_next_present_call_us = 20000;
    EXPECT_EQ(call("_probe_layer_timed"), 1);
}

TEST_F(DarwinMetal, ASlowPresentCallDoesNotLowerTheMinimumDurationRate) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    g_present_call_us = 8000;
    const int interval_us = call("_probe_layer_paced");
    g_present_call_us = 0;
    std::printf("  1/60 s minimum, 8 ms present call: %d us between frames\n", interval_us);
    EXPECT_GT(interval_us, 0);
    // Counting the call would make it about 23700. A busy machine on software Vulkan paces up to 2 ms late by itself.
    EXPECT_LE(interval_us, 20000);
}

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
TEST_F(DarwinMetal, TextureOverrideReplacesWhatIsDrawnAndKeepsTheGameTexture) {
    LoadWithGpu();
    if (IsSkipped()) return;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("nightcap-metal-override-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    std::vector<std::uint8_t> level(64);
    for (std::size_t i = 0; i < level.size(); ++i) level[i] = static_cast<std::uint8_t>(i * 3 + 1);
    const graphics::OverrideKey key{graphics::texture::HashBytes(level.data(), level.size()), 4, 4};
    graphics::RgbaImage png{8, 8, std::vector<std::uint8_t>(8 * 8 * 4, 77)};
    ASSERT_TRUE(graphics::texture::WritePng(dir / graphics::texture::OverrideFileName(key), png));
    auto overrides = std::make_shared<graphics::TextureOverrides>(dir, std::filesystem::path());
    set_texture_overrides(overrides);

    std::atomic<fnd::Id> watched{nullptr};
    std::atomic<bool> done{false};
    std::vector<std::thread> readers;
    for (int i = 0; i < 2; ++i) {
        readers.emplace_back([&] {
            while (!done.load()) {
                if (fnd::Id id = watched.load()) (void)mtl::texture_of(id);
            }
        });
    }
    const auto upload = probe<void* (*)()>(linker_, "_probe_override_upload");
    ASSERT_NE(upload, nullptr);
    const auto texture = static_cast<fnd::Id>(upload());
    ASSERT_NE(texture, nullptr);
    watched.store(texture);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (mtl::texture_of(texture) == mtl::game_texture_of(texture) && std::chrono::steady_clock::now() < deadline) {
        overrides->WaitIdle();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    done.store(true);
    for (std::thread& reader : readers) reader.join();

    const std::shared_ptr<metal::Texture> shown = mtl::texture_of(texture);
    const std::shared_ptr<metal::Texture> game = mtl::game_texture_of(texture);
    ASSERT_NE(shown, game);
    EXPECT_EQ(shown->descriptor().width, 8U);
    EXPECT_EQ(shown->descriptor().mip_levels, 4U);
    EXPECT_EQ(shown->descriptor().pixel_format, 70U);
    EXPECT_EQ(game->descriptor().width, 4U);
    EXPECT_EQ(call("_probe_override_readback"), 1);
    probe<void (*)()>(linker_, "_probe_override_release")();
    set_texture_overrides(nullptr);
    std::filesystem::remove_all(dir);
}
#endif

#if NIGHTCAP_TEST_ASSEMBLES_SHADERS
std::vector<std::byte> Metallib(const char* text, air::Stage stage) {
    std::string error;
    const std::vector<std::byte> bitcode = air::Assemble(text, &error);
    EXPECT_FALSE(bitcode.empty()) << error;
    return air::WrapMetallib("main0", stage, bitcode);
}

TEST_F(DarwinMetal, LibrariesPipelinesDrawsAndDispatches) {
    LoadWithGpu();
    if (IsSkipped()) return;
    EXPECT_EQ(call("_probe_bad_libraries"), 1);
    EXPECT_EQ(call("_probe_blit_textures"), 1);
    const std::vector<std::byte> vertex = Metallib(metal::kVertexShader, air::Stage::kVertex);
    const std::vector<std::byte> fragment = Metallib(metal::kTintFragmentShader, air::Stage::kFragment);
    const std::vector<std::byte> kernel = Metallib(metal::kKernelShader, air::Stage::kKernel);
    const auto draw = probe<int (*)(const void*, std::size_t, const void*, std::size_t)>(linker_, "_probe_draw");
    const auto compute = probe<int (*)(const void*, std::size_t)>(linker_, "_probe_compute");
    ASSERT_TRUE(draw != nullptr && compute != nullptr);
    EXPECT_EQ(draw(vertex.data(), vertex.size(), fragment.data(), fragment.size()), 1);
    EXPECT_EQ(compute(kernel.data(), kernel.size()), 1);
}

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
TEST_F(DarwinMetal, FirstDrawAfterAnUploadSamplesTheOverride) {
    LoadWithGpu();
    if (IsSkipped()) return;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("nightcap-metal-first-draw-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    std::vector<std::uint8_t> level(64);
    for (std::size_t i = 0; i < level.size(); ++i) level[i] = static_cast<std::uint8_t>(i * 3 + 1);
    const graphics::OverrideKey key{graphics::texture::HashBytes(level.data(), level.size()), 4, 4};
    graphics::RgbaImage png{8, 8, std::vector<std::uint8_t>(8 * 8 * 4, 77)};
    ASSERT_TRUE(graphics::texture::WritePng(dir / graphics::texture::OverrideFileName(key), png));
    graphics::TextureOverrideOptions options;
    options.prefetch = false;
    options.first_use_wait_per_frame = std::chrono::seconds(5);
    auto overrides = std::make_shared<graphics::TextureOverrides>(dir, std::filesystem::path(), options);
    set_texture_overrides(overrides);
    const std::vector<std::byte> vertex = Metallib(metal::kVertexShader, air::Stage::kVertex);
    const std::vector<std::byte> fragment = Metallib(metal::kTextureFragmentShader, air::Stage::kFragment);
    const auto draw =
        probe<int (*)(const void*, std::size_t, const void*, std::size_t)>(linker_, "_probe_override_first_draw");
    ASSERT_NE(draw, nullptr);
    EXPECT_EQ(draw(vertex.data(), vertex.size(), fragment.data(), fragment.size()), 77);
    const graphics::FirstUseStats stats = overrides->first_use_stats();
    EXPECT_EQ(stats.timeouts, 0U);
    overrides->WaitIdle();
    set_texture_overrides(nullptr);
    std::filesystem::remove_all(dir);
}
#endif
#endif

}
}
