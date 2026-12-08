// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <thread>

#include "graphics/texture_override/png_io.h"
#include "sky_fixture.h"

namespace nightcap::settings::sky_test {
namespace {

class SkyPreviewTest : public SkyTest {
protected:
    void RealPack(std::string_view name, std::uint32_t side) {
        graphics::RgbaImage image{side, side, std::vector<std::uint8_t>(std::size_t{side} * side * 4, 200)};
        for (const char* f : kFaceNames) {
            const fs::path file = paths().library / std::string(name) / (std::string("sky512_") + f + ".png");
            fs::create_directories(file.parent_path());
            ASSERT_TRUE(graphics::texture::WritePng(file, image).has_value());
        }
    }

    static void WriteDxt1(const fs::path& file, std::uint32_t side) {
        std::vector<char> bytes(128);
        const auto put = [&](std::size_t at, std::uint32_t value) { std::memcpy(&bytes[at], &value, 4); };
        std::memcpy(bytes.data(), "DDS ", 4);
        put(4, 124);
        put(12, side);
        put(16, side);
        put(80, 0x4);
        std::memcpy(&bytes[84], "DXT1", 4);
        for (std::uint32_t block = 0; block < (side / 4) * (side / 4); ++block) {
            bytes.insert(bytes.end(), {'\x1F', '\x00', 0, 0, 0, 0, 0, 0});
        }
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    void DdsPack(std::string_view name, std::uint32_t side) {
        for (const char* f : kFaceNames) {
            WriteDxt1(paths().library / std::string(name) / (std::string("sky512_") + f + ".tex"), side);
        }
    }
};

TEST_F(SkyPreviewTest, DdsFacesGetAPreviewToo) {
    DdsPack("Tex", 512);
    EXPECT_EQ(MakePreview(paths().library, "Tex"), PreviewMade::kMade);
    Result<graphics::RgbaImage> tex = graphics::texture::ReadPng(PreviewFile(paths().library, "Tex"));
    ASSERT_TRUE(tex.has_value());
    EXPECT_EQ(tex->width, kPreviewPixels);
    EXPECT_EQ(std::vector<std::uint8_t>(tex->pixels.begin(), tex->pixels.begin() + 4),
              (std::vector<std::uint8_t>{0, 0, 255, 255}));
}

TEST_F(SkyPreviewTest, RobloxsOwnSkyIsPreviewedFromTheInstalledClient) {
    const fs::path resources = scratch_.path() / "RobloxPlayer.app" / "Contents" / "Resources";
    EXPECT_EQ(MakeRobloxPreview(paths().library, {}), PreviewMade::kFailed);
    EXPECT_EQ(MakeRobloxPreview(paths().library, resources), PreviewMade::kUndecodable);
    EXPECT_FALSE(RobloxPreviewCurrent(paths().library, resources));

    const fs::path face = SkyFolder(resources) / "sky512_ft.tex";
    WriteDxt1(face, 64);
    EXPECT_EQ(MakeRobloxPreview(paths().library, resources), PreviewMade::kMade);
    EXPECT_EQ(graphics::texture::ReadPng(RobloxPreviewFile(paths().library))->width, 64U);
    EXPECT_TRUE(RobloxPreviewCurrent(paths().library, resources));
    EXPECT_EQ(store().List()->size(), 0U) << "the preview is not a library sky";

    fs::last_write_time(face, fs::last_write_time(RobloxPreviewFile(paths().library)) + std::chrono::seconds(5));
    EXPECT_FALSE(RobloxPreviewCurrent(paths().library, resources)) << "a client update brings a new face";
    EXPECT_EQ(MakeRobloxPreview(paths().library, resources), PreviewMade::kMade);
    EXPECT_TRUE(RobloxPreviewCurrent(paths().library, resources));

    fs::last_write_time(face, fs::last_write_time(RobloxPreviewFile(paths().library)) - std::chrono::hours(24));
    EXPECT_FALSE(RobloxPreviewCurrent(paths().library, resources)) << "a rollback brings back an older face";
}

TEST_F(SkyPreviewTest, APreviewIsTheFrontFaceScaledDown) {
    RealPack("Big", 512);
    RealPack("Small", 64);
    Library("Ktx", "k");
    EXPECT_EQ(store().NeedingPreview(), (std::vector<std::string>{"Big", "Ktx", "Small"}));
    EXPECT_EQ(MakePreview(paths().library, "Big"), PreviewMade::kMade);
    Result<graphics::RgbaImage> big = graphics::texture::ReadPng(PreviewFile(paths().library, "Big"));
    ASSERT_TRUE(big.has_value());
    EXPECT_EQ(big->width, kPreviewPixels);
    EXPECT_EQ(MakePreview(paths().library, "Small"), PreviewMade::kMade);
    EXPECT_EQ(graphics::texture::ReadPng(PreviewFile(paths().library, "Small"))->width, 64U);
    EXPECT_EQ(MakePreview(paths().library, "Ktx"), PreviewMade::kUndecodable);
    EXPECT_TRUE(fs::exists(NoPreviewMarker(paths().library, "Ktx")));
    EXPECT_TRUE(store().NeedingPreview().empty());
    EXPECT_FALSE(fs::exists(paths().library / "Big" / ".preview.png.part"));
    EXPECT_EQ(MakePreview(paths().library, "../x"), PreviewMade::kFailed);
}

TEST_F(SkyPreviewTest, OneWorkerMakesEveryQueuedPreview) {
    RealPack("A", 300);
    RealPack("B", 300);
    std::atomic<int> made{0};
    {
        PreviewGenerator generator(paths().library, [&](std::string_view, PreviewMade result) {
            if (result == PreviewMade::kMade) ++made;
        });
        generator.Enqueue(store().NeedingPreview());
        generator.Enqueue({"A"});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (made < 2 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        while (!generator.Idle() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        EXPECT_TRUE(generator.Idle());
    }
    EXPECT_GE(made.load(), 2);
    EXPECT_TRUE(store().NeedingPreview().empty());
}

TEST_F(SkyPreviewTest, DestroyingTheGeneratorStopsItsWorker) {
    for (int i = 0; i < 8; ++i) RealPack("P" + std::to_string(i), 256);
    PreviewGenerator generator(paths().library, {});
    generator.Enqueue(store().NeedingPreview());
}

}
}
