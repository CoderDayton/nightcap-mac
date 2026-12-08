// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings/sky/sky_internal.h"
#include "sky_fixture.h"

namespace nightcap::settings::sky_test {
namespace {

using sky_internal::CheckFaceImage;
using sky_internal::PickPack;

class SkyPickTest : public SkyTest {
protected:
    std::string Error(const fs::path& folder) {
        Result<sky_internal::Faces> picked = PickPack(folder);
        return picked ? std::string() : picked.error().message;
    }
    std::string FaceError(std::string_view bytes, std::string_view name = "x_ft.png") {
        WriteFile(src() / name, bytes);
        Result<void> checked = CheckFaceImage(src() / name);
        return checked ? std::string() : checked.error().message;
    }
};

TEST_F(SkyPickTest, SkyFolderIsWhereRobloxLooks) {
    EXPECT_EQ(SkyFolder("/o"), fs::path("/o/PlatformContent/pc/textures/sky"));
}

TEST_F(SkyPickTest, FindsFacesInAPacksSubfolder) {
    MakePack(src() / "Pack" / "textures", "space");
    Result<sky_internal::Faces> picked = PickPack(src());
    ASSERT_TRUE(picked.has_value()) << picked.error().message;
    EXPECT_EQ((*picked)[2].filename(), "space_ft.png");
}

TEST_F(SkyPickTest, PrefersSky512OverIndoorFaces) {
    MakePack(src(), "sky512");
    MakePack(src(), "indoor512");
    EXPECT_EQ(PickPack(src()).value()[0].filename(), "sky512_bk.png");
}

TEST_F(SkyPickTest, AMissingFaceNamesTheFace) {
    MakePack(src(), "night");
    fs::remove(src() / "night_up.png");
    EXPECT_EQ(Error(src()), "night_* needs exactly one of each face; check up.");
}

TEST_F(SkyPickTest, TwoCandidatesForASkyAreRefused) {
    MakePack(src() / "a", "one");
    MakePack(src() / "b", "two");
    EXPECT_EQ(Error(src()), "More than one sky in " + src().string() + ": a/one_*, b/two_*. Choose the folder of one.");
}

TEST_F(SkyPickTest, NoFacesAtAllIsSaid) {
    WriteFile(src() / "readme.txt", "x");
    EXPECT_EQ(Error(src()), "No sky faces (*_bk, *_dn, *_ft, *_lf, *_rt, *_up) in " + src().string() + ".");
    EXPECT_EQ(Error(src() / "readme.txt"), (src() / "readme.txt").string() + " is not a folder.");
}

TEST_F(SkyPickTest, AFileThatIsNotAnImageIsRefused) {
    MakePack(src(), "s");
    WriteFile(src() / "s_lf.png", "hello");
    EXPECT_EQ(Error(src()), "s_lf.png is not a PNG, JPEG, WebP, DDS or KTX image.");
}

TEST_F(SkyPickTest, FacesMustShareAFolderAndName) {
    MakePack(src(), "s");
    WriteFile(src() / "ui" / "arrow_up.png", Png(8, 8));
    WriteFile(src() / "ui" / "arrow_dn.png", Png(8, 8));
    EXPECT_TRUE(PickPack(src()).has_value());
}

TEST_F(SkyPickTest, ContainersAreSniffedAndSized) {
    EXPECT_EQ(FaceError(Png(2048, 2048)), "");
    EXPECT_EQ(FaceError(Png(2049, 16)), "x_ft.png is 2049×16 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(Ktx(1024, 1024)), "");
    EXPECT_EQ(FaceError(Ktx(4096, 4)), "x_ft.png is 4096×4 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(Ktx2()), "x_ft.png is not a PNG, JPEG, WebP, DDS or KTX image.");
    EXPECT_EQ(FaceError(Dds(512, 256)), "");
    EXPECT_EQ(FaceError(Dds(512, 4096)), "x_ft.png is 512×4096 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(Jpeg(640, 480)), "");
    EXPECT_EQ(FaceError(Jpeg(3000, 480)), "x_ft.png is 3000×480 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(JpegWithoutSize()), "x_ft.png is a damaged JPEG.");
    EXPECT_EQ(FaceError(WebpX(2048, 2048)), "");
    EXPECT_EQ(FaceError(WebpX(2049, 1)), "x_ft.png is 2049×1 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(WebpLossy(300, 200)), "");
    EXPECT_EQ(FaceError(WebpLossless(4000, 2)), "x_ft.png is 4000×2 px; a sky face can be at most 2048 px.");
    EXPECT_EQ(FaceError(std::string("RIFF\x10\0\0\0WEBPJUNK", 16)), "x_ft.png is a damaged WebP.");
    EXPECT_EQ(FaceError(std::string("\x89PNG\r\n\x1a\n", 8) + Be32(13) + "IDAT"),
              "x_ft.png is not a PNG, JPEG, WebP, DDS or KTX image.");
    EXPECT_EQ(FaceError(Png(0, 5)), "x_ft.png has no pixels.");
}

TEST_F(SkyPickTest, AppleDoubleAndOtherFilesAreNotFaces) {
    EXPECT_FALSE(sky_internal::RecognizeFace("._sky_bk.png"));
    EXPECT_FALSE(sky_internal::RecognizeFace("_bk.png"));
    EXPECT_FALSE(sky_internal::RecognizeFace("sky_bk.gif"));
    const auto face = sky_internal::RecognizeFace("Aurora_UP.JPEG");
    ASSERT_TRUE(face);
    EXPECT_EQ(face->prefix, "aurora");
    EXPECT_EQ(face->face, 5U);
}

TEST_F(SkyPickTest, NamesAreCleanedAndCut) {
    EXPECT_EQ(sky_internal::CleanName(" ..a/b\\c\x01 "), "a-b-c-");
    EXPECT_EQ(sky_internal::CleanName(" . "), "Sky");
    EXPECT_EQ(sky_internal::CleanName(std::string(100, 'x')).size(), 80U);
    EXPECT_EQ(sky_internal::CleanName(std::string(79, 'x') + "\xC3\xA9"), std::string(79, 'x'));
}

}
}
