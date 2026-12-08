// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <string>
#include <vector>

#include "nightcap/update/zip_archive.h"
#include "update/core/progress.h"
#include "update/test_support.h"

namespace nightcap::update {
namespace {

using testing::TempDir;
using testing::WriteZip;
using testing::ZipItem;

TEST(ZipArchive, ListsAndExtracts) {
    TempDir dir;
    WriteZip(dir / "a.zip", {{"d/", "", false, false}, {"d/file.txt", "payload bytes", false, false}});
    auto entries = ListZipEntries(dir / "a.zip");
    ASSERT_TRUE(entries) << entries.error().message;
    ASSERT_EQ(entries->size(), 2u);
    EXPECT_TRUE((*entries)[0].directory);
    EXPECT_EQ((*entries)[1].uncompressed_size, 13u);
    auto extracted = ExtractZipEntry(dir / "a.zip", "d/file.txt", dir / "out" / "x" / "file.txt", 100);
    ASSERT_TRUE(extracted) << extracted.error().message;
    EXPECT_EQ(testing::ReadText(dir / "out" / "x" / "file.txt"), "payload bytes");
    struct stat info{};
    ASSERT_EQ(stat((dir / "out" / "x" / "file.txt").c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
}

TEST(ZipArchive, RejectsUnsafeNames) {
    TempDir dir;
    for (const char* name : {"../x", "/abs", "a\\b", "a//b", "a/../b", "./a"}) {
        WriteZip(dir / "bad.zip", {{name, "x", false, false}});
        auto entries = ListZipEntries(dir / "bad.zip");
        ASSERT_FALSE(entries) << name;
        EXPECT_NE(entries.error().message.find(name), std::string::npos) << entries.error().message;
        std::filesystem::remove(dir / "bad.zip");
    }
}

TEST(ZipArchive, RejectsSymlinkEntries) {
    TempDir dir;
    WriteZip(dir / "link.zip", {{"ok.txt", "x", false, false}, {"link", "target", true, false}});
    auto entries = ListZipEntries(dir / "link.zip");
    ASSERT_FALSE(entries);
    EXPECT_NE(entries.error().message.find("link"), std::string::npos);
}

TEST(ZipArchive, RejectsTooManyEntries) {
    TempDir dir;
    WriteZip(dir / "many.zip", {{"a", "1", false, false}, {"b", "2", false, false}, {"c", "3", false, false}});
    EXPECT_FALSE(ListZipEntries(dir / "many.zip", 2));
    EXPECT_TRUE(ListZipEntries(dir / "many.zip", 3));
}

TEST(ZipArchive, RejectsOversizedEntryAndRemovesPartialFile) {
    TempDir dir;
    WriteZip(dir / "big.zip", {{"big.bin", std::string(5000, 'z'), false, false}});
    auto extracted = ExtractZipEntry(dir / "big.zip", "big.bin", dir / "out.bin", 1000);
    ASSERT_FALSE(extracted);
    EXPECT_FALSE(std::filesystem::exists(dir / "out.bin"));
}

TEST(ZipArchive, CrcFailureRemovesPartialFile) {
    TempDir dir;
    const std::string content = "UNIQUE-CONTENT-FOR-CRC-TEST";
    WriteZip(dir / "crc.zip", {{"f.txt", content, false, true}});
    std::string bytes = testing::ReadText(dir / "crc.zip");
    const std::size_t at = bytes.find(content);
    ASSERT_NE(at, std::string::npos);
    bytes[at] = 'X';
    testing::WriteText(dir / "crc.zip", bytes);
    auto extracted = ExtractZipEntry(dir / "crc.zip", "f.txt", dir / "f.txt", 1000);
    ASSERT_FALSE(extracted);
    EXPECT_NE(extracted.error().message.find("checksum"), std::string::npos) << extracted.error().message;
    EXPECT_FALSE(std::filesystem::exists(dir / "f.txt"));
}

TEST(ZipArchive, ExtractRefusesDirectoriesAndMissingEntries) {
    TempDir dir;
    WriteZip(dir / "a.zip", {{"d/", "", false, false}, {"d/f", "x", false, false}});
    EXPECT_FALSE(ExtractZipEntry(dir / "a.zip", "d/", dir / "o1", 10));
    EXPECT_FALSE(ExtractZipEntry(dir / "a.zip", "missing", dir / "o2", 10));
}

TEST(ZipArchive, SafePathTable) {
    EXPECT_TRUE(IsSafeArchivePath("a"));
    EXPECT_TRUE(IsSafeArchivePath("a/b.txt"));
    EXPECT_TRUE(IsSafeArchivePath("dir/"));
    EXPECT_FALSE(IsSafeArchivePath(""));
    EXPECT_FALSE(IsSafeArchivePath("/a"));
    EXPECT_FALSE(IsSafeArchivePath("a/../b"));
    EXPECT_FALSE(IsSafeArchivePath(".."));
    EXPECT_FALSE(IsSafeArchivePath("a//b"));
    EXPECT_FALSE(IsSafeArchivePath("a\\b"));
    EXPECT_FALSE(IsSafeArchivePath(std::string_view("a\0b", 3)));
    EXPECT_FALSE(IsSafeArchivePath("a/./b"));
}

TEST(Progress, DownloadSendsTextThenPercentAtMostFourTimesASecond) {
    int pair[2];
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair), 0);
    Progress progress(pair[0]);
    for (int i = 0; i < 50; ++i) progress.Download("Roblox", static_cast<std::uint64_t>(i) << 20, 100ULL << 20);
    char buffer[8192];
    std::vector<std::string> packets;
    while (true) {
        const ssize_t count = recv(pair[1], buffer, sizeof(buffer), MSG_DONTWAIT);
        if (count <= 0) break;
        packets.emplace_back(buffer, static_cast<std::size_t>(count));
    }
    ASSERT_EQ(packets.size(), 2u);
    EXPECT_EQ(packets[0].front(), 'P');
    EXPECT_EQ(packets[1], "%0");
    progress.Download("Roblox", 1 << 20, 0);
    EXPECT_LT(recv(pair[1], buffer, sizeof(buffer), MSG_DONTWAIT), 0);
    close(pair[0]);
    close(pair[1]);
}

TEST(Progress, PacketsStartWithPAndStayBounded) {
    int pair[2];
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair), 0);
    Progress progress(pair[0]);
    progress.Send("Checking Roblox...");
    progress.Send(std::string(10000, 'x'));
    progress.Download("Roblox", 5 << 20, 50 << 20);
    progress.Download("Roblox", 6 << 20, 50 << 20);
    char buffer[8192];
    int packets = 0;
    while (true) {
        const ssize_t count = recv(pair[1], buffer, sizeof(buffer), MSG_DONTWAIT);
        if (count <= 0) break;
        ++packets;
        EXPECT_TRUE(buffer[0] == 'P' || buffer[0] == '%');
        EXPECT_LE(count, 4095);
    }
    EXPECT_EQ(packets, 4);
    close(pair[0]);
    close(pair[1]);
}

TEST(Progress, DownloadTextShape) {
    EXPECT_EQ(FormatDownloadProgress("Roblox", 5 << 20, 50 << 20, 2.5 * 1024 * 1024),
              "Downloading Roblox... 5 of 50 MiB at 2.5 MiB/s");
    EXPECT_EQ(FormatDownloadProgress("Roblox", 1 << 20, 0, 300 * 1024), "Downloading Roblox... 1 MiB at 300 KiB/s");
}

}  // namespace
}  // namespace nightcap::update
