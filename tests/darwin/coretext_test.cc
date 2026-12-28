// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/security.h"
#include "darwin/objc/objc_runtime.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinCoreText : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_coregraphics());
        linker_->add_host_library(make_appkit());
        linker_->add_host_library(make_coretext());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "coretext_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("coretext_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
        if (call("_probe_family_count") <= 0) GTEST_SKIP() << "no fonts installed";
    }

    int call(const char* name) { return probe<int (*)()>(linker_, name)(); }
    std::string system_family() {
        char family[256] = {};
        EXPECT_EQ(probe<int (*)(char*, int)>(linker_, "_probe_system_font")(family, sizeof family), 0);
        return family;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinCoreText, SystemFontIsAnInstalledFace) { EXPECT_FALSE(system_family().empty()); }

TEST_F(DarwinCoreText, FamilyFacesMeasureAndMapGlyphs) {
    const std::string family = system_family();
    EXPECT_EQ(probe<int (*)(const char*)>(linker_, "_probe_family_faces")(family.c_str()), 0) << family;
}

TEST_F(DarwinCoreText, MissingFamilyHasNoMatchButASubstitute) { EXPECT_EQ(call("_probe_missing_family"), 0); }

TEST_F(DarwinCoreText, CascadeListOffersOtherFamilies) { EXPECT_GT(call("_probe_cascade"), 0); }

std::int64_t live(const char* class_name) {
    for (const auto& [name, count] : objc::live_instances()) {
        if (name == class_name) return count;
    }
    return 0;
}

TEST_F(DarwinCoreText, ReleasedDescriptorsLeaveNoObjectsBehind) {
    const auto cycles = probe<void (*)(int)>(linker_, "_probe_descriptor_cycles");
    cycles(1);
    const std::int64_t numbers = live("NSNumber"), dictionaries = live("NSDictionary");
    cycles(50);
    EXPECT_EQ(live("NSNumber"), numbers);
    EXPECT_EQ(live("NSDictionary"), dictionaries);
    EXPECT_EQ(live("CTFont"), 0);
    EXPECT_EQ(live("CTFontDescriptor"), 0);
}

TEST_F(DarwinCoreText, AppKitFontWeightsAreCoreTextsScale) { EXPECT_EQ(call("_probe_weights"), 1); }

TEST_F(DarwinCoreText, LinesLayOutRunsWithTheirFonts) { EXPECT_EQ(call("_probe_line"), 31); }

// An app bringing a copy of an installed font whose family name starts with another letter.
class DarwinCoreTextAppFonts : public DarwinCoreText {
protected:
    void Start(bool studio) {
        std::string match(1024, '\0');
        FILE* pipe = popen("fc-match -f '%{family[0]}|%{file}' sans-serif 2>/dev/null", "r");
        ASSERT_NE(pipe, nullptr);
        match.resize(fread(match.data(), 1, match.size(), pipe));
        pclose(pipe);
        const std::size_t bar = match.find('|');
        if (bar == std::string::npos || bar == 0) GTEST_SKIP() << "no fc-match, or no fonts";
        family_ = match.substr(0, bar);
        std::ifstream in(match.substr(bar + 1), std::ios::binary);
        std::string font{std::istreambuf_iterator<char>(in), {}};
        const std::string from = Utf16(family_);
        family_[0] = 'Q';
        const std::string to = Utf16(family_);
        for (std::size_t at = 0; (at = font.find(from, at)) != std::string::npos; at += to.size())
            font.replace(at, from.size(), to);

        root_ = std::filesystem::temp_directory_path() / ("nightcap-app-fonts-" + std::to_string(getpid()));
        const std::filesystem::path contents = root_ / "Fake.app/Contents";
        std::filesystem::create_directories(contents / "Resources/AppFonts");
        std::ofstream(contents / "Resources/AppFonts/renamed.ttf", std::ios::binary) << font;
        std::ofstream(contents / "Info.plist")
            << "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>ATSApplicationFontsPath</key>"
               "<string>AppFonts/</string></dict></plist>";
        set_main_bundle_path((root_ / "Fake.app").string());
        use_host_displays(studio);
        DarwinCoreText::SetUp();
    }
    void SetUp() override {}
    void TearDown() override {
        use_host_displays(false);
        set_main_bundle_path({});
        std::error_code ignored;
        if (!root_.empty()) std::filesystem::remove_all(root_, ignored);
    }
    int Faces() { return probe<int (*)(const char*)>(linker_, "_probe_family_faces")(family_.c_str()); }
    static std::string Utf16(const std::string& ascii) {
        std::string out;
        for (const char c : ascii) out += '\0', out += c;
        return out;
    }

    std::filesystem::path root_;
    std::string family_;
};

TEST_F(DarwinCoreTextAppFonts, StudioFindsTheFontsItBrings) {
    Start(true);
    if (IsSkipped() || HasFatalFailure()) return;
    EXPECT_EQ(Faces(), 0) << family_;
}

TEST_F(DarwinCoreTextAppFonts, ThePlayerKeepsToInstalledFonts) {
    Start(false);
    if (IsSkipped() || HasFatalFailure()) return;
    EXPECT_NE(Faces(), 0) << family_;
}

#if NIGHTCAP_TEST_CG_DRAWS
TEST_F(DarwinCoreText, GlyphsHaveOutlinesAndDrawIntoBitmaps) { EXPECT_EQ(call("_probe_glyph_draw"), 3); }

// Qt draws each glyph into a bitmap of its own, with the baseline a fraction under the pixel it then lines up.
TEST_F(DarwinCoreText, StudiosGlyphsStandOnAWholePixel) {
    const auto at = [&](double y) {
        std::array<unsigned, 32 * 32> px{};
        EXPECT_EQ((probe<int (*)(double, unsigned*)>(linker_, "_probe_glyph_at")(y, px.data())), 1);
        return px;
    };
    const auto whole = at(5);
    EXPECT_NE(at(4.05), whole) << "the Player's text moved";
    use_host_displays(true);
    EXPECT_EQ(at(5), whole);
    EXPECT_EQ(at(4.05), whole);
    EXPECT_EQ(at(4.5), whole);
    EXPECT_EQ(at(4.95), whole);
    use_host_displays(false);
}
#endif

}  // namespace
}  // namespace nightcap::darwin
