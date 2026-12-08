// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "catalog.h"
#include "nightcap/graphics/texture_override.h"
#include "png_io.h"

namespace nightcap::graphics::testing {

class FakeTarget : public OverrideTarget {
public:
    Result<void> Show(const Replacement& replacement) override {
        if (!std::exchange(entered_set_, true)) entered.set_value();
        if (gate.valid()) gate.wait();
        const std::lock_guard guard(lock);
        shows.push_back(replacement);
        return {};
    }
    void Hide() override {
        const std::lock_guard guard(lock);
        ++hides;
    }

    std::promise<void> entered;
    std::shared_future<void> gate;
    std::mutex lock;
    std::vector<Replacement> shows;
    int hides = 0;

private:
    bool entered_set_ = false;
};

inline std::vector<std::uint8_t> Bytes(std::size_t size, std::uint8_t seed) {
    std::vector<std::uint8_t> out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(seed + i * 13);
    return out;
}

inline LevelSnapshot Snapshot(std::vector<std::uint8_t> bytes, std::size_t pitch) {
    auto owned = std::make_shared<std::vector<std::uint8_t>>(std::move(bytes));
    return {owned, owned->data(), pitch};
}

inline RgbaImage Solid(std::uint32_t width, std::uint32_t height, std::uint8_t value) {
    return {width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4, value)};
}

class TextureOverrideTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ =
            std::filesystem::temp_directory_path() / ("nightcap-overrides-" + std::to_string(::getpid()) + "-" +
                                                      ::testing::UnitTest::GetInstance()->current_test_info()->name());
        packs_ = root_ / "textures";
        dumps_ = root_ / "dumps";
        std::filesystem::remove_all(root_);
        std::filesystem::create_directories(packs_);
    }
    void TearDown() override { std::filesystem::remove_all(root_); }

    OverrideKey KeyOf(const std::vector<std::uint8_t>& level, std::uint32_t width, std::uint32_t height) const {
        return {texture::HashBytes(level.data(), level.size()), width, height};
    }
    void AddOverride(const std::vector<std::uint8_t>& level, std::uint32_t width, std::uint32_t height,
                     const RgbaImage& png) {
        ASSERT_TRUE(texture::WritePng(packs_ / texture::OverrideFileName(KeyOf(level, width, height)), png));
    }

    std::filesystem::path root_;
    std::filesystem::path packs_;
    std::filesystem::path dumps_;
};

}
