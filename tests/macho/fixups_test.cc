// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <vector>

#include "macho/fixture_file.h"
#include "nightcap/macho/fixups.h"

namespace nightcap::macho {
namespace {

using testing::read_fixture;
using testing::symbol_value;

class MachOFixups : public ::testing::Test {
protected:
    void SetUp() override {
        NIGHTCAP_REQUIRE_FIXTURES();
        bytes_ = read_fixture("fixture");
        Result<Image> image = parse_image(bytes_);
        ASSERT_TRUE(image) << image.error().message;
        image_ = std::move(*image);
        Result<std::vector<Symbol>> symbols = read_symbols(image_);
        ASSERT_TRUE(symbols) << symbols.error().message;
        symbols_ = std::move(*symbols);
    }

    std::uint64_t address_of(std::string_view symbol) const {
        const std::optional<std::uint64_t> value = symbol_value(symbols_, symbol);
        EXPECT_TRUE(value) << symbol;
        return value.value_or(0);
    }

    const Bind* find(const BindTable& table, std::string_view symbol) const {
        for (const Bind& bind : table.binds) {
            if (bind.symbol == symbol) return &bind;
        }
        return nullptr;
    }

    std::vector<std::byte> bytes_;
    Image image_;
    std::vector<Symbol> symbols_;
};

TEST_F(MachOFixups, DecodesRebases) {
    const Result<std::vector<Rebase>> rebases = decode_rebases(image_);
    ASSERT_TRUE(rebases) << rebases.error().message;

    std::set<std::uint64_t> addresses;
    for (const Rebase& rebase : *rebases) {
        EXPECT_EQ(rebase.type, FixupType::kPointer);
        addresses.insert(rebase.address);
    }
    const Section* lazy = image_.find_section("__DATA", "__la_symbol_ptr");
    ASSERT_NE(lazy, nullptr);
    const Section* init = image_.find_section("__DATA", "__mod_init_func");
    ASSERT_NE(init, nullptr);
    EXPECT_EQ(addresses, (std::set<std::uint64_t>{
                             lazy->address, init->address, address_of("_weak_ptr"), address_of("_local_ptr")}));
}

TEST_F(MachOFixups, DecodesRegularBinds) {
    const Result<BindTable> table = decode_binds(image_, BindKind::kRegular);
    ASSERT_TRUE(table) << table.error().message;
    EXPECT_EQ(table->binds.size(), 3u);

    const Bind* value = find(*table, "_fixture_value");
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(value->library_ordinal, 1);
    EXPECT_EQ(value->address, address_of("_value_ptr"));
    EXPECT_EQ(value->kind, BindKind::kRegular);
    EXPECT_EQ(value->addend, 0);
    EXPECT_FALSE(value->weak_import);

    const Bind* missing = find(*table, "_missing_weak");
    ASSERT_NE(missing, nullptr);
    EXPECT_EQ(missing->library_ordinal, kOrdinalFlatLookup);
    EXPECT_TRUE(missing->weak_import);

    const Bind* binder = find(*table, "dyld_stub_binder");
    ASSERT_NE(binder, nullptr);
    const Section* got = image_.find_section("__DATA", "__got");
    ASSERT_NE(got, nullptr);
    EXPECT_GE(binder->address, got->address);
    EXPECT_LT(binder->address, got->address + got->size);
}

TEST_F(MachOFixups, DecodesLazyBindsWithStreamOffsets) {
    const Result<BindTable> table = decode_binds(image_, BindKind::kLazy);
    ASSERT_TRUE(table) << table.error().message;
    ASSERT_EQ(table->binds.size(), 1u);

    const Bind& add = table->binds[0];
    EXPECT_EQ(add.symbol, "_fixture_add");
    EXPECT_EQ(add.library_ordinal, 1);
    EXPECT_EQ(add.kind, BindKind::kLazy);
    EXPECT_EQ(add.lazy_offset, 0u);
    const Section* lazy = image_.find_section("__DATA", "__la_symbol_ptr");
    ASSERT_NE(lazy, nullptr);
    EXPECT_EQ(add.address, lazy->address);
}

TEST_F(MachOFixups, DecodesWeakBinds) {
    const Result<BindTable> table = decode_binds(image_, BindKind::kWeak);
    ASSERT_TRUE(table) << table.error().message;
    ASSERT_EQ(table->binds.size(), 1u);

    const Bind& weak = table->binds[0];
    EXPECT_EQ(weak.symbol, "_fixture_weak");
    EXPECT_EQ(weak.library_ordinal, kOrdinalWeakLookup);
    EXPECT_EQ(weak.kind, BindKind::kWeak);
    EXPECT_EQ(weak.address, address_of("_weak_ptr"));
    EXPECT_TRUE(table->strong_definitions.empty());
}

}  // namespace
}  // namespace nightcap::macho
