// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "metal/bloom_scale.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "../air/shader_pack.h"
#include "device_fixture.h"
#include "nightcap/air/metallib.h"
#include "nightcap/metal/bloom.h"
#include "nightcap/metal/shader.h"

namespace nightcap::metal {
namespace {

template <class T>
void Put(std::vector<std::byte>& out, std::size_t at, T value) {
    if (out.size() < at + sizeof value) out.resize(at + sizeof value);
    std::memcpy(out.data() + at, &value, sizeof value);
}

// A pack laid out like the client's: header, names, a table Nightcap skips,
// the variant entries, then each variant's header and metallib.
std::vector<std::byte> MakePack(const std::vector<std::string>& names, const std::vector<std::uint16_t>& variants) {
    std::vector<std::byte> pack(0x54);
    std::memcpy(pack.data(), "RBXS", 4);
    Put<std::uint16_t>(pack, 12, static_cast<std::uint16_t>(names.size()));
    Put<std::uint16_t>(pack, 14, static_cast<std::uint16_t>(variants.size()));
    for (const std::string& name : names) {
        const std::size_t at = pack.size();
        pack.resize(at + 68);
        std::memcpy(pack.data() + at, name.data(), name.size());
    }
    pack.resize(pack.size() + 40, std::byte{0x5a});
    const std::size_t table = pack.size();
    std::size_t data = table + variants.size() * 64;
    pack.resize(data);
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const std::size_t size = 12 + 0x20;
        Put<std::uint32_t>(pack, table + i * 64 + 16, static_cast<std::uint32_t>(data));
        Put<std::uint32_t>(pack, table + i * 64 + 20, static_cast<std::uint32_t>(size));
        Put<std::uint16_t>(pack, table + i * 64 + 30, variants[i]);
        pack.resize(data + size);
        std::memcpy(pack.data() + data + 12, "MTLB", 4);
        Put<std::uint64_t>(pack, data + 12 + 0x10, 0x20);
        Put<std::uint32_t>(pack, data + 12 + 0x18, static_cast<std::uint32_t>(i));
        data += size;
    }
    return pack;
}

std::uint32_t Marker(const PackShader& shader) {
    std::uint32_t marker = 0;
    std::memcpy(&marker, shader.metallib.data() + 0x18, sizeof marker);
    return marker;
}

TEST(ReadShaderPackTest, FindsEveryVariantOfTheNamedShaders) {
    const std::vector<std::byte> pack = MakePack({"UIFS", "DownSampleGjoelFS", "BlurFS"}, {0, 1, 2, 1});
    constexpr std::string_view kWanted[] = {"DownSampleGjoelFS"};
    const Result<std::vector<PackShader>> shaders = ReadShaderPack(pack, kWanted);
    ASSERT_TRUE(shaders) << shaders.error().message;
    ASSERT_EQ(shaders->size(), 2U);
    EXPECT_EQ((*shaders)[0].name, "DownSampleGjoelFS");
    EXPECT_EQ(Marker((*shaders)[0]), 1U);
    EXPECT_EQ(Marker((*shaders)[1]), 3U);
    EXPECT_EQ(std::memcmp((*shaders)[1].metallib.data(), "MTLB", 4), 0);
    EXPECT_EQ((*shaders)[1].metallib.size(), 0x20U);
}

TEST(ReadShaderPackTest, RefusesWhatIsNotAPack) {
    std::vector<std::byte> pack = MakePack({"DownSampleGjoelFS"}, {0});
    constexpr std::string_view kWanted[] = {"DownSampleGjoelFS"};
    pack[0] = std::byte{'X'};
    EXPECT_FALSE(ReadShaderPack(pack, kWanted));
    EXPECT_FALSE(ReadShaderPack(std::span<const std::byte>(pack).first(16), kWanted));
}

TEST(ReadShaderPackTest, RefusesAVariantPastTheEnd) {
    std::vector<std::byte> pack = MakePack({"DownSampleGjoelFS"}, {0});
    constexpr std::string_view kWanted[] = {"DownSampleGjoelFS"};
    pack.resize(pack.size() - 8);
    EXPECT_FALSE(ReadShaderPack(pack, kWanted));
}

TEST(ScaleOnceTest, ScalesWhatTheClientWroteOnce) {
    BloomMemo memo;
    std::array<std::byte, 4> params{};
    const auto write = [&](float value) { std::memcpy(params.data(), &value, sizeof value); };
    write(2.0F);
    EXPECT_FLOAT_EQ(ScaleOnce(memo, params.data(), 0.25F), 0.5F);
    // A second draw with the same, unchanged Params.
    EXPECT_FLOAT_EQ(ScaleOnce(memo, params.data(), 0.25F), 0.5F);
    // The next frame's Params, written again in the same place.
    write(2.0F);
    EXPECT_FLOAT_EQ(ScaleOnce(memo, params.data(), 0.25F), 0.5F);
    write(4.0F);
    EXPECT_FLOAT_EQ(ScaleOnce(memo, params.data(), 0.25F), 1.0F);
}

TEST(RaiseThresholdTest, RaisesALowThresholdAndKeepsAHigherOne) {
    float threshold = 0.2F;
    auto* const at = reinterpret_cast<std::byte*>(&threshold);
    EXPECT_FLOAT_EQ(RaiseThreshold(at, 1.5F), 1.5F);
    EXPECT_FLOAT_EQ(RaiseThreshold(at, 1.5F), 1.5F);
    EXPECT_FLOAT_EQ(threshold, 1.5F);
    threshold = 2.0F;
    EXPECT_FLOAT_EQ(RaiseThreshold(at, 1.5F), 2.0F);
    EXPECT_FLOAT_EQ(threshold, 2.0F);
}

TEST(ScaleOnceTest, KeepsTrackOfSeveralPlaces) {
    BloomMemo memo;
    std::array<float, 8> params{};
    params.fill(1.0F);
    auto* const bytes = reinterpret_cast<std::byte*>(params.data());
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t i = 0; i < params.size(); ++i) ScaleOnce(memo, bytes + i * sizeof(float), 0.5F);
    }
    for (const float value : params) EXPECT_FLOAT_EQ(value, 0.5F);
}

// More places than the memo holds: what it wrote is still never scaled again.
TEST(ScaleOnceTest, NeverScalesItsOwnValueAgainPastTheMemo) {
    BloomMemo memo;
    std::array<float, 12> params{};
    params.fill(1.0F);
    auto* const bytes = reinterpret_cast<std::byte*>(params.data());
    for (int pass = 0; pass < 3; ++pass) {
        for (std::size_t i = 0; i < params.size(); ++i) ScaleOnce(memo, bytes + i * sizeof(float), 0.5F);
    }
    for (const float value : params) EXPECT_FLOAT_EQ(value, 0.5F);
}

TEST(ReadShaderPackTest, FindsTheClientsBloomShaders) {
    if (air::ShaderPack().empty()) GTEST_SKIP() << "set NIGHTCAP_SHADER_PACK to the client's shaders_metal_osx.pack";
    constexpr std::string_view kBloom[] = {
        "DownSampleGjoelFS", "DownSampleGjoelLinearFS", "DownSampleGlowTemporal8x8FS",
        "DownSampleGlowTemporalLinear8x8FS"};
    const Result<std::vector<PackShader>> shaders = ReadShaderPack(air::ShaderPack(), kBloom);
    ASSERT_TRUE(shaders) << shaders.error().message;
    ASSERT_FALSE(shaders->empty());
    for (const PackShader& shader : *shaders) {
        const auto functions = air::ReadMetallib(shader.metallib);
        ASSERT_TRUE(functions) << shader.name << ": " << functions.error().message;
        ASSERT_EQ(functions->size(), 1U);
        EXPECT_EQ((*functions)[0].stage, air::Stage::kFragment) << shader.name;
    }
}

#ifdef NIGHTCAP_SHADER_PACK
std::shared_ptr<Function> FirstVariant(const std::shared_ptr<Device>& device, std::string_view name) {
    const std::string_view names[] = {name};
    const Result<std::vector<PackShader>> shaders = ReadShaderPack(air::ShaderPack(), names);
    if (!shaders || shaders->empty()) return nullptr;
    const auto library = Library::Create(device, shaders->front().metallib);
    return library && !(*library)->functions().empty() ? (*library)->functions().front() : nullptr;
}

TEST_F(MetalDeviceTest, ScalesOnlyTheClientsBloomShaders) {
    SetBloom(50, 0, NIGHTCAP_SHADER_PACK);
    const std::shared_ptr<Function> bloom = FirstVariant(device_, "DownSampleGjoelLinearFS");
    const std::shared_ptr<Function> other = FirstVariant(device_, "ImageProcessFS");
    ASSERT_NE(bloom, nullptr);
    ASSERT_NE(other, nullptr);
    const auto bloom_code = bloom->Compile();
    const auto other_code = other->Compile();
    ASSERT_TRUE(bloom_code && other_code);
    EXPECT_EQ(BloomParamsSlot(*bloom, (*bloom_code)->entry), 1U);
    EXPECT_EQ(BloomParamsSlot(*other, (*other_code)->entry), std::nullopt);
}
#endif

}
}
