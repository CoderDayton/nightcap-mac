// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdlib>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"
#include "test_backends.h"

#if NIGHTCAP_HAVE_METAL
#include "graphics/metal.h"
#include "nightcap/metal/resources.h"
#endif

#if NIGHTCAP_TEST_ASSEMBLES_SHADERS
#include "../air/assembly.h"
#include "../metal/test_shaders.h"
#endif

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

#if NIGHTCAP_HAVE_METAL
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

TEST_F(DarwinMetal, TimedPresentsWaitForTheirTimeAndReportWhenTheyWereShown) {
    LoadWithGpu();
    if (IsSkipped()) return;
    ASSERT_EQ(call("_probe_layer_setup"), 1);
    EXPECT_EQ(call("_probe_layer_timed"), 1);
}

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

#endif

}
}
