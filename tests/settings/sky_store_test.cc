// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings/sky/sky_internal.h"
#include "sky_fixture.h"

namespace nightcap::settings::sky_test {
namespace {

class SkyStoreTest : public SkyTest {
protected:
    void Use(std::string_view name) {
        SkyStore s = store();
        Result<UseResult> used = s.Use(name);
        ASSERT_TRUE(used.has_value()) << used.error().message;
    }
    void ExpectSky(std::string_view tag) {
        for (const char* f : kFaceNames) {
            EXPECT_EQ(ReadFile(face("sky512", f)), Png(512, 512, std::string(tag) + f)) << f;
        }
    }
    void HandMadeSky(std::string_view tag) {
        for (const char* f : kFaceNames) WriteFile(face("sky512", f), Png(64, 64, std::string(tag) + f));
    }
};

TEST_F(SkyStoreTest, InstallsSixFacesAsSky512TexAndTheIndoorSky) {
    Library("Night", "n");
    Use("Night");
    ExpectSky("n");
    for (const char* f : kFaceNames) EXPECT_EQ(ReadFile(face("indoor512", f)), ReadFile(face("sky512", f)));
    EXPECT_EQ(TexCount(), 12U);
    EXPECT_TRUE(HasCustomSky(paths().asset_overlay));
    EXPECT_EQ(Installed().kind, SkyKind::kLibrary);
    EXPECT_EQ(Installed().name, "Night");
    ASSERT_TRUE(store().UseRoblox().has_value());
    EXPECT_EQ(TexCount(), 0U);
    EXPECT_FALSE(HasCustomSky(paths().asset_overlay));
    EXPECT_EQ(Installed().kind, SkyKind::kRoblox);
}

TEST_F(SkyStoreTest, AHandMadeIndoorFaceIsKept) {
    Library("Night", "n");
    WriteFile(face("indoor512", "bk"), "mine");
    Use("Night");
    EXPECT_EQ(ReadFile(face("indoor512", "bk")), "mine");
    EXPECT_EQ(TexCount(), 7U);
    ASSERT_TRUE(store().UseRoblox().has_value());
    EXPECT_EQ(TexCount(), 1U);
}

TEST_F(SkyStoreTest, ASkyWithoutItsIndoorFacesIsIncompleteUntilInstalledAgain) {
    Library("Night", "n");
    Use("Night");
    EXPECT_FALSE(Installed().indoor_missing);
    fs::remove(face("indoor512", "up"));
    EXPECT_TRUE(Installed().indoor_missing);
    Use("Night");
    EXPECT_FALSE(Installed().indoor_missing);
}

TEST_F(SkyStoreTest, ReplacesAnInstalledSky) {
    Library("A", "a");
    Library("B", "b");
    Use("A");
    Use("B");
    ExpectSky("b");
    EXPECT_EQ(TexCount(), 12U);
    EXPECT_EQ(Installed().name, "B");
}

TEST_F(SkyStoreTest, RemoveLeavesOtherOverlayFilesAndNoSkyIsNotAnError) {
    ASSERT_TRUE(store().UseRoblox().has_value());
    Library("A", "a");
    Use("A");
    WriteFile(sky() / "other.tex", "x");
    WriteFile(paths().asset_overlay / "fonts" / "f.ttf", "x");
    ASSERT_TRUE(store().UseRoblox().has_value());
    EXPECT_TRUE(fs::exists(sky() / "other.tex"));
    EXPECT_TRUE(fs::exists(paths().asset_overlay / "fonts" / "f.ttf"));
}

TEST_F(SkyStoreTest, KnowsWhichLibrarySkyIsInstalledByContent) {
    Library("A", "a");
    Library("B", "b");
    EXPECT_EQ(Installed().kind, SkyKind::kRoblox);
    Use("A");
    fs::remove(paths().library / ".installed");
    EXPECT_EQ(Installed().name, "A");
    WriteFile(paths().library / ".installed", "B\n");
    EXPECT_EQ(Installed().name, "A");
    WriteFile(face("sky512", "ft"), Png(512, 512, "aX"));
    EXPECT_EQ(Installed().kind, SkyKind::kCustom);
    fs::remove(face("sky512", "ft"));
    EXPECT_EQ(Installed().kind, SkyKind::kCustom);
}

TEST_F(SkyStoreTest, AHandMadeCopyOfALibrarySkyIsThatSky) {
    Library("A", "a");
    for (const char* f : kFaceNames) WriteFile(face("sky512", f), Png(512, 512, std::string("a") + f));
    EXPECT_EQ(Installed().name, "A");
}

TEST_F(SkyStoreTest, AnOldStyleMarkerIsStillRead) {
    Library("A", "a");
    Use("A");
    WriteFile(paths().library / ".installed", "A\n");
    EXPECT_EQ(Installed().name, "A");
}

TEST_F(SkyStoreTest, AHandMadeSkyIsKeptWhenALibrarySkyIsPicked) {
    Library("A", "a");
    HandMadeSky("h");
    SkyStore s = store();
    Result<UseResult> used = s.Use("A");
    ASSERT_TRUE(used.has_value());
    EXPECT_EQ(used->kept_as, "Custom sky");
    EXPECT_TRUE(fs::exists(paths().library / "Custom sky" / ".kept"));
    EXPECT_EQ(ReadFile(paths().library / "Custom sky" / "sky512_ft.tex"), Png(64, 64, "hft"));
    EXPECT_EQ(Names(), (std::vector<std::string>{"A", "Custom sky"}));
    EXPECT_EQ(s.Use("Custom sky")->kept_as, std::nullopt);
    EXPECT_EQ(Installed().name, "Custom sky");
}

TEST_F(SkyStoreTest, AHandMadeSkyIsKeptWhenRobloxsIsPickedAndNamedApart) {
    WriteFile(paths().library / "Custom sky" / ".kept", "");
    HandMadeSky("h");
    Result<UseResult> used = store().UseRoblox();
    ASSERT_TRUE(used.has_value());
    EXPECT_EQ(used->kept_as, "Custom sky 2");
    EXPECT_EQ(TexCount(), 0U);
}

TEST_F(SkyStoreTest, ALibrarySkyIsNotKeptTwice) {
    Library("A", "a");
    Use("A");
    EXPECT_EQ(store().UseRoblox()->kept_as, std::nullopt);
    EXPECT_EQ(Names(), std::vector<std::string>{"A"});
}

TEST_F(SkyStoreTest, RemovesALibrarySkyButNotTheOneInUse) {
    Library("A", "a");
    Library("B", "b");
    Use("A");
    SkyStore s = store();
    EXPECT_EQ(s.Remove("A").error().message, "A is in use. Pick another sky first.");
    ASSERT_TRUE(s.Remove("B").has_value());
    EXPECT_EQ(Names(), std::vector<std::string>{"A"});
    EXPECT_EQ(s.Remove("../skies").error().message, "There is no sky named ../skies.");
}

TEST_F(SkyStoreTest, ARemovedSkyCanBePutBack) {
    Library("A", "a");
    Library("B", "b");
    SkyStore s = store();
    const Result<std::string> removed = s.Remove("B");
    ASSERT_TRUE(removed) << removed.error().message;
    EXPECT_EQ(Names(), std::vector<std::string>{"A"});
    ASSERT_TRUE(s.Restore(*removed)) << "undo";
    EXPECT_EQ(Names(), (std::vector<std::string>{"A", "B"}));
    EXPECT_EQ(ReadFile(paths().library / "B" / "sky512_bk.png"), Png(512, 512, "bbk"));
    EXPECT_FALSE(s.Restore(*removed)) << "a removal is undone once";
    EXPECT_FALSE(s.Restore("../escape"));
    const Result<std::string> again = s.Remove("B");
    ASSERT_TRUE(again);
    Library("B", "c");
    EXPECT_EQ(s.Restore(*again).error().message, "A sky named B was added since. Rename it first.");
}

TEST_F(SkyStoreTest, RemovedSkiesAreClearedOnceTheirWindowIsGone) {
    Library("A", "a");
    ASSERT_TRUE(store().Remove("A"));
    const fs::path stale = paths().library / ".removed-999999999-00";
    fs::create_directories(stale / "Old");
    sky_internal::RemoveStaleTemporaries(paths().library);
    EXPECT_FALSE(fs::exists(stale));
    std::size_t mine = 0;
    for (const auto& entry : fs::directory_iterator(paths().library)) {
        mine += entry.path().filename().string().starts_with(".removed-") ? 1U : 0U;
    }
    EXPECT_EQ(mine, 1U) << "this process's undo stays";
}

TEST_F(SkyStoreTest, RenamesALibrarySkyEvenWhileInUse) {
    Library("A", "a");
    Library("B", "b");
    Use("A");
    SkyStore s = store();
    ASSERT_TRUE(s.Rename("A", "  Dusk  ")) << "names are trimmed";
    EXPECT_EQ(Names(), (std::vector<std::string>{"B", "Dusk"}));
    EXPECT_EQ(Installed().kind, SkyKind::kLibrary);
    EXPECT_EQ(Installed().name, "Dusk");
    ASSERT_TRUE(s.Rename("Dusk", "dusk")) << "changing only the case is allowed";
    EXPECT_EQ(s.Rename("dusk", "b").error().message, "There is already a sky named B.");
    EXPECT_EQ(s.Rename("dusk", "  ").error().message, "Give the sky a name.");
    EXPECT_EQ(s.Rename("dusk", ".hidden").error().message, "A sky name cannot start with a dot or hold a slash.");
    EXPECT_EQ(s.Rename("dusk", "a/b").error().message, "A sky name cannot start with a dot or hold a slash.");
    EXPECT_EQ(s.Rename("Nope", "X").error().message, "There is no sky named Nope.");
}

TEST_F(SkyStoreTest, LibraryNamesCannotLeaveTheLibrary) {
    MakePack(scratch_.path() / "escape", "sky512");
    SkyStore s = store();
    EXPECT_EQ(s.Use("../escape").error().message, "There is no sky named ../escape.");
    EXPECT_EQ(s.Use("").error().message, "There is no sky named .");
    EXPECT_EQ(s.Use("Nope").error().message, "There is no sky named Nope.");
}

TEST_F(SkyStoreTest, ListingIsSortedAndAPacksPreviewIsItsFrontFace) {
    Library("b", "b");
    Library("A", "a");
    Library(".hidden", "h");
    WriteFile(paths().library / "Half" / "sky512_bk.png", Png(8, 8));
    EXPECT_EQ(Names(), (std::vector<std::string>{"A", "b"}));
    EXPECT_EQ(store().PreviewFace("A"), paths().library / "A" / "sky512_ft.png");
    EXPECT_EQ(store().PreviewFace("Half"), fs::path());
}

TEST_F(SkyStoreTest, ACancelledPickChangesNothing) {
    Library("A", "a");
    Library("B", "b");
    Use("A");
    std::stop_source stop;
    stop.request_stop();
    Result<UseResult> used = store().Use("B", stop.get_token());
    ASSERT_TRUE(used.has_value());
    EXPECT_TRUE(used->cancelled);
    ExpectSky("a");
}

}
}
