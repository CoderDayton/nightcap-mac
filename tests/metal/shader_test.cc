// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/metal/shader.h"

#include <gtest/gtest.h>

#include "../air/shader_pack.h"
#include "device_fixture.h"

namespace nightcap::metal {
namespace {

using MetalShaderTest = MetalDeviceTest;

TEST_F(MetalShaderTest, RejectsWhatIsNotAMetallib) {
    const std::byte junk[] = {std::byte{1}, std::byte{2}};
    EXPECT_FALSE(Library::Create(device_, junk));
}

TEST_F(MetalShaderTest, LibrariesOfTheClientsPackCompileOnce) {
    const auto libraries = air::PackMetallibs();
    if (libraries.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    // Every eighth: the whole pack's translation is air_test's.
    for (std::size_t i = 0; i < libraries.size(); i += 8) {
        const auto library = Library::Create(device_, libraries[i]);
        ASSERT_TRUE(library) << i << ": " << library.error().message;
        ASSERT_EQ((*library)->functions().size(), 1u) << i;
        const std::shared_ptr<Function> function = (*library)->Find("main0");
        ASSERT_NE(function, nullptr) << i;
        EXPECT_EQ((*library)->Find("absent"), nullptr);
        const auto compiled = function->Compile();
        ASSERT_TRUE(compiled) << i << ": " << compiled.error().message;
        EXPECT_NE((*compiled)->module, VK_NULL_HANDLE);
        EXPECT_EQ((*compiled)->entry.stage, function->stage());
        const auto again = function->Compile();
        ASSERT_TRUE(again);
        EXPECT_EQ(*again, *compiled);
    }
}

TEST_F(MetalShaderTest, AFunctionThatCannotBeTranslatedKeepsFailing) {
    const auto libraries = air::PackMetallibs();
    if (libraries.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    // A readable container around bitcode that is not.
    std::vector<std::byte> broken(libraries[0].begin(), libraries[0].end());
    const auto intact = air::ReadMetallib(broken);
    ASSERT_TRUE(intact);
    const std::size_t bitcode = static_cast<std::size_t>(intact->front().bitcode.data() - broken.data());
    for (std::size_t i = 0; i < 64; ++i) broken[bitcode + i] = std::byte{0x5A};
    const auto library = Library::Create(device_, broken);
    ASSERT_TRUE(library) << library.error().message;
    const auto function = (*library)->Find("main0");
    ASSERT_NE(function, nullptr);
    EXPECT_FALSE(function->Compile());
    EXPECT_FALSE(function->Compile());
}

}
}
