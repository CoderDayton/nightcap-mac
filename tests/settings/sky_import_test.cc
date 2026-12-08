// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <unistd.h>

#include "sky_fixture.h"

namespace nightcap::settings::sky_test {
namespace {

class SkyImportTest : public SkyTest {
protected:
    ImportSummary Import(const fs::path& source, ImportLimits limits = {}, std::stop_token stop = {}) {
        SkyStore s = store();
        Result<ImportSummary> got = s.Import(source, stop, {}, limits);
        EXPECT_TRUE(got.has_value()) << got.error().message;
        return got.value_or(ImportSummary{});
    }
    std::string Refusal(const fs::path& source) {
        SkyStore s = store();
        Result<ImportSummary> got = s.Import(source);
        return got ? std::string() : got.error().message;
    }
    static std::vector<std::string> Reasons(const ImportSummary& summary) {
        std::vector<std::string> out;
        for (const SkippedSky& s : summary.skipped) out.push_back(s.item.empty() ? s.reason : s.item + ": " + s.reason);
        return out;
    }
};

TEST_F(SkyImportTest, ImportsAFolderUnderItsNameAndSwitchesToIt) {
    MakePack(src() / "Sunset", "sunset");
    WriteFile(src() / "Sunset" / "._sunset_bk.png", "apple");
    const ImportSummary summary = Import(src() / "Sunset/");
    EXPECT_EQ(summary.added, std::vector<std::string>{"Sunset"});
    EXPECT_TRUE(summary.skipped.empty());
    EXPECT_EQ(summary.switched_to, "Sunset");
    EXPECT_EQ(ReadFile(paths().library / "Sunset" / "sky512_ft.png"), Png(512, 512, "aft"));
    EXPECT_EQ(Installed().name, "Sunset");
}

TEST_F(SkyImportTest, ImportsEveryPackInAZipOfZipsNamedAfterTheirZips) {
    std::vector<ZipItem> inner_a = PackItems("Inner Folder/", "a");
    std::vector<ZipItem> inner_b = PackItems("", "b");
    WriteZip(src() / "a.zip", inner_a);
    WriteZip(src() / "b.zip", inner_b);
    std::vector<ZipItem> outer = {
        {"packs/Alpha.zip", ReadFile(src() / "a.zip")}, {"Beta.zip", ReadFile(src() / "b.zip")}};
    for (ZipItem& item : PackItems("Gamma/PlatformContent/pc/textures/sky/", "g")) outer.push_back(item);
    WriteZip(src() / "collection.zip", outer);
    const ImportSummary summary = Import(src() / "collection.zip");
    EXPECT_EQ(summary.added, (std::vector<std::string>{"collection", "Beta", "Alpha"}));
    EXPECT_FALSE(summary.switched_to);
    EXPECT_EQ(Names(), (std::vector<std::string>{"Alpha", "Beta", "collection"}));
}

TEST_F(SkyImportTest, PacksSharingAFolderAreNamedAfterTheirFacesAndTheIndoorSkyIsLeftOut) {
    MakePack(src() / "set", "Aurora", "a");
    MakePack(src() / "set", "Nebula", "n");
    MakePack(src() / "other", "sky512", "s");
    MakePack(src() / "other", "indoor512", "i");
    const ImportSummary summary = Import(src());
    EXPECT_EQ(Names(), (std::vector<std::string>{"Aurora", "Nebula", "other"}));
    EXPECT_TRUE(summary.skipped.empty());
}

TEST_F(SkyImportTest, ABrokenPackIsSkippedAndTheRestImport) {
    MakePack(src() / "Good", "g");
    MakePack(src() / "Bad", "b");
    WriteFile(src() / "Bad" / "b_lf.png", "nope");
    MakePack(src() / "Half", "h");
    fs::remove(src() / "Half" / "h_up.png");
    fs::remove(src() / "Half" / "h_dn.png");
    const ImportSummary summary = Import(src());
    EXPECT_EQ(summary.added, std::vector<std::string>{"Good"});
    EXPECT_EQ(
        Reasons(summary),
        (std::vector<std::string>{"Half: check dn, up", "Bad: b_lf.png is not a PNG, JPEG, WebP, DDS or KTX image."}));
}

TEST_F(SkyImportTest, NothingToImportIsAnError) {
    fs::create_directories(src() / "empty");
    EXPECT_EQ(Refusal(src() / "empty"), "No sky packs in empty.");
    MakePack(src() / "bad", "b");
    WriteFile(src() / "bad" / "b_ft.png", "x");
    EXPECT_EQ(Refusal(src() / "bad"), "No sky in bad could be imported.");
    WriteFile(src() / "file.txt", "x");
    EXPECT_EQ(Refusal(src() / "file.txt"), "Choose a folder or a .zip file.");
    EXPECT_TRUE(Names().empty());
}

TEST_F(SkyImportTest, ImportingAgainReplacesThePackButNeverAKeptOne) {
    MakePack(src() / "Sky", "s", "1");
    Import(src() / "Sky");
    MakePack(src() / "Sky", "s", "2");
    Import(src() / "Sky");
    EXPECT_EQ(ReadFile(paths().library / "Sky" / "sky512_ft.png"), Png(512, 512, "2ft"));
    MakePack(src() / "Custom sky", "c", "3");
    WriteFile(paths().library / "Custom sky" / ".kept", "");
    EXPECT_EQ(Import(src() / "Custom sky").added, std::vector<std::string>{"Custom sky 2"});
}

TEST_F(SkyImportTest, ImportStopsAtItsLimits) {
    MakePack(src() / "a", "a");
    MakePack(src() / "b", "b");
    const std::uintmax_t one = 6 * Png(512, 512, "aft").size();
    ImportSummary summary = Import(src(), {one + 1, 50000});
    EXPECT_EQ(summary.added.size(), 1U);
    EXPECT_EQ(Reasons(summary), std::vector<std::string>{"Stopped at the import size limit"});
    for (int i = 0; i < 40; ++i) WriteFile(src() / "many" / ("f" + std::to_string(i)), "x");
    SkyStore s = store();
    Result<ImportSummary> crowded = s.Import(src() / "many", {}, {}, {1ULL << 30, 10});
    ASSERT_FALSE(crowded.has_value());
    EXPECT_EQ(crowded.error().message, "No sky in many could be imported.");
}

TEST_F(SkyImportTest, ACancelledImportAddsNothingMore) {
    MakePack(src() / "a", "a");
    std::stop_source stop;
    stop.request_stop();
    const ImportSummary summary = Import(src(), {}, stop.get_token());
    EXPECT_TRUE(summary.cancelled);
    EXPECT_TRUE(summary.added.empty());
    EXPECT_TRUE(Names().empty());
}

TEST_F(SkyImportTest, ImportClearsOnlyWhatDeadImportsLeft) {
    fs::create_directories(paths().library / ".import-999999999-1");
    fs::create_directories(paths().library / ".Old.new");
    const fs::path live = paths().library / (".import-" + std::to_string(::getppid()) + "-ab");
    fs::create_directories(live);
    MakePack(src() / "a", "a");
    Import(src() / "a");
    EXPECT_FALSE(fs::exists(paths().library / ".import-999999999-1"));
    EXPECT_FALSE(fs::exists(paths().library / ".Old.new"));
    EXPECT_TRUE(fs::exists(live));
}

TEST_F(SkyImportTest, AFaceTooLargeToExtractSaysSo) {
    std::vector<ZipItem> items = PackItems("", "z");
    items[0].content.resize((64U << 20) + 1, '\0');
    WriteZip(src() / "big.zip", items);
    SkyStore s = store();
    Result<ImportSummary> got = s.Import(src() / "big.zip");
    ASSERT_FALSE(got.has_value());
    EXPECT_EQ(got.error().message, "No sky in big.zip could be imported.");
}

TEST_F(SkyImportTest, AHandPlacedSkyCanBeKeptInTheLibrary) {
    for (const char* f : kFaceNames) WriteFile(face("sky512", f), Png(32, 32, std::string("h") + f));
    SkyStore s = store();
    EXPECT_EQ(s.KeepCustom().value(), "Custom sky");
    EXPECT_EQ(Installed().name, "Custom sky");
    EXPECT_EQ(s.KeepCustom().value(), std::nullopt);
}

}
}
