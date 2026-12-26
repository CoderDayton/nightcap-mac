// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/air/translate.h"

#include <gtest/gtest.h>
#include <spirv-tools/libspirv.h>

#include <map>
#include <string>

#include "shader_pack.h"

namespace nightcap::air {
namespace {

// Empty when `spirv` is valid SPIR-V for Vulkan 1.3; else the validator's
// first complaint.
std::string Validate(const std::vector<std::uint32_t>& spirv) {
    const spv_context context = spvContextCreate(SPV_ENV_VULKAN_1_3);
    spv_const_binary_t binary{spirv.data(), spirv.size()};
    spv_diagnostic diagnostic = nullptr;
    std::string problem;
    if (spvValidate(context, &binary, &diagnostic) != SPV_SUCCESS) {
        problem = diagnostic != nullptr && diagnostic->error != nullptr ? diagnostic->error : "invalid";
    }
    spvDiagnosticDestroy(diagnostic);
    spvContextDestroy(context);
    return problem;
}

TEST(AirTranslate, RejectsWhatItCannotRead) {
    const std::byte junk[] = {std::byte{9}, std::byte{9}, std::byte{9}, std::byte{9}};
    EXPECT_FALSE(Translate(junk, "main0"));
}

TEST(AirTranslate, EveryShaderOfTheClientsPackBecomesValidSpirv) {
    const auto libraries = PackMetallibs();
    if (libraries.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    std::map<std::string, std::pair<int, std::size_t>> problems;
    std::size_t words = 0;
    std::size_t uniform_blocks = 0;
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        const auto functions = ReadMetallib(libraries[i]);
        ASSERT_TRUE(functions) << i;
        const LibraryFunction& function = functions->front();
        EXPECT_FALSE(Translate(function.bitcode, "nightcap_absent")) << i;
        const auto shader = Translate(function.bitcode, function.name);
        std::string problem = shader ? Validate(shader->spirv) : shader.error().message;
        if (problem.empty()) {
            const auto uniform = Translate(function.bitcode, function.name, {.most_blocks = 8, .most_bytes = 65536});
            problem = uniform ? Validate(uniform->spirv) : uniform.error().message;
            if (!problem.empty()) problem.insert(0, "with uniform blocks: ");
            for (const Argument& argument : uniform ? uniform->entry.arguments : std::vector<Argument>{}) {
                uniform_blocks += argument.uniform ? 1 : 0;
                // Arrays, whose size is given as one element's.
                const bool array = argument.type_name == "boneBuffer" || argument.type_name == "InstanceGlob";
                EXPECT_FALSE(argument.uniform && array) << i;
            }
        }
        if (shader) {
            words += shader->spirv.size();
            EXPECT_EQ(shader->entry.stage, function.stage) << i;
        }
        if (problem.empty()) continue;
        // Ids differ from shader to shader; the kind of problem does not.
        for (char& c : problem) {
            if (c >= '0' && c <= '9') c = '#';
        }
        auto& [count, first] = problems[problem.substr(0, 200)];
        if (count++ == 0) first = i;
    }
    for (const auto& [problem, where] : problems) {
        ADD_FAILURE() << where.first << " shaders, first #" << where.second << ": " << problem;
    }
    EXPECT_GT(uniform_blocks, libraries.size());
    RecordProperty("spirv_words", static_cast<int>(words));
}

}
}
