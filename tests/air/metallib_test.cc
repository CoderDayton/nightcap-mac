// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/air/metallib.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "shader_pack.h"

namespace nightcap::air {
namespace {

void Put(std::vector<std::byte>& out, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::byte*>(data);
    out.insert(out.end(), bytes, bytes + size);
}
template <typename T>
void Put(std::vector<std::byte>& out, T value) {
    Put(out, &value, sizeof(value));
}
void Tag(std::vector<std::byte>& out, const char* name, std::string_view body) {
    Put(out, name, 4);
    Put<std::uint16_t>(out, static_cast<std::uint16_t>(body.size()));
    Put(out, body.data(), body.size());
}

struct Entry {
    std::string name;
    std::uint8_t type = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    bool with_type = true;
};

// A metallib holding `entries` over a bitcode section of `bitcode`.
std::vector<std::byte> Metallib(const std::vector<Entry>& entries, std::string_view bitcode) {
    std::vector<std::byte> list;
    Put<std::uint32_t>(list, static_cast<std::uint32_t>(entries.size()));
    for (const Entry& entry : entries) {
        std::vector<std::byte> tags;
        Tag(tags, "NAME", entry.name + '\0');
        if (entry.with_type) Tag(tags, "TYPE", std::string(1, static_cast<char>(entry.type)));
        std::string offsets(24, '\0');
        std::memcpy(offsets.data() + 16, &entry.offset, 8);
        Tag(tags, "OFFT", offsets);
        Tag(tags, "MDSZ", std::string(reinterpret_cast<const char*>(&entry.size), 8));
        Put(tags, "ENDT", 4);
        Put<std::uint32_t>(list, static_cast<std::uint32_t>(tags.size() + 4));
        Put(list, tags.data(), tags.size());
    }
    std::vector<std::byte> out;
    Put(out, "MTLB", 4);
    out.resize(0x58);
    const std::uint64_t pairs[] = {0x58, list.size() - 4, 0, 0, 0, 0, 0x58 + list.size(), bitcode.size()};
    std::memcpy(out.data() + 0x18, pairs, sizeof(pairs));
    Put(out, list.data(), list.size());
    Put(out, bitcode.data(), bitcode.size());
    const std::uint64_t size = out.size();
    std::memcpy(out.data() + 0x10, &size, 8);
    return out;
}

std::string_view Text(std::span<const std::byte> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

TEST(Metallib, ListsEachFunctionWithItsBitcode) {
    const auto data = Metallib({{"vs", 0, 0, 3}, {"fs", 1, 3, 4}, {"cs", 2, 7, 0}}, "aaabbbb");
    const auto functions = ReadMetallib(data);
    ASSERT_TRUE(functions) << functions.error().message;
    ASSERT_EQ(functions->size(), 3u);
    EXPECT_EQ((*functions)[0].name, "vs");
    EXPECT_EQ((*functions)[0].stage, Stage::kVertex);
    EXPECT_EQ(Text((*functions)[0].bitcode), "aaa");
    EXPECT_EQ((*functions)[1].name, "fs");
    EXPECT_EQ((*functions)[1].stage, Stage::kFragment);
    EXPECT_EQ(Text((*functions)[1].bitcode), "bbbb");
    EXPECT_EQ((*functions)[2].stage, Stage::kKernel);
    EXPECT_TRUE((*functions)[2].bitcode.empty());
}

TEST(Metallib, AnEmptyLibraryHasNoFunctions) {
    const auto functions = ReadMetallib(Metallib({}, ""));
    ASSERT_TRUE(functions) << functions.error().message;
    EXPECT_TRUE(functions->empty());
}

TEST(Metallib, RejectsWhatIsNotAMetallib) {
    EXPECT_FALSE(ReadMetallib({}));
    auto data = Metallib({{"vs", 0, 0, 3}}, "aaa");
    data[0] = std::byte{'X'};
    EXPECT_FALSE(ReadMetallib(data));
}

TEST(Metallib, RejectsDataThatPointsOutsideItself) {
    EXPECT_FALSE(ReadMetallib(Metallib({{"vs", 0, 1, 3}}, "aaa")));
    EXPECT_FALSE(ReadMetallib(Metallib({{"vs", 3, 0, 3}}, "aaa")));
    EXPECT_FALSE(ReadMetallib(Metallib({{"", 0, 0, 3}}, "aaa")));
    EXPECT_FALSE(ReadMetallib(Metallib({{"vs", 0, 0, 3, false}}, "aaa")));

    const auto whole = Metallib({{"vs", 0, 0, 3}}, "aaa");
    for (std::size_t size = 0; size < whole.size(); ++size) {
        EXPECT_FALSE(ReadMetallib(std::span(whole).first(size))) << size;
    }
    auto sections = whole;
    const std::uint64_t far = 1u << 20;
    std::memcpy(sections.data() + 0x48, &far, 8);
    EXPECT_FALSE(ReadMetallib(sections));
    auto count = whole;
    const std::uint32_t two = 2;
    std::memcpy(count.data() + 0x58, &two, 4);
    EXPECT_FALSE(ReadMetallib(count));
}

TEST(Metallib, ReadsEveryShaderOfTheClientsPack) {
    const auto libraries = PackMetallibs();
    if (libraries.empty()) GTEST_SKIP() << "configure with -DNIGHTCAP_SHADER_PACK=<shaders_metal_osx.pack>";
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        const auto functions = ReadMetallib(libraries[i]);
        ASSERT_TRUE(functions) << i << ": " << functions.error().message;
        ASSERT_EQ(functions->size(), 1u) << i;
        const std::uint32_t wrapper = 0x0B17C0DE;
        ASSERT_GE(functions->front().bitcode.size(), 4u) << i;
        EXPECT_EQ(std::memcmp(functions->front().bitcode.data(), &wrapper, 4), 0) << i;
    }
}

}  // namespace
}  // namespace nightcap::air
