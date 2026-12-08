// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "macho/fixture_file.h"
#include "nightcap/macho/image.h"

namespace nightcap::macho {
namespace {

using testing::read_fixture;
using testing::symbol_value;

TEST(MachOImage, ParsesExecutableHeaderAndLoadCommands) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("fixture");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;

    EXPECT_EQ(image->cpu_type, CpuType::kX86_64);
    EXPECT_EQ(image->file_type, FileType::kExecute);
    EXPECT_TRUE(image->has_flag(header_flag::kPie));
    EXPECT_TRUE(image->has_flag(header_flag::kTwoLevel));

    std::vector<std::string> names;
    for (const Segment& segment : image->segments) names.push_back(segment.name);
    EXPECT_EQ(names, (std::vector<std::string>{"__PAGEZERO", "__TEXT", "__DATA", "__LINKEDIT"}));
    EXPECT_EQ(image->preferred_base(), 0x100000000u);

    ASSERT_EQ(image->dylibs.size(), 1u);
    EXPECT_EQ(image->dylibs[0].path, "@rpath/libfixture.dylib");
    EXPECT_EQ(image->dylibs[0].kind, DylibKind::kLoad);
    EXPECT_EQ(image->rpaths, (std::vector<std::string>{"@executable_path", "@loader_path/../lib"}));
    EXPECT_EQ(image->dylinker, "/usr/lib/dyld");
    EXPECT_FALSE(image->install_name);

    ASSERT_TRUE(image->minimum_os);
    EXPECT_EQ(image->minimum_os->major(), 10u);
    EXPECT_EQ(image->minimum_os->minor(), 13u);
    EXPECT_TRUE(image->uuid);
    ASSERT_TRUE(image->dyld_info);
    EXPECT_FALSE(image->dyld_info->bind.empty());
    EXPECT_TRUE(image->chained_fixups.empty());
    ASSERT_TRUE(image->symbol_table);
    ASSERT_TRUE(image->dynamic_symbol_table);
}

TEST(MachOImage, EntryPointIsMain) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("fixture");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    const Result<std::vector<Symbol>> symbols = read_symbols(*image);
    ASSERT_TRUE(symbols) << symbols.error().message;

    ASSERT_TRUE(image->entry_point);
    const std::optional<std::uint64_t> main = symbol_value(*symbols, "_main");
    ASSERT_TRUE(main);
    EXPECT_EQ(image->entry_point->file_offset, *main - image->preferred_base());
}

TEST(MachOImage, FindsSectionsByName) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("fixture");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;

    const Section* text = image->find_section("__TEXT", "__text");
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->segment_name, "__TEXT");
    const Section* init = image->find_section("__DATA", "__mod_init_func");
    ASSERT_NE(init, nullptr);
    EXPECT_EQ(init->type(), section_type::kModInitFuncPointers);
    EXPECT_EQ(init->size, 8u);
    const Section* lazy = image->find_section("__DATA", "__la_symbol_ptr");
    ASSERT_NE(lazy, nullptr);
    EXPECT_EQ(lazy->type(), section_type::kLazySymbolPointers);
    EXPECT_EQ(image->find_section("__DATA", "__nope"), nullptr);
    EXPECT_EQ(image->find_segment("__NOPE"), nullptr);
}

TEST(MachOImage, ParsesDylibIdentity) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("libfixture.dylib");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;

    EXPECT_EQ(image->file_type, FileType::kDylib);
    EXPECT_EQ(image->install_name, "@rpath/libfixture.dylib");
    EXPECT_FALSE(image->entry_point);
    EXPECT_EQ(image->preferred_base(), 0u);
    EXPECT_TRUE(image->has_flag(header_flag::kHasTlvDescriptors));
    ASSERT_NE(image->find_section("__DATA", "__thread_vars"), nullptr);
}

TEST(MachOImage, ReadsSymbolTable) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("fixture");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    const Result<std::vector<Symbol>> symbols = read_symbols(*image);
    ASSERT_TRUE(symbols) << symbols.error().message;

    const auto find = [&](std::string_view name) {
        return std::find_if(symbols->begin(), symbols->end(), [&](const Symbol& s) { return s.name == name; });
    };
    const auto add = find("_fixture_add");
    ASSERT_NE(add, symbols->end());
    EXPECT_TRUE(add->is_undefined());
    EXPECT_TRUE(add->is_external());
    const auto local = find("_local_data");
    ASSERT_NE(local, symbols->end());
    EXPECT_FALSE(local->is_undefined());
    EXPECT_FALSE(local->is_external());
}

// Wraps `thin` in a big-endian universal header with a decoy arm64 slice
// first, the way the client's installer binary is shipped.
std::vector<std::byte> make_universal(const std::vector<std::byte>& thin) {
    std::vector<std::byte> out(0x4000 + thin.size());
    const auto put_be32 = [&](std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<std::byte>(v >> (24 - 8 * i));
    };
    put_be32(0, kFatMagic);
    put_be32(4, 2);
    put_be32(8, static_cast<std::uint32_t>(CpuType::kArm64));
    put_be32(12, 0);
    put_be32(16, 0x1000);
    put_be32(20, 16);
    put_be32(24, 12);
    put_be32(28, static_cast<std::uint32_t>(CpuType::kX86_64));
    put_be32(32, 3);
    put_be32(36, 0x4000);
    put_be32(40, static_cast<std::uint32_t>(thin.size()));
    put_be32(44, 12);
    std::memcpy(out.data() + 0x4000, thin.data(), thin.size());
    return out;
}

TEST(MachOSlice, PicksMatchingSliceFromUniversalBinary) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> thin = read_fixture("fixture");
    const std::vector<std::byte> fat = make_universal(thin);

    const Result<std::span<const std::byte>> slice = select_slice(fat, CpuType::kX86_64);
    ASSERT_TRUE(slice) << slice.error().message;
    EXPECT_EQ(slice->data(), fat.data() + 0x4000);
    EXPECT_EQ(slice->size(), thin.size());
    EXPECT_TRUE(parse_image(*slice));
}

TEST(MachOSlice, ThinImageIsItsOwnSlice) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> thin = read_fixture("fixture");
    const Result<std::span<const std::byte>> slice = select_slice(thin, CpuType::kX86_64);
    ASSERT_TRUE(slice) << slice.error().message;
    EXPECT_EQ(slice->data(), thin.data());
    EXPECT_FALSE(select_slice(thin, CpuType::kArm64));
}

}  // namespace
}  // namespace nightcap::macho
