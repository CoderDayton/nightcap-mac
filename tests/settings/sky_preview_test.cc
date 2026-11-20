// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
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
};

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
    while (made < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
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
