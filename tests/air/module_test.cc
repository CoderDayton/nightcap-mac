// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "module.h"

#include <gtest/gtest.h>

#include <map>

#include "shader_pack.h"

namespace nightcap::air {
namespace {

TEST(AirModule, RejectsWhatIsNotBitcode) {
    const std::byte junk[] = {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}};
    const auto module = Module::Parse(junk);
    ASSERT_FALSE(module);
    EXPECT_NE(module.error().message.find("not readable"), std::string::npos) << module.error().message;
    EXPECT_FALSE(Module::Parse({}));
}

class AirPack : public ::testing::Test {
protected:
    void SetUp() override {
        libraries_ = PackMetallibs();
        if (libraries_.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    }
    std::vector<std::span<const std::byte>> libraries_;
};

TEST_F(AirPack, EveryShaderDescribesItsEntryPoint) {
    std::map<Stage, int> stages;
    std::map<Argument::Kind, int> arguments;
    std::map<Output::Kind, int> outputs;
    for (std::size_t i = 0; i < libraries_.size(); ++i) {
        const auto functions = ReadMetallib(libraries_[i]);
        ASSERT_TRUE(functions) << i;
        const LibraryFunction& function = functions->front();
        const auto module = Module::Parse(function.bitcode);
        ASSERT_TRUE(module) << i << ": " << module.error().message;
        const auto entry = module->FindEntry(function.name);
        ASSERT_TRUE(entry) << i << ": " << entry.error().message;
        EXPECT_EQ(entry->reflection.stage, function.stage) << i;
        EXPECT_FALSE(module->FindEntry("nightcap_absent")) << i;
        ++stages[entry->reflection.stage];
        for (const Argument& argument : entry->reflection.arguments) ++arguments[argument.kind];
        for (const Output& output : entry->reflection.outputs) ++outputs[output.kind];
    }
    // Counted from llvm-dis over the 2fc79d515be6449d client's pack.
    if (libraries_.size() != 2283) return;
    EXPECT_EQ(stages[Stage::kVertex], 701);
    EXPECT_EQ(stages[Stage::kFragment], 1542);
    EXPECT_EQ(stages[Stage::kKernel], 40);
    EXPECT_EQ(arguments[Argument::Kind::kSampler], 11498);
    EXPECT_EQ(arguments[Argument::Kind::kBuffer], 7544);
    EXPECT_EQ(arguments[Argument::Kind::kVertexInput], 3600);
    EXPECT_EQ(arguments[Argument::Kind::kFragmentInput], 10011);
    EXPECT_EQ(arguments[Argument::Kind::kFrontFacing], 378);
    EXPECT_EQ(arguments[Argument::Kind::kInstanceId], 133);
    EXPECT_EQ(arguments[Argument::Kind::kThreadPositionInGrid], 38);
    EXPECT_EQ(outputs[Output::Kind::kPosition], 701);
    EXPECT_EQ(outputs[Output::Kind::kVarying], 4337);
    EXPECT_EQ(outputs[Output::Kind::kRenderTarget], 1562);
    EXPECT_EQ(outputs[Output::Kind::kDepth], 16);
    EXPECT_EQ(outputs[Output::Kind::kPointSize], 3);
}

TEST_F(AirPack, ArgumentsCarryTheirSlotsAndTypes) {
    // In the 2fc79d515be6449d pack: two attributes, two buffers, the instance id.
    const auto functions = ReadMetallib(libraries_.at(1));
    ASSERT_TRUE(functions);
    const auto module = Module::Parse(functions->front().bitcode);
    ASSERT_TRUE(module);
    const auto entry = module->FindEntry(functions->front().name);
    ASSERT_TRUE(entry) << entry.error().message;
    const EntryPoint& point = entry->reflection;
    if (point.stage != Stage::kVertex || point.arguments.size() != 5) GTEST_SKIP() << "a different pack";
    EXPECT_EQ(point.arguments[0].kind, Argument::Kind::kVertexInput);
    EXPECT_EQ(point.arguments[0].index, 0u);
    EXPECT_EQ(point.arguments[1].index, 1u);
    EXPECT_EQ(point.arguments[2].kind, Argument::Kind::kBuffer);
    EXPECT_GT(point.arguments[2].buffer_size, 0u);
    EXPECT_FALSE(point.arguments[2].type_name.empty());
    EXPECT_EQ(point.arguments[4].kind, Argument::Kind::kInstanceId);
    ASSERT_FALSE(point.outputs.empty());
    EXPECT_EQ(point.name, "main0");
}

}  // namespace
}  // namespace nightcap::air
