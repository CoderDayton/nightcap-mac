// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

struct Range {
    long location;
    long length;
};

constexpr long kControl = 1, kWhitespace = 2, kWhitespaceNewline = 3, kPunctuation = 11, kSymbol = 14;

class DarwinCfString : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "string_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("string_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    template <typename Fn>
    Fn fn(const char* name) {
        const Fn found = probe<Fn>(linker_, name);
        EXPECT_NE(found, nullptr) << name;
        return found;
    }
    Range composed(const char* text, long index) {
        return fn<Range (*)(const char*, long)>("_probe_composed")(text, index);
    }
    int member(long set, char16_t c) { return fn<int (*)(long, char16_t)>("_probe_member")(set, c); }

    loader::Linker* linker_ = nullptr;
    char out_[256] = {};
};

TEST_F(DarwinCfString, ExportedConstantsOutliveExtraReleases) {
    auto* any_host = const_cast<void*>(fn<const void* (*)()>("_probe_any_host")());
    ASSERT_EQ(objc::retain_count(static_cast<objc::Id>(any_host)), ~0u);
    ASSERT_EQ(fn<int (*)(int, char*, long)>("_probe_release_any_host")(4, out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "kCFPreferencesAnyHost");
}

TEST_F(DarwinCfString, HandsOutItsCharactersDirectly) {
    // Long enough to be stored as UTF-16, as Qt's paths are.
    EXPECT_EQ(fn<int (*)(const char*)>("_probe_characters")("/Applications/RobloxStudio.app/Contents/Plugins/Qt5 é"),
              1);
    char16_t middle[3] = {};
    fn<int (*)(char16_t*)>("_probe_middle_characters")(middle);
    EXPECT_EQ(std::u16string(middle, 3), u"cde");
}

TEST_F(DarwinCfString, MatchesSuffixesAndFoldedSearches) {
    const auto suffix = fn<int (*)(const char*, const char*)>("_probe_has_suffix");
    EXPECT_EQ(suffix("Studio.rbxl", ".rbxl"), 1);
    EXPECT_EQ(suffix("Studio.rbxl", ".rbxm"), 0);
    EXPECT_EQ(suffix("x", "longer"), 0);
    EXPECT_EQ(fn<long (*)(const char*, const char*)>("_probe_find_folded")("Roblox Studio", "STUDIO"), 7);
}

TEST_F(DarwinCfString, NoCopyStringsGiveTheBufferBackOnce) {
    EXPECT_EQ(fn<int (*)(char*, long)>("_probe_no_copy")(out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "Studio");
    EXPECT_EQ(fn<int (*)(char*, long)>("_probe_no_copy_null")(out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "plugins");
}

TEST_F(DarwinCfString, RoundTripsFileSystemPaths) {
    // 1: the path came back whole, and a two-byte buffer was refused.
    EXPECT_EQ(fn<int (*)(const char*, char*, long)>("_probe_file_system")("/tmp/Café/place.rbxl", out_, sizeof out_),
              1);
    EXPECT_STREQ(out_, "/tmp/Café/place.rbxl");
}

TEST_F(DarwinCfString, KeepsComposedCharactersTogether) {
    const auto at = [this](const char* text, long index) {
        const Range r = composed(text, index);
        return std::pair{r.location, r.length};
    };
    EXPECT_EQ(at("abc", 1), std::pair(1L, 1L));
    EXPECT_EQ(at("éx", 1), std::pair(0L, 2L));            // e + combining acute
    EXPECT_EQ(at("a\U0001F600b", 2), std::pair(1L, 2L));  // one emoji, two UTF-16 units
    EXPECT_EQ(at("\U0001F44D\U0001F3FD!", 0), std::pair(0L, 4L));
    EXPECT_EQ(at("\U0001F468‍\U0001F469‍\U0001F467", 5), std::pair(0L, 8L));
    EXPECT_EQ(at("abc", 9).second, 0L);
    // Two flags, four regional indicators: each flag is one character.
    EXPECT_EQ(at("\U0001F1E9\U0001F1EA\U0001F1EB\U0001F1F7", 2), std::pair(0L, 4L));
    EXPECT_EQ(at("\U0001F1E9\U0001F1EA\U0001F1EB\U0001F1F7", 4), std::pair(4L, 4L));
}

TEST_F(DarwinCfString, PredefinedSetsMatchTheirCategories) {
    EXPECT_EQ(member(kWhitespace, u' '), 1);
    EXPECT_EQ(member(kWhitespace, u'\n'), 0);
    EXPECT_EQ(member(kWhitespaceNewline, u'\n'), 1);
    EXPECT_EQ(member(kControl, 0x07), 1);
    EXPECT_EQ(member(kControl, u'a'), 0);
    // Unicode keeps punctuation and symbols apart; C's ispunct does not.
    EXPECT_EQ(member(kPunctuation, u'.'), 1);
    EXPECT_EQ(member(kPunctuation, u'$'), 0);
    EXPECT_EQ(member(kSymbol, u'$'), 1);
    EXPECT_EQ(member(kSymbol, u'+'), 1);
    EXPECT_EQ(member(kSymbol, u','), 0);
    EXPECT_EQ(member(kPunctuation, 0x2014), 1);
    EXPECT_EQ(member(99, u'a'), -1);
}

}  // namespace
}  // namespace nightcap::darwin
