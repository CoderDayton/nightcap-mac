// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <map>
#include <vector>

#include "macho/fixture_file.h"
#include "nightcap/macho/exports.h"

namespace nightcap::macho {
namespace {

using testing::read_fixture;
using testing::symbol_value;

std::map<std::string, Export> by_name(const std::vector<Export>& exports) {
    std::map<std::string, Export> out;
    for (const Export& e : exports) out.emplace(e.name, e);
    return out;
}

TEST(MachOExports, DecodesDylibExportTrie) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("libfixture.dylib");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    const Result<std::vector<Symbol>> symbols = read_symbols(*image);
    ASSERT_TRUE(symbols) << symbols.error().message;
    const Result<std::vector<Export>> exports = decode_exports(*image);
    ASSERT_TRUE(exports) << exports.error().message;

    const std::map<std::string, Export> named = by_name(*exports);
    ASSERT_EQ(named.size(), 5u);

    for (const char* name : {"_fixture_add", "_fixture_value", "_fixture_tls_bump"}) {
        const Export& e = named.at(name);
        EXPECT_EQ(e.kind, ExportKind::kRegular) << name;
        EXPECT_FALSE(e.weak_definition) << name;
        EXPECT_EQ(e.address, symbol_value(*symbols, name).value()) << name;
        EXPECT_FALSE(e.reexport) << name;
        EXPECT_FALSE(e.resolver) << name;
    }

    const Export& weak = named.at("_fixture_weak");
    EXPECT_TRUE(weak.weak_definition);
    EXPECT_EQ(weak.address, symbol_value(*symbols, "_fixture_weak").value());

    const Export& tls = named.at("_fixture_tls");
    EXPECT_EQ(tls.kind, ExportKind::kThreadLocal);
    EXPECT_EQ(tls.address, symbol_value(*symbols, "_fixture_tls").value());
}

TEST(MachOExports, ExecutableAddressesAreRelativeToHeader) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const std::vector<std::byte> bytes = read_fixture("fixture");
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    const Result<std::vector<Symbol>> symbols = read_symbols(*image);
    ASSERT_TRUE(symbols) << symbols.error().message;
    const Result<std::vector<Export>> exports = decode_exports(*image);
    ASSERT_TRUE(exports) << exports.error().message;

    const std::map<std::string, Export> named = by_name(*exports);
    ASSERT_TRUE(named.contains("_main"));
    EXPECT_EQ(named.at("_main").address + image->preferred_base(), symbol_value(*symbols, "_main").value());
    ASSERT_TRUE(named.contains("__mh_execute_header"));
    EXPECT_EQ(named.at("__mh_execute_header").address, 0u);
}

}  // namespace
}  // namespace nightcap::macho
