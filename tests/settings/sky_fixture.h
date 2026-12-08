// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>
#include <minizip/zip.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "nightcap/settings/sky.h"
#include "support/scratch.h"

namespace nightcap::settings::sky_test {

namespace fs = std::filesystem;
using test_support::ReadFile;
using test_support::WriteFile;

inline constexpr std::array<const char*, 6> kFaceNames = {"bk", "dn", "ft", "lf", "rt", "up"};

inline std::string Be32(std::uint32_t v) {
    return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)};
}
inline std::string Le32(std::uint32_t v) {
    return {static_cast<char>(v), static_cast<char>(v >> 8), static_cast<char>(v >> 16), static_cast<char>(v >> 24)};
}
inline std::string Le16(std::uint32_t v) { return {static_cast<char>(v), static_cast<char>(v >> 8)}; }

inline std::string Png(std::uint32_t w, std::uint32_t h, std::string_view tag = "") {
    return std::string("\x89PNG\r\n\x1a\n", 8) + Be32(13) + "IHDR" + Be32(w) + Be32(h) + std::string(5, '\x08') +
           std::string(tag);
}
inline std::string Ktx(std::uint32_t w, std::uint32_t h, std::string_view tag = "") {
    return std::string("\xABKTX 11\xBB\r\n\x1a\n", 12) + Le32(0x04030201) + std::string(20, '\0') + Le32(w) + Le32(h) +
           std::string(tag);
}
inline std::string Ktx2() { return std::string("\xABKTX 20\xBB\r\n\x1a\n", 12) + std::string(40, '\0'); }
inline std::string Dds(std::uint32_t w, std::uint32_t h, std::string_view tag = "") {
    return "DDS " + Le32(124) + Le32(0) + Le32(h) + Le32(w) + std::string(24, '\0') + std::string(tag);
}
inline std::string Jpeg(std::uint32_t w, std::uint32_t h, std::string_view tag = "") {
    std::string out("\xFF\xD8\xFF\xE0", 4);
    out += std::string("\x00\x10JFIF\0\x01\x01\0\0\x01\0\x01\0\0", 16);
    out += std::string("\xFF\xC0\x00\x11\x08", 5) + Be32((h << 16) | w).substr(0, 4) + std::string(12, '\0');
    return out + std::string(tag);
}
inline std::string JpegWithoutSize() { return std::string("\xFF\xD8\xFF\xE0\x00\x04\0\0\xFF\xD9", 10); }
inline std::string WebpX(std::uint32_t w, std::uint32_t h) {
    const std::uint32_t a = w - 1;
    const std::uint32_t b = h - 1;
    return "RIFF" + Le32(30) + "WEBPVP8X" + Le32(10) + std::string(4, '\0') +
           std::string{static_cast<char>(a), static_cast<char>(a >> 8), static_cast<char>(a >> 16),
                       static_cast<char>(b), static_cast<char>(b >> 8), static_cast<char>(b >> 16)};
}
inline std::string WebpLossy(std::uint32_t w, std::uint32_t h) {
    return "RIFF" + Le32(30) + "WEBPVP8 " + Le32(10) + std::string(3, '\0') + std::string("\x9D\x01\x2A", 3) + Le16(w) +
           Le16(h);
}
inline std::string WebpLossless(std::uint32_t w, std::uint32_t h) {
    return "RIFF" + Le32(30) + "WEBPVP8L" + Le32(10) + "\x2F" + Le32((w - 1) | ((h - 1) << 14));
}

inline void MakePack(const fs::path& folder, std::string_view prefix = "sky512", std::string_view tag = "a",
                     std::string_view ext = ".png") {
    for (const char* face : kFaceNames) {
        WriteFile(folder / (std::string(prefix) + "_" + face + std::string(ext)),
                  Png(512, 512, std::string(tag) + face));
    }
}

struct ZipItem {
    std::string name;
    std::string content;
};

inline void WriteZip(const fs::path& archive, const std::vector<ZipItem>& items) {
    fs::create_directories(archive.parent_path());
    zipFile zip = zipOpen64(archive.c_str(), 0);
    for (const ZipItem& item : items) {
        zip_fileinfo info{};
        info.external_fa = 0100644U << 16;
        zipOpenNewFileInZip64(zip, item.name.c_str(), &info, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED,
                              Z_DEFAULT_COMPRESSION, 1);
        zipWriteInFileInZip(zip, item.content.data(), static_cast<unsigned>(item.content.size()));
        zipCloseFileInZip(zip);
    }
    zipClose(zip, nullptr);
}

inline std::vector<ZipItem> PackItems(std::string_view folder, std::string_view tag) {
    std::vector<ZipItem> items;
    for (const char* face : kFaceNames) {
        items.push_back({std::string(folder) + "sky512_" + face + ".png", Png(256, 256, std::string(tag) + face)});
    }
    return items;
}

class SkyTest : public ::testing::Test {
protected:
    SkyPaths paths() const { return {scratch_.path() / "overlay", scratch_.path() / "skies", {}}; }
    fs::path sky() const { return SkyFolder(paths().asset_overlay); }
    fs::path src() const { return scratch_.path() / "src"; }
    fs::path face(std::string_view kind, const char* name) const {
        return sky() / (std::string(kind) + "_" + name + ".tex");
    }
    SkyStore store(runtime::CommitFault fault = {}) const { return SkyStore(paths(), std::move(fault)); }

    void Library(std::string_view name, std::string_view tag) {
        MakePack(paths().library / std::string(name), "sky512", tag);
    }

    InstalledSky Installed() const {
        Result<InstalledSky> got = store().Installed();
        EXPECT_TRUE(got.has_value()) << got.error().message;
        return got.value_or(InstalledSky{});
    }

    std::vector<std::string> Names() const { return store().List().value_or(std::vector<std::string>{}); }

    std::size_t TexCount() const {
        std::size_t count = 0;
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(sky(), error)) count += entry.path().extension() == ".tex";
        return count;
    }

    test_support::ScratchDir scratch_;
};

}
