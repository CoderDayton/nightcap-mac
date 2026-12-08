// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Hand-built images that are broken in one specific way. The parser has to
// reject each with an error, never read out of bounds.

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "nightcap/macho/exports.h"
#include "nightcap/macho/fixups.h"
#include "nightcap/macho/image.h"

namespace nightcap::macho {
namespace {

class ImageBuilder {
public:
    ImageBuilder() { bytes_.resize(32); }

    ImageBuilder& header(std::uint32_t magic, std::uint32_t ncmds, std::uint32_t sizeofcmds) {
        put32(0, magic);
        put32(4, static_cast<std::uint32_t>(CpuType::kX86_64));
        put32(8, 3);
        put32(12, static_cast<std::uint32_t>(FileType::kExecute));
        put32(16, ncmds);
        put32(20, sizeofcmds);
        return *this;
    }

    ImageBuilder& command(std::uint32_t cmd, std::uint32_t cmdsize, std::vector<std::byte> body) {
        const std::size_t at = bytes_.size();
        bytes_.resize(at + 8);
        put32(at, cmd);
        put32(at + 4, cmdsize);
        bytes_.insert(bytes_.end(), body.begin(), body.end());
        return *this;
    }

    ImageBuilder& pad_to(std::size_t size) {
        if (bytes_.size() < size) bytes_.resize(size);
        return *this;
    }

    void put32(std::size_t at, std::uint32_t v) {
        if (bytes_.size() < at + 4) bytes_.resize(at + 4);
        std::memcpy(bytes_.data() + at, &v, 4);
    }

    std::vector<std::byte>& bytes() { return bytes_; }

private:
    std::vector<std::byte> bytes_;
};

std::vector<std::byte> zeros(std::size_t n) { return std::vector<std::byte>(n); }

TEST(MachOMalformed, RejectsEmptyInput) { EXPECT_FALSE(parse_image({})); }

TEST(MachOMalformed, RejectsUnknownMagic) {
    ImageBuilder b;
    b.header(0x12345678, 0, 0);
    const Result<Image> image = parse_image(b.bytes());
    ASSERT_FALSE(image);
    EXPECT_NE(image.error().message.find("magic"), std::string::npos);
}

TEST(MachOMalformed, Rejects32BitImages) {
    ImageBuilder b;
    b.header(kMagic32, 0, 0);
    const Result<Image> image = parse_image(b.bytes());
    ASSERT_FALSE(image);
    EXPECT_NE(image.error().message.find("32-bit"), std::string::npos);
}

TEST(MachOMalformed, RejectsLoadCommandsPastEndOfFile) {
    ImageBuilder b;
    b.header(kMagic64, 1, 0x1000);
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsCommandSizeSmallerThanItsStructure) {
    ImageBuilder b;
    b.header(kMagic64, 1, 16);
    b.command(load_command::kSegment64, 16, zeros(8));
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsCommandRunningPastSizeofcmds) {
    ImageBuilder b;
    b.header(kMagic64, 2, 24);
    b.command(load_command::kUuid, 24, zeros(16));
    b.command(load_command::kUuid, 24, zeros(16));
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsSegmentWithMoreSectionsThanFit) {
    ImageBuilder b;
    std::vector<std::byte> body = zeros(64);
    const std::uint32_t nsects = 3;
    std::memcpy(body.data() + 56, &nsects, 4);
    b.header(kMagic64, 1, 72);
    b.command(load_command::kSegment64, 72, body);
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsDylibNameOffsetOutsideCommand) {
    ImageBuilder b;
    std::vector<std::byte> body = zeros(16);
    const std::uint32_t name_offset = 200;
    std::memcpy(body.data(), &name_offset, 4);
    b.header(kMagic64, 1, 24);
    b.command(load_command::kLoadDylib, 24, body);
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsUnterminatedDylibName) {
    ImageBuilder b;
    std::vector<std::byte> body(16, std::byte{'a'});
    const std::uint32_t name_offset = 24;
    std::memcpy(body.data(), &name_offset, 4);
    b.header(kMagic64, 1, 24);
    b.command(load_command::kLoadDylib, 24, body);
    EXPECT_FALSE(parse_image(b.bytes()));
}

TEST(MachOMalformed, RejectsDyldInfoRangeOutsideFile) {
    ImageBuilder b;
    std::vector<std::byte> body = zeros(40);
    const std::uint32_t bind_off = 0x10000, bind_size = 16;
    std::memcpy(body.data() + 8, &bind_off, 4);
    std::memcpy(body.data() + 12, &bind_size, 4);
    b.header(kMagic64, 1, 48);
    b.command(load_command::kDyldInfoOnly, 48, body);
    const Result<Image> image = parse_image(b.bytes());
    if (image) {
        EXPECT_FALSE(decode_binds(*image, BindKind::kRegular));
    }
}

TEST(MachOMalformed, RejectsBindToSegmentThatDoesNotExist) {
    ImageBuilder b;
    std::vector<std::byte> body = zeros(40);
    const std::uint32_t bind_off = 80, bind_size = 8;
    std::memcpy(body.data() + 8, &bind_off, 4);
    std::memcpy(body.data() + 12, &bind_size, 4);
    b.header(kMagic64, 1, 48);
    b.command(load_command::kDyldInfoOnly, 48, body);
    b.pad_to(80);
    const std::vector<std::byte> stream = {std::byte{0x11},  // ordinal 1
                                           std::byte{0x40}, std::byte{'_'},
                                           std::byte{'x'},  std::byte{0},     // symbol "_x"
                                           std::byte{0x72}, std::byte{0x00},  // segment 2, offset 0
                                           std::byte{0x90}};
    b.bytes().insert(b.bytes().end(), stream.begin(), stream.end());
    const Result<Image> image = parse_image(b.bytes());
    ASSERT_TRUE(image) << image.error().message;
    EXPECT_FALSE(decode_binds(*image, BindKind::kRegular));
}

TEST(MachOMalformed, RejectsExportTrieCycle) {
    // A trie whose root's only child edge points back at the root.
    ImageBuilder b;
    std::vector<std::byte> body = zeros(40);
    const std::uint32_t export_off = 80, export_size = 5;
    std::memcpy(body.data() + 32, &export_off, 4);
    std::memcpy(body.data() + 36, &export_size, 4);
    b.header(kMagic64, 1, 48);
    b.command(load_command::kDyldInfoOnly, 48, body);
    b.pad_to(80);
    const std::vector<std::byte> trie = {
        std::byte{0x00},                  // no terminal info
        std::byte{0x01},                  // one child
        std::byte{'a'}, std::byte{0x00},  // edge "a"
        std::byte{0x00}};                 // child at offset 0: the root again
    b.bytes().insert(b.bytes().end(), trie.begin(), trie.end());
    const Result<Image> image = parse_image(b.bytes());
    ASSERT_TRUE(image) << image.error().message;
    EXPECT_FALSE(decode_exports(*image));
}

TEST(MachOMalformed, RejectsAHeaderShorterThanItsReservedField) {
    ImageBuilder b;
    b.header(kMagic64, 0, 0);
    b.bytes().resize(28);
    EXPECT_FALSE(parse_image(b.bytes()));
}

// One readable 4 KiB segment and a fixup stream at the end of the file.
std::vector<std::byte> ImageWithStream(bool binds, const std::vector<std::byte>& stream) {
    ImageBuilder b;
    b.header(kMagic64, 2, 120);
    std::vector<std::byte> segment = zeros(64);
    std::memcpy(segment.data(), "__DATA", 6);
    const std::uint64_t vm_size = 0x1000;
    const std::uint32_t read_write = 3;
    std::memcpy(segment.data() + 24, &vm_size, 8);
    std::memcpy(segment.data() + 48, &read_write, 4);
    std::memcpy(segment.data() + 52, &read_write, 4);
    b.command(load_command::kSegment64, 72, segment);
    std::vector<std::byte> info = zeros(40);
    const std::uint32_t at = 152, size = static_cast<std::uint32_t>(stream.size());
    std::memcpy(info.data() + (binds ? 8 : 0), &at, 4);
    std::memcpy(info.data() + (binds ? 12 : 4), &size, 4);
    b.command(load_command::kDyldInfoOnly, 48, info);
    b.bytes().insert(b.bytes().end(), stream.begin(), stream.end());
    return b.bytes();
}

// 2^64 - 8 as ULEB128: a skip that cancels the pointer step, so the offset never moves.
void AppendWrappingCountAndSkip(std::vector<std::byte>& stream) {
    for (int round = 0; round < 2; ++round) {
        stream.push_back(std::byte{0xf8});
        stream.insert(stream.end(), 8, std::byte{0xff});
        stream.push_back(std::byte{0x01});
    }
}

TEST(MachOMalformed, RejectsARebaseRunThatWrapsInsideItsSegment) {
    std::vector<std::byte> stream = {
        std::byte{0x20}, std::byte{0x00},  // segment 0, offset 0
        std::byte{0x80}};
    AppendWrappingCountAndSkip(stream);
    const std::vector<std::byte> bytes = ImageWithStream(false, stream);
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    EXPECT_FALSE(decode_rebases(*image));
}

TEST(MachOMalformed, RejectsABindRunThatWrapsInsideItsSegment) {
    std::vector<std::byte> stream = {std::byte{0x11},                                                 // ordinal 1
                                     std::byte{0x40}, std::byte{'_'},  std::byte{'x'}, std::byte{0},  // "_x"
                                     std::byte{0x70}, std::byte{0x00}, std::byte{0xc0}};
    AppendWrappingCountAndSkip(stream);
    const std::vector<std::byte> bytes = ImageWithStream(true, stream);
    const Result<Image> image = parse_image(bytes);
    ASSERT_TRUE(image) << image.error().message;
    EXPECT_FALSE(decode_binds(*image, BindKind::kRegular));
}

TEST(MachOMalformed, RejectsTruncatedUniversalHeader) {
    std::vector<std::byte> bytes = {std::byte{0xca}, std::byte{0xfe}, std::byte{0xba}, std::byte{0xbe},
                                    std::byte{0},    std::byte{0},    std::byte{0},    std::byte{5}};
    EXPECT_FALSE(select_slice(bytes, CpuType::kX86_64));
}

}
}
