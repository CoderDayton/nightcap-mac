// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/character_motion.h"

#include <gtest/gtest.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

#include "../air/assembly.h"
#include "../air/shader_pack.h"
#include "command_fixture.h"
#include "metal/bindings.h"
#include "metal/character_tracker.h"
#include "metal/scene_upscale.h"
#include "nightcap/metal/upscale.h"
#include "test_shaders.h"

namespace nightcap::metal {
namespace {

using upscale::CharacterMotion;
using upscale::Matrix;
using Row = CharacterMotion::Row;
using Bones = std::array<Row, CharacterMotion::kPoseRows>;

constexpr std::uint32_t kSize = 128;
constexpr std::uint32_t kScreen = 192;
constexpr std::uint32_t kMeshSlot = 20;
constexpr std::uint32_t kOtherSlot = 21;
constexpr std::uint32_t kTriangles = 16;
constexpr std::uint32_t kAll = upscale::MotionBudget::kGpuTriangles.most;
constexpr std::uint32_t kAllPoses = CharacterMotion::kMostPoses;
constexpr std::array<std::uint8_t, 4> kWeights{100, 80, 50, 25};

struct Vertex {
    std::array<float, 4> position{};
    std::array<std::uint8_t, 4> bones{};
    std::array<std::uint8_t, 4> weights{};
    std::array<std::uint8_t, 4> part{};
    std::array<std::uint8_t, 4> other{};
};

std::uint32_t TableBone(std::uint32_t part) { return (part * 7 + 3) % 72; }

Bones PoseAt(float time) {
    Bones out;
    for (std::uint32_t bone = 0; bone < 72; ++bone) {
        const float phase = static_cast<float>(bone);
        const float turn = 0.004F * phase + 0.03F * time, lean = 0.1F - 0.005F * phase + 0.02F * time;
        const float c = std::cos(turn), s = std::sin(turn), k = std::cos(lean), l = std::sin(lean);
        out[bone * 3] = {c * k, -s, c * l, 0.004F * phase + 0.2F * time};
        out[bone * 3 + 1] = {s * k, c, s * l, -0.003F * phase - 0.1F * time};
        out[bone * 3 + 2] = {-l, 0.0F, k, -0.01F * phase + 0.15F * time};
    }
    return out;
}

// Looks down -z with reversed, infinite depth.
upscale::Camera CameraAt(float x, float y, float z) {
    constexpr float kFocal = 1.7F, kNear = 0.1F;
    upscale::Camera out;
    out.view_projection = {kFocal, 0, 0, -kFocal * x, 0, kFocal, 0, -kFocal * y, 0, 0, 0, kNear, 0, 0, -1, z};
    out.position = {x, y, z};
    return out;
}

using Point = std::array<float, 4>;
Point Times(const Matrix& m, const Point& p) {
    Point out{};
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t column = 0; column < 4; ++column) out[row] += m[row * 4 + column] * p[column];
    }
    return out;
}

class CharacterMotionTest : public MetalCommandTest {
protected:
    void SetUp() override {
        MetalCommandTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.queueFamilyIndex = device_->vulkan().queue_family();
        ASSERT_EQ(vkCreateCommandPool(device_->vulkan().device(), &pool, nullptr, &pool_), VK_SUCCESS);
        mesh_ = Shared(kTriangles * 3 * sizeof(Vertex));
        indices_ = Shared(kTriangles * 3 * 2);
        zeros_ = Shared(65536);
        globals_ = Shared(1024);
        table_ = Shared(CharacterVertices::kTableBytes);
        pose_ = Shared(sizeof(Bones));
        readback_ = Shared(kScreen * kScreen * 12);
        FillMesh();
    }
    void TearDown() override {
        if (pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_->vulkan().device(), pool_, nullptr);
        mesh_ = indices_ = zeros_ = globals_ = table_ = pose_ = readback_ = nullptr;
        MetalCommandTest::TearDown();
    }

    void FillMesh() {
        auto* const vertices = static_cast<Vertex*>(mesh_->contents());
        auto* const indices = static_cast<std::uint16_t*>(indices_->contents());
        for (std::uint32_t t = 0; t < kTriangles; ++t) {
            const float x = -4.0F + 2.0F * static_cast<float>(t % 4), y = -4.0F + 2.0F * static_cast<float>(t / 4);
            const std::array<Point, 3> corners{
                {{x + 0.2F, y + 0.2F, 0, 1}, {x + 1.8F, y + 0.2F, 0, 1}, {x + 1.0F, y + 1.8F, 0, 1}}};
            for (std::uint32_t corner = 0; corner < 3; ++corner) {
                Vertex& vertex = vertices[t * 3 + corner];
                vertex.position = corners[corner];
                for (std::uint32_t i = 0; i < 4; ++i) vertex.bones[i] = static_cast<std::uint8_t>(t + i * 16);
                vertex.weights = kWeights;
                vertex.part = {static_cast<std::uint8_t>(t), 9, 9, 9};
                indices[t * 3 + corner] = static_cast<std::uint16_t>(t * 3 + corner);
            }
        }
        for (std::uint32_t part = 0; part < 256; ++part) {
            const auto bone = static_cast<float>(TableBone(part));
            std::memcpy(static_cast<std::byte*>(table_->contents()) + part * 32 + 28, &bone, sizeof bone);
        }
    }

    // The 4x4 that moves triangle `t`, by the rule of the shader's kind.
    static Matrix BoneOf(const CharacterVertices& kind, const Bones& bones, std::uint32_t t) {
        Matrix out{};
        out[15] = 1.0F;
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                if (kind.weighted) {
                    for (std::uint32_t i = 0; i < 4; ++i) {
                        out[r * 4 + c] += bones[(t + i * 16) * 3 + r][c] * static_cast<float>(kWeights[i]) / 255.0F;
                    }
                } else {
                    out[r * 4 + c] = bones[(kind.table ? TableBone(t) : t) * 3 + r][c];
                }
            }
        }
        return out;
    }

    void Submit(const std::function<void(VkCommandBuffer)>& record) {
        const VkDevice device = device_->vulkan().device();
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        ASSERT_EQ(vkAllocateCommandBuffers(device, &allocate, &commands), VK_SUCCESS);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        vkBeginCommandBuffer(commands, &begin);
        record(commands);
        vkEndCommandBuffer(commands);
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        const std::lock_guard guard(device_->queue_lock());
        ASSERT_EQ(vkQueueSubmit(device_->vulkan().queue(), 1, &submit, VK_NULL_HANDLE), VK_SUCCESS);
        vkQueueWaitIdle(device_->vulkan().queue());
        vkFreeCommandBuffers(device, pool_, 1, &commands);
    }

    static void Move(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
                     VkImageLayout to) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {aspect, 0, 1, 0, 1};
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    static float Half(std::uint16_t bits) {
        const int exponent = (bits >> 10) & 31;
        const float fraction = static_cast<float>(bits & 1023) / 1024.0F;
        const float size = exponent == 0 ? std::ldexp(fraction, -14) : std::ldexp(1.0F + fraction, exponent - 15);
        return (bits & 0x8000) != 0 ? -size : size;
    }

    CharacterDraw Drawn(const CharacterVertices& kind, const Texture* depth, std::uint64_t other = 0) const {
        StageBindings vertex;
        vertex.WriteBuffer(kOtherSlot) = {zeros_, other};
        vertex.WriteBuffer(CharacterVertices::kBonesSlot) = {pose_, 0};
        vertex.WriteBuffer(CharacterVertices::kTableSlot) = {table_, 0};
        vertex.WriteBuffer(kMeshSlot) = {mesh_, 0};
        std::optional<CharacterDraw> out = NoteCharacter(kind, 1U << kMeshSlot | 1U << kOtherSlot, vertex);
        EXPECT_TRUE(out);
        out->indices = {indices_, 0};
        out->index_count = kTriangles * 3;
        out->depth = depth;
        return *out;
    }

    // Null for a shader without a character's bones. Without depth, it draws the
    // screen: its fragments read texture 0, as the client's do.
    std::shared_ptr<RenderPipeline> PipelineOf(std::span<const std::byte> bytes, bool with_depth = true) {
        const auto library = Library::Create(device_, bytes);
        const std::shared_ptr<Function> function = library ? (*library)->Find("main0") : nullptr;
        if (function == nullptr || function->stage() != air::Stage::kVertex) return nullptr;
        const auto compiled = function->Compile();
        EXPECT_TRUE(compiled);
        if (!compiled) return nullptr;
        RenderPipelineDescriptor descriptor;
        descriptor.vertex = function;
        descriptor.colors[0].pixel_format = kRGBA8Unorm;
        if (with_depth) {
            descriptor.depth_format = kDepth32Float;
        } else {
            std::string error;
            const auto texel = Library::Create(device_, air::WrapMetallib("main0", air::Stage::kFragment,
                                                                          air::Assemble(kTexelFragmentShader, &error)));
            EXPECT_TRUE(texel) << error;
            if (texel) descriptor.fragment = (*texel)->Find("main0");
        }
        descriptor.layouts[kMeshSlot].stride = sizeof(Vertex);
        bool bones = false;
        for (const air::Argument& argument : (*compiled)->entry.arguments) {
            bones |= argument.kind == air::Argument::Kind::kBuffer && argument.index == CharacterVertices::kBonesSlot &&
                     argument.buffer_size == CharacterVertices::kBonesBytes;
            if (argument.kind != air::Argument::Kind::kVertexInput) continue;
            constexpr std::uint64_t kUChar4 = 3, kFloat4 = 31;
            std::uint32_t at = offsetof(Vertex, other);
            if (argument.name == "IN_BoneIndices") at = offsetof(Vertex, bones);
            if (argument.name == "IN_BoneWeights") at = offsetof(Vertex, weights);
            if (argument.name == "IN_Extra" || argument.name == "IN_ColorExtra") at = offsetof(Vertex, part);
            const bool whole = argument.type_name.starts_with("uint");
            descriptor.attributes[argument.index] = {whole ? kUChar4 : kFloat4, whole ? at : 0, kMeshSlot};
        }
        if (!bones) return nullptr;
        auto made = RenderPipeline::Create(device_, descriptor);
        EXPECT_TRUE(made) << (made ? "" : made.error().message);
        return made ? std::shared_ptr<RenderPipeline>(std::move(*made)) : nullptr;
    }

    void SetCamera(const upscale::Camera& camera) {
        std::memcpy(globals_->contents(), camera.view_projection.data(), sizeof(Matrix));
        std::memcpy(static_cast<std::byte*>(globals_->contents()) + 176, camera.position.data(), 12);
    }

    void DrawCharacter(CommandBuffer& buffer, const std::shared_ptr<RenderPipeline>& pipeline) {
        for (std::uint32_t slot = 0; slot < kMeshSlot; ++slot) buffer.SetBuffer(air::Stage::kVertex, slot, zeros_, 0);
        buffer.SetBuffer(air::Stage::kVertex, 0, globals_, 0);
        buffer.SetBuffer(air::Stage::kVertex, CharacterVertices::kBonesSlot, pose_, 0);
        buffer.SetBuffer(air::Stage::kVertex, CharacterVertices::kTableSlot, table_, 0);
        buffer.SetBuffer(air::Stage::kVertex, kMeshSlot, mesh_, 0);
        auto nearest = std::make_shared<DepthStencil>();
        nearest->depth_compare = 6;
        nearest->depth_write = true;
        if (pipeline->descriptor().depth_format != 0) {
            buffer.SetDepthStencil(std::shared_ptr<const DepthStencil>(nearest));
        }
        buffer.SetRenderPipeline(pipeline);
        const Result<void> drew = buffer.DrawIndexed(Primitive::kTriangle, kTriangles * 3, false, indices_, 0, 1, 0, 0);
        EXPECT_TRUE(drew) << (drew ? "" : drew.error().message);
    }

    static RenderPass ScenePass(std::shared_ptr<Texture> target, std::shared_ptr<Texture> depth) {
        RenderPass pass = ClearPass(std::move(target), {0, 0, 0, 1});
        pass.depth.texture = std::move(depth);
        pass.depth.load = LoadAction::kClear;
        pass.depth.store = StoreAction::kStore;
        pass.depth.clear = {0, 0, 0, 0};
        return pass;
    }

    void CopyOut(VkCommandBuffer commands, VkImage motion, const Texture& depth, VkImageLayout depth_layout,
                 std::uint32_t size) {
        Move(commands, motion, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Move(commands, depth.image(), VK_IMAGE_ASPECT_DEPTH_BIT, depth_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {size, size, 1};
        vkCmdCopyImageToBuffer(commands, motion, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_->handle(), 1, &copy);
        copy.bufferOffset = VkDeviceSize{size} * size * 8;
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vkCmdCopyImageToBuffer(commands, depth.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_->handle(), 1,
                               &copy);
    }

    // Frames as the client makes them: the 3D pass at `render`, then the screen.
    void PlayFrames(std::uint32_t render, bool follow) {
        std::shared_ptr<RenderPipeline> scene, screen;
        for (const auto& bytes : air::PackMetallibs()) {
            if ((scene = PipelineOf(bytes)) == nullptr) continue;
            screen = PipelineOf(bytes, false);
            break;
        }
        if (scene == nullptr) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
        SetSceneCharacterMotion(follow);
        const auto color = Target(kRGBA8Unorm, kScreen), depth = Target(kDepth32Float, kScreen);
        const auto window = Target(kRGBA8Unorm, kScreen);
        const std::shared_ptr<Texture> drawable = Texture::WrapSwapchainImage(
            window->image(), window->view(), VK_NULL_HANDLE, kRGBA8Unorm, {kScreen, kScreen}, nullptr, 0);
        for (int frame = 0; frame < 8; ++frame) {
            const float time = 0.5F * static_cast<float>(frame);
            const Bones pose = PoseAt(time);
            std::memcpy(pose_->contents(), pose.data(), sizeof pose);
            SetCamera(CameraAt(0.05F * time, 0.0F, 10.0F));
            auto buffer = NewBuffer();
            ASSERT_TRUE(buffer->BeginRenderPass(ScenePass(color, depth)));
            buffer->SetViewport({0, 0, static_cast<double>(render), static_cast<double>(render), 0, 1});
            DrawCharacter(*buffer, scene);
            buffer->EndRenderPass();
            ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(drawable, {0, 0, 0, 1})));
            buffer->SetTexture(air::Stage::kFragment, 0, color);
            DrawCharacter(*buffer, screen);
            buffer->EndRenderPass();
            Run(*buffer);
        }
        const upscale::CharacterMotion* const motion = device_->upscaler().character_motion();
        SetSceneCharacterMotion(false);
        SetSceneUpscaling(false, upscale::UpscalerKind::kSgsr2);
        if (!follow) {
            EXPECT_EQ(motion, nullptr);
            return;
        }
        ASSERT_NE(motion, nullptr) << "no frame was upscaled with a character in it";
        Submit([&](VkCommandBuffer commands) {
            CopyOut(commands, motion->image(), *depth, depth->submitted_layout(), render);
        });
        const auto* const moved = static_cast<const std::uint16_t*>(readback_->contents());
        const auto* const depths = reinterpret_cast<const float*>(moved + std::size_t{render} * render * 4);
        int covered = 0, followed = 0;
        for (std::size_t i = 0; i < std::size_t{render} * render; ++i) {
            covered += depths[i] > 0.0F ? 1 : 0;
            followed += Half(moved[i * 4 + 2]) > 0.0F ? 1 : 0;
        }
        EXPECT_GT(covered, 2000);
        EXPECT_EQ(followed, covered);
    }

    // Null for anything but a rigid part's shader, which reads its place from
    // the client's global list of instances.
    std::shared_ptr<RenderPipeline> PartPipelineOf(std::span<const std::byte> bytes) {
        const auto library = Library::Create(device_, bytes);
        const std::shared_ptr<Function> function = library ? (*library)->Find("main0") : nullptr;
        if (function == nullptr || function->stage() != air::Stage::kVertex) return nullptr;
        const auto compiled = function->Compile();
        EXPECT_TRUE(compiled);
        if (!compiled) return nullptr;
        RenderPipelineDescriptor descriptor;
        descriptor.vertex = function;
        descriptor.colors[0].pixel_format = kRGBA8Unorm;
        descriptor.depth_format = kDepth32Float;
        descriptor.layouts[kMeshSlot].stride = sizeof(Vertex);
        descriptor.layouts[kOtherSlot] = {4, 2};
        bool instanced = false;
        for (const air::Argument& argument : (*compiled)->entry.arguments) {
            if (argument.name == "IN_BoneIndices" || argument.buffer_size == CharacterVertices::kBonesBytes) {
                return nullptr;
            }
            if (argument.kind != air::Argument::Kind::kVertexInput) continue;
            constexpr std::uint64_t kUChar4 = 3, kFloat4 = 31, kUInt = 36;
            if (argument.name == "instanceID") {
                instanced = true;
                descriptor.attributes[argument.index] = {kUInt, 0, kOtherSlot};
                continue;
            }
            const bool whole = argument.type_name.starts_with("uint");
            descriptor.attributes[argument.index] = {
                whole ? kUChar4 : kFloat4, whole ? static_cast<std::uint32_t>(offsetof(Vertex, other)) : 0U, kMeshSlot};
        }
        if (!instanced) return nullptr;
        auto made = RenderPipeline::Create(device_, descriptor);
        EXPECT_TRUE(made) << (made ? "" : made.error().message);
        return made ? std::shared_ptr<RenderPipeline>(std::move(*made)) : nullptr;
    }

    // The client's kernel that puts parts that moved into its list of instances.
    std::shared_ptr<ComputePipeline> PartUpload() {
        for (const auto& bytes : air::PackMetallibs()) {
            const auto library = Library::Create(device_, bytes);
            const std::shared_ptr<Function> function = library ? (*library)->Find("main0") : nullptr;
            if (function == nullptr || function->stage() != air::Stage::kKernel) continue;
            const auto compiled = function->Compile();
            if (!compiled) continue;
            for (const air::Argument& argument : (*compiled)->entry.arguments) {
                if (argument.type_name != "fullData") continue;
                auto made = ComputePipeline::Create(device_, function);
                EXPECT_TRUE(made) << (made ? "" : made.error().message);
                return made ? std::shared_ptr<ComputePipeline>(std::move(*made)) : nullptr;
            }
        }
        return nullptr;
    }

    VkCommandPool pool_ = VK_NULL_HANDLE;
    std::shared_ptr<Buffer> mesh_, indices_, zeros_, globals_, table_, pose_, readback_;
};

// Each of the client's character shaders draws the scene's depth; the motion
// must cover the same pixels and point where each one was.
TEST_F(CharacterMotionTest, FollowsWhatTheClientsShadersDrew) {
    const auto libraries = air::PackMetallibs();
    if (libraries.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    const upscale::Camera camera_before = CameraAt(0.1F, -0.05F, 10.2F), camera_now = CameraAt(0.0F, 0.0F, 10.0F);
    const Bones before = PoseAt(0.0F), now = PoseAt(1.0F);
    constexpr std::array<float, 2> kJitter{0.3125F, -0.1875F};
    int weighted = 0, by_table = 0, direct = 0, shadows = 0, number = 0;
    for (const auto& bytes : libraries) {
        ++number;
        const std::shared_ptr<RenderPipeline> pipeline = PipelineOf(bytes);
        if (pipeline == nullptr) continue;
        ASSERT_TRUE(pipeline->character()) << "a shader with the client's bones is not known as a character";
        const CharacterVertices kind = *pipeline->character();
        ++(kind.weighted ? weighted : kind.table ? by_table : direct);

        SetCamera(camera_now);
        std::memcpy(pose_->contents(), now.data(), sizeof now);
        const auto target = Target(kRGBA8Unorm, kSize);
        const auto depth = Target(kDepth32Float, kSize);
        auto buffer = NewBuffer();
        ASSERT_TRUE(buffer->BeginRenderPass(ScenePass(target, depth)));
        buffer->SetViewport({kJitter[0], kJitter[1], kSize, kSize, 0, 1});
        DrawCharacter(*buffer, pipeline);
        buffer->EndRenderPass();
        Run(*buffer);

        CharacterTracker tracker;
        const std::array draws{Drawn(kind, depth.get())};
        std::memcpy(pose_->contents(), before.data(), sizeof before);
        EXPECT_TRUE(
            tracker.Follow(draws, depth.get(), camera_before, std::nullopt, {kSize, kSize}, **motion, kAllPoses, kAll)
                .empty());
        tracker.Advance();
        std::memcpy(pose_->contents(), now.data(), sizeof now);
        ASSERT_EQ(
            tracker.Follow(draws, depth.get(), camera_now, camera_before, {kSize, kSize}, **motion, kAllPoses, kAll)
                .size(),
            1U);
        Submit([&](VkCommandBuffer commands) {
            Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, depth->submitted_layout(),
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            upscale::SceneInputs inputs;
            inputs.depth = depth->view();
            inputs.depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            inputs.depth_samples = 1;
            inputs.depth_image = depth->image();
            inputs.depth_format = depth->format().format;
            inputs.render = {kSize, kSize};
            inputs.camera.jitter = kJitter;
            const Result<void> done = (*motion)->Record(commands, tracker.Meshes(), camera_now.view_projection,
                                                        camera_before.view_projection, inputs);
            ASSERT_TRUE(done) << done.error().message;
            EXPECT_NE(inputs.own_motion, VkImageView{});
            CopyOut(commands, (*motion)->image(), *depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kSize);
        });

        const auto* const moved = static_cast<const std::uint16_t*>(readback_->contents());
        const auto* const depths = reinterpret_cast<const float*>(moved + kSize * kSize * 4);
        const std::optional<Matrix> unproject = upscale::Inverse(camera_now.view_projection);
        ASSERT_TRUE(unproject);
        std::array<Matrix, kTriangles> to_mesh, to_before;
        for (std::uint32_t t = 0; t < kTriangles; ++t) {
            to_mesh[t] = upscale::Multiply(*upscale::Inverse(BoneOf(kind, now, t)), *unproject);
            to_before[t] = upscale::Multiply(camera_before.view_projection, BoneOf(kind, before, t));
        }
        int covered = 0, followed = 0;
        float worst = 0.0F, worst_depth = 0.0F;
        for (std::uint32_t y = 0; y < kSize; ++y) {
            for (std::uint32_t x = 0; x < kSize; ++x) {
                const std::size_t pixel = std::size_t{y} * kSize + x;
                const float z = depths[pixel];
                const float own = Half(moved[pixel * 4 + 2]);
                covered += z > 0.0F ? 1 : 0;
                followed += own > 0.0F ? 1 : 0;
                EXPECT_FALSE(own > 0.0F && z == 0.0F);
                if (own <= 0.0F) continue;
                const float u = (static_cast<float>(x) + 0.5F - kJitter[0]) / kSize;
                const float v = (static_cast<float>(y) + 0.5F - kJitter[1]) / kSize;
                float error = std::numeric_limits<float>::max(), depth_error = error;
                for (std::uint32_t t = 0; t < kTriangles; ++t) {
                    Point p = Times(to_mesh[t], {u * 2 - 1, 1 - v * 2, z, 1});
                    for (float& value : p) value /= p[3] != 0.0F && &value != &p[3] ? p[3] : 1.0F;
                    p[3] = 1.0F;
                    const float left = -4.0F + 2.0F * static_cast<float>(t % 4);
                    const float low = -4.0F + 2.0F * static_cast<float>(t / 4);
                    if (std::abs(p[2]) > 0.02F || p[0] < left || p[0] > left + 2 || p[1] < low || p[1] > low + 2)
                        continue;
                    const Point clip = Times(to_before[t], p);
                    const float dx = (clip[0] / clip[3] * 0.5F + 0.5F - u - Half(moved[pixel * 4])) * kSize;
                    const float dy = (0.5F - clip[1] / clip[3] * 0.5F - v - Half(moved[pixel * 4 + 1])) * kSize;
                    if (std::hypot(dx, dy) >= error) continue;
                    error = std::hypot(dx, dy);
                    depth_error = std::abs(clip[2] / clip[3] / own - 1.0F);
                }
                worst = std::max(worst, error);
                worst_depth = std::max(worst_depth, depth_error);
            }
        }
        // Shadow map shaders write a fixed 0.5, so nothing there may be followed.
        if (*std::max_element(depths, depths + kSize * kSize) > 0.03F) {
            ++shadows;
            EXPECT_EQ(followed, 0) << "shader " << number;
            continue;
        }
        EXPECT_TRUE(covered > 2000 && followed == covered && worst < 0.02F && worst_depth < 0.002F)
            << "shader " << number << " (weighted " << kind.weighted << ", table " << kind.table << "): " << followed
            << " of " << covered << " pixels, off by " << worst << " pixels and " << worst_depth << " of the depth";
    }
    std::printf("character shaders: %d weighted, %d by table, %d direct; %d for shadow maps\n", weighted, by_table,
                direct, shadows);
    EXPECT_GT(weighted, 0);
    EXPECT_GT(by_table, 0);
    EXPECT_GT(direct, 0);
}

TEST_F(CharacterMotionTest, FollowsWhileSgsr2Upscales) {
    SetSceneUpscaling(true, upscale::UpscalerKind::kSgsr2);
    PlayFrames(kSize, true);
}

TEST_F(CharacterMotionTest, FollowsWhileFsrUpscales) {
    SetSceneUpscaling(true, upscale::UpscalerKind::kFsr3);
    PlayFrames(kSize, true);
}

TEST_F(CharacterMotionTest, FollowsWhileTaaSmooths) {
    SetSceneAntiAliasing(upscale::UpscalerKind::kTaa);
    PlayFrames(kScreen, true);
}

// A knife on a back is a rigid part. The client gives a part that moves another
// place in its list each frame, and draws parts with one mesh together.
TEST_F(CharacterMotionTest, FollowsRigidParts) {
    const std::shared_ptr<ComputePipeline> upload = PartUpload();
    if (upload == nullptr) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    constexpr std::uint32_t kParts = 3, kStill = 2, kPlaces = 24, kFirst = 2;
    constexpr float kScale = 0.2F;
    struct Item {
        std::uint32_t place = 0;
        std::array<std::uint32_t, 3> unused{};
        std::array<Row, 3> rows{};
        std::array<float, 4> scale{};
        std::array<float, 12> rest{};
    };
    static_assert(sizeof(Item) == 128);
    const auto rows_of = [](std::uint32_t part, int frame) -> std::array<Row, 3> {
        const float t = static_cast<float>(frame % 20 < 10 ? frame % 20 : 20 - frame % 20) * 0.1F;
        if (part == kStill) return {{{1, 0, 0, 0}, {0, 1, 0, 3}, {0, 0, 1, 0}}};
        if (part == 1) return {{{1, 0, 0, 1.5F}, {0, 1, 0, 1.0F - t}, {0, 0, 1, 0}}};
        const float c = std::cos(t), s = std::sin(t);
        return {{{c, -s, 0, -2.5F + t}, {s, c, 0, -1}, {0, 0, 1, 0}}};
    };
    const auto matrix_of = [&](std::uint32_t part, int frame) {
        Matrix out{};
        const std::array<Row, 3> rows = rows_of(part, frame);
        for (std::size_t i = 0; i < 12; ++i) out[i] = rows[i / 4][i % 4] * (i % 4 < 3 ? kScale : 1.0F);
        out[15] = 1.0F;
        return out;
    };
    std::shared_ptr<RenderPipeline> screen;
    for (const auto& bytes : air::PackMetallibs()) {
        if ((screen = PipelineOf(bytes, false)) != nullptr) break;
    }
    ASSERT_NE(screen, nullptr);
    SetSceneAntiAliasing(upscale::UpscalerKind::kTaa);
    SetSceneCharacterMotion(true);
    const auto places = Shared(std::uint64_t{kPlaces} * 112), items = Shared(64 * sizeof(Item)), ids = Shared(64);
    const auto color = Target(kRGBA8Unorm, kScreen), depth = Target(kDepth32Float, kScreen);
    const auto window = Target(kRGBA8Unorm, kScreen);
    const std::shared_ptr<Texture> drawable = Texture::WrapSwapchainImage(
        window->image(), window->view(), VK_NULL_HANDLE, kRGBA8Unorm, {kScreen, kScreen}, nullptr, 0);
    const upscale::Camera camera = CameraAt(0, 0, 10);
    SetCamera(camera);
    auto nearest = std::make_shared<DepthStencil>();
    nearest->depth_compare = 6;
    nearest->depth_write = true;
    // The same mesh at the size the parts are drawn, for parts of size 1.
    const auto full_size = Shared(mesh_->length());
    std::memcpy(full_size->contents(), mesh_->contents(), mesh_->length());
    for (std::uint32_t i = 0; i < kTriangles * 3; ++i) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            static_cast<Vertex*>(full_size->contents())[i].position[axis] *= kScale;
        }
    }
    int frame = 0, shaders = 0, shadows = 0, sizeless = 0, number = 0, usual = 0;
    for (const auto& bytes : air::PackMetallibs()) {
        ++number;
        const std::shared_ptr<RenderPipeline> scene = PartPipelineOf(bytes);
        if (scene == nullptr) continue;
        ++shaders;
        for (const bool scaled : {true, false}) {
            const float size = scaled ? kScale : 1.0F;
            const int frames = frame == 0 ? 8 : 3;
            for (int i = 0; i < frames; ++i) {
                ++frame;
                const auto place = [&](std::uint32_t part) {
                    return part == kStill ? kPlaces - 1 : (static_cast<std::uint32_t>(frame) * 2 + part) % 8;
                };
                auto* const item = static_cast<Item*>(items->contents());
                // The end of the last threadgroup repeats a part.
                for (std::uint32_t item_index = 0; item_index < 64; ++item_index) {
                    const std::uint32_t part = std::min(item_index, i == 0 ? kStill : 1U);
                    item[item_index] = {place(part), {}, rows_of(part, frame), {size, size, size, 1}, {}};
                }
                // As the client may: past the buffer's start, and past the draw's first instance.
                for (std::uint32_t part = 0; part < kParts; ++part) {
                    static_cast<std::uint32_t*>(ids->contents())[1 + kFirst + part] = place(part);
                }
                auto buffer = NewBuffer();
                buffer->SetBuffer(air::Stage::kKernel, 0, places, 0);
                buffer->SetBuffer(air::Stage::kKernel, 1, items, 0);
                ASSERT_TRUE(buffer->Dispatch(upload, {1, 1, 1}, {64, 1, 1}));
                ASSERT_TRUE(buffer->BeginRenderPass(ScenePass(color, depth)));
                buffer->SetViewport({0, 0, kScreen, kScreen, 0, 1});
                for (std::uint32_t slot = 0; slot < kMeshSlot; ++slot) {
                    buffer->SetBuffer(air::Stage::kVertex, slot, zeros_, 0);
                }
                buffer->SetBuffer(air::Stage::kVertex, 0, globals_, 0);
                buffer->SetBuffer(air::Stage::kVertex, 9, places, 0);
                buffer->SetBuffer(air::Stage::kVertex, kMeshSlot, scaled ? mesh_ : full_size, 0);
                buffer->SetBuffer(air::Stage::kVertex, kOtherSlot, ids, 4);
                buffer->SetDepthStencil(std::shared_ptr<const DepthStencil>(nearest));
                buffer->SetRenderPipeline(scene);
                ASSERT_TRUE(
                    buffer->DrawIndexed(Primitive::kTriangle, kTriangles * 3, false, indices_, 0, kParts, 0, kFirst));
                buffer->EndRenderPass();
                ASSERT_TRUE(buffer->BeginRenderPass(ClearPass(drawable, {0, 0, 0, 1})));
                buffer->SetTexture(air::Stage::kFragment, 0, color);
                DrawCharacter(*buffer, screen);
                buffer->EndRenderPass();
                Run(*buffer);
            }
            const upscale::CharacterMotion* const motion = device_->upscaler().character_motion();
            ASSERT_NE(motion, nullptr) << "no part was followed";
            Submit([&](VkCommandBuffer commands) {
                CopyOut(commands, motion->image(), *depth, depth->submitted_layout(), kScreen);
                Move(commands, motion->image(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     depth->submitted_layout());
            });
            const auto* const moved = static_cast<const std::uint16_t*>(readback_->contents());
            const auto* const depths = reinterpret_cast<const float*>(moved + std::size_t{kScreen} * kScreen * 4);
            // Shadow map shaders write a fixed 0.5.
            if (*std::max_element(depths, depths + std::size_t{kScreen} * kScreen) > 0.03F) {
                shadows += scaled ? 1 : 0;
                continue;
            }
            const std::optional<Matrix> unproject = upscale::Inverse(camera.view_projection);
            ASSERT_TRUE(unproject);
            std::array<int, kParts> covered{}, followed{};
            float worst = 0.0F;
            for (std::uint32_t y = 0; y < kScreen; ++y) {
                for (std::uint32_t x = 0; x < kScreen; ++x) {
                    const std::size_t pixel = std::size_t{y} * kScreen + x;
                    if (depths[pixel] <= 0.0F) continue;
                    const float u = (static_cast<float>(x) + 0.5F) / kScreen,
                                v = (static_cast<float>(y) + 0.5F) / kScreen;
                    Point world = Times(*unproject, {u * 2 - 1, 1 - v * 2, depths[pixel], 1});
                    for (std::size_t i = 0; i < 4; ++i) world[i] /= i == 3 ? 1.0F : world[3];
                    world[3] = 1.0F;
                    const std::uint32_t part = world[1] > 2.0F ? kStill : world[0] > 0.5F ? 1 : 0;
                    ++covered[part];
                    if (Half(moved[pixel * 4 + 2]) <= 0.0F) continue;
                    ++followed[part];
                    const Matrix back = upscale::Multiply(
                        camera.view_projection,
                        upscale::Multiply(matrix_of(part, frame - 1), *upscale::Inverse(matrix_of(part, frame))));
                    const Point clip = Times(back, world);
                    const float dx = (clip[0] / clip[3] * 0.5F + 0.5F - u - Half(moved[pixel * 4])) * kScreen;
                    const float dy = (0.5F - clip[1] / clip[3] * 0.5F - v - Half(moved[pixel * 4 + 1])) * kScreen;
                    worst = std::max(worst, std::hypot(dx, dy));
                }
            }
            if (usual == 0) usual = covered[0];
            // Draws parts at size 1, whatever theirs is.
            if (scaled && covered[0] > usual * 4) {
                ++sizeless;
                continue;
            }
            EXPECT_GT(covered[kStill], 100);
            EXPECT_EQ(followed[kStill], 0) << "a part that stands still needs no motion, shader " << number;
            for (const std::uint32_t part : {0U, 1U}) {
                EXPECT_GT(covered[part], 100);
                EXPECT_EQ(followed[part], covered[part]) << "part " << part << ", shader " << number;
            }
            // The jitter shifts what a pixel holds by up to half of one.
            EXPECT_LT(worst, 0.1F) << "shader " << number;
        }
    }
    SetSceneCharacterMotion(false);
    std::printf("part shaders: %d, %d of them for shadow maps, %d for parts of size 1\n", shaders, shadows, sizeless);
    EXPECT_GT(shaders, shadows + sizeless);
}

TEST_F(CharacterMotionTest, DoesNothingWhenOff) {
    SetSceneUpscaling(true, upscale::UpscalerKind::kSgsr2);
    PlayFrames(kSize, false);
}

// A recorded session moved 100 of 14,000 parts a frame, drawn by 150 instanced draws.
TEST_F(CharacterMotionTest, CostOfMovedParts) {
    if (std::getenv("NIGHTCAP_ENCODE_BENCH") == nullptr) GTEST_SKIP() << "set NIGHTCAP_ENCODE_BENCH=1 to benchmark";
    constexpr std::uint32_t kPlaces = 14'000, kDraws = 150, kInstances = 32, kAround = 20, kTall = 20;
    constexpr std::uint32_t kIndices = kAround * kTall * 6;
    constexpr VkExtent2D kRender{2304, 912};
    constexpr std::size_t kItem = ComputePipeline::kPartUploadBytes;
    const auto items = Shared(PartUploads::kMost * kItem), ids = Shared(std::uint64_t{kDraws} * kInstances * 4);
    mesh_ = Shared((kAround + 1) * (kTall + 1) * sizeof(Vertex));
    for (std::uint32_t i = 0; i < (kAround + 1) * (kTall + 1); ++i) {
        const float turn = static_cast<float>(i % (kAround + 1)) * 6.2831853F / kAround;
        const float height = static_cast<float>(i / (kAround + 1)) * 3.1415927F / kTall;
        Vertex vertex;
        vertex.position = {std::cos(turn) * std::sin(height), std::cos(height), std::sin(turn) * std::sin(height), 1};
        std::memcpy(static_cast<Vertex*>(mesh_->contents()) + i, &vertex, sizeof vertex);
    }
    // A copy for each draw, as the client's meshes are.
    indices_ = Shared(std::uint64_t{kDraws} * kIndices * 2);
    auto* index = static_cast<std::uint16_t*>(indices_->contents());
    for (std::uint32_t quad = 0; quad < kDraws * kAround * kTall; ++quad) {
        const std::uint32_t in = quad % (kAround * kTall);
        const std::uint32_t a = in / kAround * (kAround + 1) + in % kAround, b = a + kAround + 1;
        for (const std::uint32_t corner : {a, b, a + 1, a + 1, b, b + 1}) *index++ = static_cast<std::uint16_t>(corner);
    }
    TextureDescriptor descriptor;
    descriptor.width = kRender.width;
    descriptor.height = kRender.height;
    descriptor.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
    descriptor.pixel_format = kRGBA8Unorm;
    const std::shared_ptr<Texture> color(std::move(*Texture::Create(device_, descriptor)));
    descriptor.pixel_format = kDepth32Float;
    const std::shared_ptr<Texture> depth(std::move(*Texture::Create(device_, descriptor)));
    upscale::Camera camera = CameraAt(0, 1, 0);
    camera.view_projection[0] *= static_cast<float>(kRender.height) / kRender.width;
    PartVertices vertices;
    vertices.position = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    vertices.slots = {kOtherSlot, 0, 4, VK_FORMAT_R32_UINT};
    StageBindings kernel, vertex;
    kernel.WriteBuffer(ComputePipeline::kPartUploadSlot) = {items, 0};
    vertex.WriteBuffer(kMeshSlot) = {mesh_, 0};
    const VkDevice device = device_->vulkan().device();
    VkQueryPoolCreateInfo queries{};
    queries.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queries.queryCount = 2;
    VkQueryPool pool = VK_NULL_HANDLE;
    ASSERT_EQ(vkCreateQueryPool(device, &queries, nullptr, &pool), VK_SUCCESS);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device_->vulkan().physical_device(), &properties);
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    using Clock = std::chrono::steady_clock;
    const auto micros = [](Clock::duration time) { return std::chrono::duration<double, std::micro>(time).count(); };
    const auto median = [](std::vector<double>& values) {
        std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2));
        return values[values.size() / 2];
    };
    for (const std::uint32_t moving : {0U, 100U, 1000U}) {
        PartUploads uploads;
        PartTracker tracker;
        std::vector<double> note, collect, follow, gpu;
        std::size_t picked = 0;
        for (int frame = 0; frame < 120; ++frame) {
            const auto place = [&](std::uint32_t part) {
                return part < moving ? kPlaces - 1 - (part + static_cast<std::uint32_t>(frame % 2) * moving) : part;
            };
            for (std::uint32_t part = 0; part < moving; ++part) {
                auto* const item = static_cast<std::byte*>(items->contents()) + part * kItem;
                const std::uint32_t slot = place(part);
                const float x = static_cast<float>(part % 40) - 20.0F + static_cast<float>(frame) * 0.02F;
                const std::array<Row, 3> rows{
                    {{1, 0, 0, x},
                     {0, 1, 0, static_cast<float>(part / 40 % 5) * 2.0F - 4.0F},
                     {0, 0, 1, -20.0F - static_cast<float>(part / 200) * 4.0F}}};
                const std::array<float, 4> scale{0.2F, 0.2F, 0.2F, 1};
                std::memcpy(item, &slot, sizeof slot);
                std::memcpy(item + 16, rows.data(), sizeof rows);
                std::memcpy(item + 64, scale.data(), sizeof scale);
            }
            for (std::uint32_t i = 0; i < kDraws * kInstances; ++i) {
                static_cast<std::uint32_t*>(ids->contents())[i % kDraws * kInstances + i / kDraws] = place(i);
            }
            auto buffer = NewBuffer();
            ASSERT_TRUE(buffer->BeginRenderPass(ScenePass(color, depth)));
            buffer->EndRenderPass();
            Run(*buffer);
            // The characters need this each frame too.
            const CharacterMotion::Rows rows = (*motion)->Begin(0);
            const Clock::time_point begin = Clock::now();
            uploads.Note(kernel, moving);
            const Clock::time_point noted = Clock::now();
            std::vector<PartDraw> parts;
            for (std::uint32_t i = 0; i < kDraws; ++i) {
                vertex.WriteBuffer(kOtherSlot) = {ids, std::uint64_t{i} * kInstances * 4};
                PartDraw draw;
                draw.indices = indices_;
                // Half of them draw one mesh, as plain blocks do.
                draw.indices_offset = i % 2 == 0 ? 0 : std::uint64_t{i} * kIndices * 2;
                draw.index_count = kIndices;
                draw.depth = depth.get();
                uploads.Collect(vertices, vertex, 0, kInstances, draw, parts);
            }
            const Clock::time_point collected = Clock::now();
            picked = tracker.Follow(parts, depth.get(), camera, camera, kRender, kAll).size();
            std::vector<upscale::CharacterMesh> meshes;
            tracker.AddMeshes(rows, meshes);
            const Clock::time_point followed = Clock::now();
            uploads.Clear();
            if (frame < 20) continue;
            note.push_back(micros(noted - begin));
            collect.push_back(micros(collected - noted));
            follow.push_back(micros(followed - collected));
            if (picked == 0) continue;
            Submit([&](VkCommandBuffer commands) {
                Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, depth->submitted_layout(),
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                vkCmdResetQueryPool(commands, pool, 0, 2);
                vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 0);
                upscale::SceneInputs inputs;
                inputs.depth = depth->view();
                inputs.depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                inputs.depth_samples = 1;
                inputs.depth_image = depth->image();
                inputs.depth_format = depth->format().format;
                inputs.render = kRender;
                EXPECT_TRUE(
                    (*motion)->Record(commands, meshes, camera.view_projection, camera.view_projection, inputs));
                vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 1);
                Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     depth->submitted_layout());
            });
            std::array<std::uint64_t, 2> ticks{};
            vkGetQueryPoolResults(device, pool, 0, 2, sizeof ticks, ticks.data(), 8,
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
            gpu.push_back(static_cast<double>(ticks[1] - ticks[0]) * properties.limits.timestampPeriod / 1000.0);
        }
        std::printf("%4u moved, %3zu followed: upload %.1f us, draws %.1f us, follow %.1f us CPU; %.1f us GPU\n",
                    moving, picked, median(note), median(collect), median(follow), gpu.empty() ? 0.0 : median(gpu));
    }
    vkDestroyQueryPool(device, pool, nullptr);
}

// The largest crowd a recorded session had: 288 draws, of 4,100 triangles here, at 2304x912.
// Runs only with NIGHTCAP_ENCODE_BENCH=1, and means something only in Release.
TEST_F(CharacterMotionTest, CostOfACrowd) {
    if (std::getenv("NIGHTCAP_ENCODE_BENCH") == nullptr) GTEST_SKIP() << "set NIGHTCAP_ENCODE_BENCH=1 to benchmark";
    constexpr std::uint32_t kDraws = 288, kAround = 50, kTall = 41, kVertices = (kAround + 1) * (kTall + 1);
    constexpr std::uint32_t kIndices = kAround * kTall * 6;
    constexpr VkExtent2D kRender{2304, 912};
    std::shared_ptr<RenderPipeline> scene;
    for (const auto& bytes : air::PackMetallibs()) {
        scene = PipelineOf(bytes);
        if (scene != nullptr && scene->character() && scene->character()->weighted) break;
    }
    if (scene == nullptr) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    // In video memory, where the client keeps its meshes.
    mesh_ =
        std::move(*Buffer::Create(device_, std::uint64_t{kDraws} * kVertices * sizeof(Vertex), StorageMode::kManaged));
    indices_ = std::move(*Buffer::Create(device_, std::uint64_t{kIndices} * 2, StorageMode::kManaged));
    pose_ = Shared(std::uint64_t{kDraws} * sizeof(Bones));
    for (std::uint32_t i = 0; i < kDraws * kVertices; ++i) {
        const std::uint32_t row = i % kVertices / (kAround + 1), turn = i % kVertices % (kAround + 1);
        const float angle = static_cast<float>(turn) * 6.2831853F / kAround;
        const float height = static_cast<float>(row) / kTall;
        const float radius = 0.2F + std::sin(height * 3.14159F);
        Vertex vertex;
        vertex.position = {std::cos(angle) * radius, height * 5.0F - 2.5F, std::sin(angle) * radius, 1};
        for (std::uint32_t b = 0; b < 4; ++b) vertex.bones[b] = static_cast<std::uint8_t>((row + b) % 72);
        vertex.weights = kWeights;
        std::memcpy(static_cast<Vertex*>(mesh_->contents()) + i, &vertex, sizeof vertex);
    }
    auto* index = static_cast<std::uint16_t*>(indices_->contents());
    for (std::uint32_t quad = 0; quad < kAround * kTall; ++quad) {
        const std::uint32_t a = quad / kAround * (kAround + 1) + quad % kAround, b = a + kAround + 1;
        for (const std::uint32_t corner : {a, b, a + 1, a + 1, b, b + 1}) *index++ = static_cast<std::uint16_t>(corner);
    }
    const auto image = [&](std::uint64_t format) {
        TextureDescriptor descriptor;
        descriptor.pixel_format = format;
        descriptor.width = kRender.width;
        descriptor.height = kRender.height;
        descriptor.usage = kTextureUsageShaderRead | kTextureUsageRenderTarget;
        return std::shared_ptr<Texture>(std::move(*Texture::Create(device_, descriptor)));
    };
    const std::shared_ptr<Texture> color = image(kRGBA8Unorm), depth = image(kDepth32Float);
    upscale::Camera camera = CameraAt(0, 1, 0);
    camera.view_projection[0] *= static_cast<float>(kRender.height) / kRender.width;
    SetCamera(camera);
    auto nearest = std::make_shared<DepthStencil>();
    nearest->depth_compare = 6;
    nearest->depth_write = true;
    std::vector<CharacterDraw> draws;
    for (std::uint32_t i = 0; i < kDraws; ++i) {
        CharacterDraw draw = Drawn(*scene->character(), depth.get());
        draw.bones.offset = i * sizeof(Bones);
        draw.index_count = kIndices;
        draw.base_vertex = static_cast<std::int32_t>(i * kVertices);
        draws.push_back(std::move(draw));
    }
    // Four draws a character, in rows away from the camera; the first `moving` draws walk.
    const auto pose_all = [&](int frame, std::uint32_t moving) {
        for (std::uint32_t i = 0; i < kDraws; ++i) {
            const std::uint32_t who = i / 4;
            const float t = i < moving ? static_cast<float>(frame) * 0.02F : 0.0F;
            Bones pose = PoseAt(0.0F);
            for (std::uint32_t bone = 0; bone < 72; ++bone) {
                pose[bone * 3][3] += (static_cast<float>(who % 7) - 3.0F) * 5.0F + t;
                pose[bone * 3 + 2][3] -= 8.0F + static_cast<float>(who / 7) * 9.0F;
            }
            std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
        }
    };
    const VkDevice device = device_->vulkan().device();
    VkQueryPoolCreateInfo queries{};
    queries.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queries.queryCount = 2;
    VkQueryPool pool = VK_NULL_HANDLE;
    ASSERT_EQ(vkCreateQueryPool(device, &queries, nullptr, &pool), VK_SUCCESS);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device_->vulkan().physical_device(), &properties);
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    using Clock = std::chrono::steady_clock;
    const auto micros = [](Clock::duration time) { return std::chrono::duration<double, std::micro>(time).count(); };
    const auto median = [](std::vector<double>& values) {
        std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2));
        return values[values.size() / 2];
    };
    const auto drawn = Shared(std::uint64_t{kRender.width} * kRender.height * 8);
    std::vector<std::byte> untested(drawn->length());
    for (const auto& [moving, tested] :
         {std::pair{0U, false}, {48U, false}, {48U, true}, {144U, false}, {144U, true}, {288U, false}, {288U, true}}) {
        CharacterTracker tracker;
        std::vector<double> note, follow, record, gpu;
        std::size_t picked = 0;
        for (int frame = 0; frame < 120; ++frame) {
            pose_all(frame, moving);
            auto buffer = NewBuffer();
            ASSERT_TRUE(buffer->BeginRenderPass(ScenePass(color, depth)));
            for (std::uint32_t slot = 0; slot < kMeshSlot; ++slot) {
                buffer->SetBuffer(air::Stage::kVertex, slot, zeros_, 0);
            }
            buffer->SetBuffer(air::Stage::kVertex, 0, globals_, 0);
            buffer->SetBuffer(air::Stage::kVertex, kMeshSlot, mesh_, 0);
            buffer->SetDepthStencil(std::shared_ptr<const DepthStencil>(nearest));
            buffer->SetRenderPipeline(scene);
            for (const CharacterDraw& draw : draws) {
                buffer->SetBuffer(air::Stage::kVertex, CharacterVertices::kBonesSlot, pose_, draw.bones.offset);
                ASSERT_TRUE(
                    buffer->DrawIndexed(Primitive::kTriangle, kIndices, false, indices_, 0, 1, draw.base_vertex, 0));
            }
            buffer->EndRenderPass();
            Run(*buffer);

            StageBindings bound;
            bound.WriteBuffer(CharacterVertices::kBonesSlot) = {pose_, 0};
            bound.WriteBuffer(kMeshSlot) = {mesh_, 0};
            const Clock::time_point begin = Clock::now();
            std::vector<CharacterDraw> noted;
            noted.reserve(256);
            for (std::uint32_t i = 0; i < kDraws; ++i)
                noted.push_back(*NoteCharacter(*scene->character(), scene->vertex_buffers(), bound));
            const Clock::time_point start = Clock::now();
            picked = tracker.Follow(draws, depth.get(), camera, camera, kRender, **motion, kAllPoses, kAll).size();
            const Clock::time_point chosen = Clock::now();
            double recorded = 0.0;
            if (picked != 0) {
                Submit([&](VkCommandBuffer commands) {
                    Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, depth->submitted_layout(),
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    vkCmdResetQueryPool(commands, pool, 0, 2);
                    vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 0);
                    upscale::SceneInputs inputs;
                    inputs.depth = depth->view();
                    inputs.depth_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    inputs.depth_samples = 1;
                    inputs.render = kRender;
                    if (tested) {
                        inputs.depth_image = depth->image();
                        inputs.depth_format = depth->format().format;
                    }
                    const Clock::time_point before = Clock::now();
                    EXPECT_TRUE((*motion)->Record(commands, tracker.Meshes(), camera.view_projection,
                                                  camera.view_projection, inputs, true));
                    recorded = micros(Clock::now() - before);
                    vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 1);
                    Move(commands, depth->image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         depth->submitted_layout());
                });
                std::array<std::uint64_t, 2> ticks{};
                vkGetQueryPoolResults(device, pool, 0, 2, sizeof ticks, ticks.data(), 8, VK_QUERY_RESULT_64_BIT);
                gpu.push_back(static_cast<double>(ticks[1] - ticks[0]) * properties.limits.timestampPeriod / 1000.0);
            }
            tracker.Advance();
            if (frame < 20) continue;
            note.push_back(micros(start - begin));
            follow.push_back(micros(chosen - start));
            record.push_back(recorded);
        }
        if (picked != 0) {
            Submit([&](VkCommandBuffer commands) {
                Move(commands, (*motion)->image(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {kRender.width, kRender.height, 1};
                vkCmdCopyImageToBuffer(commands, (*motion)->image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                       drawn->handle(), 1, &copy);
            });
            if (tested) {
                EXPECT_EQ(std::memcmp(untested.data(), drawn->contents(), untested.size()), 0)
                    << "the depth test changed the motion of " << moving;
            } else {
                std::memcpy(untested.data(), drawn->contents(), untested.size());
            }
        }
        std::printf(
            "%3u of %u draws moving, %3zu followed%s: CPU note %5.1f, pick %5.1f, record %5.1f us; GPU %5.1f us; "
            "budget %u triangles\n",
            moving, kDraws, picked, tested ? ", depth tested" : "", median(note), median(follow), median(record),
            gpu.empty() ? 0.0 : median(gpu), (*motion)->triangles());
    }
    vkDestroyQueryPool(device, pool, nullptr);
}

TEST_F(CharacterMotionTest, PicksOnlyCharactersWorthDrawing) {
    CharacterVertices kind;
    kind.streams[0] = kind.streams[1] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    const Texture* const depth = nullptr;
    const VkExtent2D render{2304, 912};
    const std::array draws{Drawn(kind, depth)};
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    CharacterTracker tracker;
    const auto picked = [&](float time, float distance, const Texture* scene = nullptr) {
        const Bones pose = PoseAt(time);
        std::memcpy(pose_->contents(), pose.data(), sizeof pose);
        const upscale::Camera camera = CameraAt(0, 0, distance);
        const std::size_t count =
            tracker.Follow(draws, scene, camera, camera, render, **motion, kAllPoses, kAll).size();
        tracker.Advance();
        return count;
    };
    EXPECT_EQ(picked(0.0F, 12), 0U) << "new";
    EXPECT_EQ(picked(0.0F, 12), 0U) << "still";
    EXPECT_EQ(picked(1.0F, 12), 1U) << "moved";
    EXPECT_EQ(picked(1.0001F, 12), 0U) << "moved less than shows";
    EXPECT_EQ(picked(30.0F, 12), 0U) << "respawned";
    EXPECT_EQ(picked(29.0F, 140), 1U) << "across the map, under 30 pixels tall";
    EXPECT_EQ(picked(28.0F, 500), 0U) << "too far to see";
    EXPECT_EQ(picked(27.0F, 12), 0U) << "was not followed while far";
    EXPECT_EQ(picked(26.0F, -20), 0U) << "behind the camera";
    EXPECT_EQ(picked(25.0F, 12), 0U);
    // Only the last bone moves: a wave of the hand.
    const Bones pose = PoseAt(25.0F);
    std::memcpy(pose_->contents(), pose.data(), sizeof pose);
    static_cast<float*>(pose_->contents())[71 * 12 + 3] += 0.05F;
    const upscale::Camera camera = CameraAt(0, 0, 12);
    EXPECT_EQ(tracker.Follow(draws, depth, camera, camera, render, **motion, kAllPoses, kAll).size(), 1U);
}

// Characters can share the buffer of positions and differ in another alone.
TEST_F(CharacterMotionTest, FollowsCharactersThatShareABuffer) {
    constexpr std::uint32_t kDraws = 4;
    CharacterVertices kind;
    kind.streams[0] = kind.streams[1] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    pose_ = Shared(std::uint64_t{kDraws} * sizeof(Bones));
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    const upscale::Camera camera = CameraAt(0, 0, 14);
    CharacterTracker tracker;
    // All on one spot, where the poses alone cannot tell them apart.
    const auto followed = [&](int frame) {
        std::vector<CharacterDraw> draws;
        for (std::uint32_t i = 0; i < kDraws; ++i) {
            Bones pose = PoseAt(0.1F * static_cast<float>(frame));
            pose[71 * 3][3] += 0.001F * static_cast<float>(i);
            std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
            draws.push_back(Drawn(kind, nullptr, i * 256));
            draws.back().bones.offset = i * sizeof(Bones);
        }
        const std::size_t count =
            tracker.Follow(draws, nullptr, camera, camera, {2304, 912}, **motion, kAllPoses, kAll).size();
        tracker.Advance();
        return count;
    };
    EXPECT_EQ(followed(0), 0U) << "new";
    EXPECT_EQ(followed(1), kDraws);
}

TEST_F(CharacterMotionTest, FollowsYouThenTheLargestNearYouOrTheCamera) {
    struct Someone {
        float x, z;
        std::uint32_t triangles;
    };
    CharacterVertices kind;
    kind.table = true;
    kind.streams[0] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    kind.streams[1] = {kMeshSlot, offsetof(Vertex, part), sizeof(Vertex), VK_FORMAT_R8G8B8A8_UINT};
    // Who is followed, in order, when there is time for `triangles`.
    const auto followed = [&](const std::vector<Someone>& crowd, bool relative, std::uint32_t triangles) {
        pose_ = Shared(crowd.size() * sizeof(Bones));
        auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
        EXPECT_TRUE(motion);
        upscale::Camera camera = CameraAt(0, 0, 60);
        if (relative) camera.view_projection = CameraAt(0, 0, 0).view_projection;
        CharacterTracker tracker;
        std::vector<std::size_t> out;
        for (int frame = 0; frame < 2; ++frame) {
            std::vector<CharacterDraw> draws;
            for (std::size_t i = 0; i < crowd.size(); ++i) {
                Bones pose = PoseAt(0.1F * static_cast<float>(frame));
                for (std::uint32_t bone = 0; bone < 72; ++bone) {
                    pose[bone * 3][3] += crowd[i].x;
                    pose[bone * 3 + 2][3] += crowd[i].z - (relative ? 60.0F : 0.0F);
                }
                std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
                draws.push_back(Drawn(kind, nullptr, i * 256));
                draws.back().bones.offset = i * sizeof(Bones);
                draws.back().index_count = crowd[i].triangles * 3;
            }
            out.clear();
            for (const CharacterTracker::Chosen& chosen :
                 tracker.Follow(draws, nullptr, camera, camera, {2304, 912}, **motion, kAllPoses, triangles)) {
                out.push_back(static_cast<std::size_t>(chosen.draw - draws.data()));
            }
            tracker.Advance();
        }
        return out;
    };
    using Order = std::vector<std::size_t>;
    for (const bool relative : {false, true}) {
        SCOPED_TRACE(relative ? "positions relative to the camera" : "world positions");
        // Zoomed out, others stand between the camera and you.
        EXPECT_EQ(followed({{12, 30, 16}, {-12, 30, 16}, {0, 0, 16}}, relative, 1), Order{2});
        // Nobody is you for standing at the world's origin.
        EXPECT_EQ(followed({{2, 0, 16}, {0, -20, 16}}, relative, 1), Order{1});
        // Beside you, before one nearer the camera but far from both.
        EXPECT_EQ(followed({{20, 25, 16}, {-8, 0, 16}, {0, 0, 16}}, relative, 17), (Order{2, 1}));
        // Up close to the camera, before one a little nearer to you.
        EXPECT_EQ(followed({{-20, 0, 16}, {4.5F, 52, 16}, {0, 0, 16}}, relative, 17), (Order{2, 1}));
        // As near as each other: a body before an earring.
        EXPECT_EQ(followed({{-12, 0, 1}, {12, 0, 16}, {0, 0, 16}}, relative, 17), (Order{2, 1}));
    }
}

TEST_F(CharacterMotionTest, FollowsACrowdUpToItsLimits) {
    constexpr std::uint32_t kDraws = 300, kEach = 4000;
    CharacterVertices kind;
    kind.table = true;
    kind.streams[0] = kind.streams[1] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    pose_ = Shared(std::uint64_t{kDraws} * sizeof(Bones));
    const auto tables = Shared(std::uint64_t{kDraws} * CharacterVertices::kTableBytes);
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    const upscale::Camera camera = CameraAt(0, 0, 14);
    CharacterTracker tracker;
    const auto followed = [&](int frame, std::uint32_t triangles) {
        std::vector<CharacterDraw> draws;
        for (std::uint32_t i = 0; i < kDraws; ++i) {
            const Bones pose = PoseAt(0.1F * static_cast<float>(frame));
            std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
            draws.push_back(Drawn(kind, nullptr, i * 256));
            draws.back().bones.offset = i * sizeof(Bones);
            draws.back().table = {tables, i * CharacterVertices::kTableBytes};
            draws.back().index_count = kEach * 3;
        }
        const std::size_t count =
            tracker.Follow(draws, nullptr, camera, camera, {2304, 912}, **motion, kAllPoses, triangles).size();
        EXPECT_EQ(tracker.Meshes().size(), count);
        tracker.Advance();
        return count;
    };
    EXPECT_EQ(followed(0, kAll), 0U) << "new";
    EXPECT_EQ(followed(1, kAll), 200U);
    EXPECT_TRUE(tracker.short_of_poses());
    EXPECT_FALSE(tracker.short_of_triangles());
    EXPECT_EQ(followed(2, 10 * kEach), 10U);
    EXPECT_TRUE(tracker.short_of_triangles());
}

// Nothing but a guess tells apart characters that share every buffer.
TEST_F(CharacterMotionTest, SkipsClonesInDifferentPoses) {
    CharacterVertices kind;
    kind.streams[0] = kind.streams[1] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    pose_ = Shared(2 * sizeof(Bones));
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    const upscale::Camera camera = CameraAt(0, 0, 14);
    CharacterTracker tracker;
    const auto followed = [&](int frame, float apart) {
        std::vector<CharacterDraw> draws;
        for (std::uint32_t i = 0; i < 2; ++i) {
            const Bones pose = PoseAt(0.1F * static_cast<float>(frame) + apart * static_cast<float>(i));
            std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
            draws.push_back(Drawn(kind, nullptr));
            draws.back().bones.offset = i * sizeof(Bones);
        }
        const std::size_t count =
            tracker.Follow(draws, nullptr, camera, camera, {2304, 912}, **motion, kAllPoses, kAll).size();
        tracker.Advance();
        return count;
    };
    EXPECT_EQ(followed(0, 1.0F), 0U) << "new";
    EXPECT_EQ(followed(1, 1.0F), 0U);
    tracker.Forget();
    // One character drawn twice in one pose is followed once.
    EXPECT_EQ(followed(0, 0.0F), 0U) << "new";
    EXPECT_EQ(followed(1, 0.0F), 1U);
}

// A clone the limit left out last frame has no motion yet, and the other's isn't its own.
TEST_F(CharacterMotionTest, KeepsClonesPastTheLimitApart) {
    CharacterVertices kind;
    kind.streams[0] = kind.streams[1] = {kMeshSlot, 0, sizeof(Vertex), VK_FORMAT_R32G32B32A32_SFLOAT};
    pose_ = Shared(3 * sizeof(Bones));
    auto motion = CharacterMotion::Create(device_->vulkan(), device_->queue_lock());
    ASSERT_TRUE(motion) << motion.error().message;
    const upscale::Camera camera = CameraAt(0, 0, 60);
    CharacterTracker tracker;
    // You, then two clones, with time for two poses.
    const auto followed = [&](const std::array<float, 3>& across) {
        std::vector<CharacterDraw> draws;
        for (std::uint32_t i = 0; i < 3; ++i) {
            Bones pose = PoseAt(0.0F);
            for (std::uint32_t bone = 0; bone < 72; ++bone) pose[bone * 3][3] += across[i];
            std::memcpy(static_cast<std::byte*>(pose_->contents()) + i * sizeof(Bones), pose.data(), sizeof pose);
            draws.push_back(Drawn(kind, nullptr, i == 0 ? 0 : 256));
            draws.back().bones.offset = i * sizeof(Bones);
        }
        const std::size_t count = tracker.Follow(draws, nullptr, camera, camera, {2304, 912}, **motion, 2, kAll).size();
        tracker.Advance();
        return count;
    };
    EXPECT_EQ(followed({0.0F, 10.0F, 11.5F}), 0U) << "new";
    EXPECT_EQ(followed({0.1F, 11.6F, 11.4F}), 1U) << "the clones changed places";
    EXPECT_EQ(followed({0.2F, 11.7F, 11.3F}), 2U);
}

}  // namespace
}  // namespace nightcap::metal
