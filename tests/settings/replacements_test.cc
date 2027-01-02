// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include "nightcap/settings/replacements.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;

std::string Png(unsigned width, unsigned height) {
    std::string bytes("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR", 16);
    for (unsigned value : {width, height}) {
        for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<char>((value >> shift) & 0xff));
    }
    return bytes + std::string("\x08\x06\0\0\0", 5) + std::string(64, '\0') +
           std::string("\0\0\0\0IEND\xae\x42\x60\x82", 12);
}

std::string OggWith(std::string_view codec_header) {
    std::string page("OggS\0\x02", 6);
    page.append(22, '\0');
    page.append(codec_header);
    return page + std::string(64, '\0');
}

// MPEG-1 Layer III frame header, then padding.
const std::string kMp3Frame = std::string("\xff\xfb\x90\x64", 4) + std::string(64, '\0');
// ADTS AAC: the same sync bits with layer 00.
const std::string kAdts = std::string("\xff\xf1\x50\x80", 4) + std::string(64, '\0');

std::string Id3Then(const std::string& audio, unsigned tag_size) {
    std::string tag("ID3\x04\0\0", 6);
    for (int shift = 21; shift >= 0; shift -= 7) tag.push_back(static_cast<char>((tag_size >> shift) & 0x7f));
    return tag + std::string(tag_size, '\0') + audio;
}

const ReplacementSlot& Slot(std::string_view id) {
    const ReplacementSlot* slot = FindReplacementSlot(id);
    EXPECT_NE(slot, nullptr) << id;
    return *slot;
}

struct ReplacementsTest : ::testing::Test {
    test_support::ScratchDir scratch;
    fs::path store = scratch.path() / "replacements";

    fs::path Write(std::string_view name, const std::string& bytes) {
        const fs::path file = scratch.path() / "picked" / name;
        test_support::WriteFile(file, bytes);
        return file;
    }
    std::string Refusal(std::string_view slot, std::string_view name, const std::string& bytes) {
        Result<fs::path> installed = InstallReplacement(store, Slot(slot), Write(name, bytes));
        return installed ? std::string("accepted") : installed.error().message;
    }
};

TEST(ReplacementSlotsTest, CoverFourCursorsAndEightSoundsWithUniqueIds) {
    std::set<std::string_view> ids;
    int cursors = 0;
    int sounds = 0;
    for (const ReplacementSlot& slot : ReplacementSlots()) {
        EXPECT_TRUE(ids.insert(slot.id).second) << slot.id;
        EXPECT_FALSE(slot.stock_names.empty()) << slot.id;
        (slot.kind == ReplacementKind::kCursor ? cursors : sounds)++;
    }
    EXPECT_EQ(cursors, 4);
    EXPECT_EQ(sounds, 8);
    EXPECT_EQ(Slot("arrow").stock_names.front(), "ArrowFarCursor.png");
    EXPECT_EQ(Slot("pointer").stock_names.front(), "ArrowCursor.png");
    EXPECT_EQ(FindReplacementSlot("nope"), nullptr);
}

TEST_F(ReplacementsTest, CursorMustBeAPngOfCursorSize) {
    EXPECT_EQ(Refusal("arrow", "arrow.png", Png(64, 64)), "accepted");
    EXPECT_EQ(Refusal("arrow", "photo.png", std::string("\xff\xd8\xff\xe0", 4) + std::string(64, '\0')),
              "photo.png is not a PNG image.");
    EXPECT_EQ(Refusal("arrow", "huge.png", Png(1024, 512)), "huge.png is 1024×512. A cursor can be at most 256×256.");
    const std::string whole = Png(64, 64);
    EXPECT_EQ(Refusal("arrow", "half.png", whole.substr(0, whole.size() - 20)), "half.png is cut off or damaged.");
}

TEST_F(ReplacementsTest, SoundIsCheckedByContentNotName) {
    EXPECT_EQ(Refusal("death", "oof.ogg", OggWith("\x01vorbis")), "accepted");
    EXPECT_EQ(Refusal("death", "beep.wav", std::string("RIFF\0\0\0\0WAVEfmt ", 16) + std::string(64, '\0')),
              "accepted");
    EXPECT_EQ(Refusal("jump", "jump.mp3", kMp3Frame), "accepted");
    EXPECT_EQ(Refusal("jump", "tagged.mp3", Id3Then(kMp3Frame, 300)), "accepted");
    EXPECT_EQ(Refusal("jump", "renamed.ogg", kMp3Frame), "accepted");
    EXPECT_EQ(Refusal("jump", "two-tags.mp3", Id3Then(Id3Then(kMp3Frame, 20), 30)), "accepted");
    EXPECT_EQ(Refusal("jump", "junk.mp3", Id3Then("junk" + kMp3Frame, 30)), "accepted");
}

TEST_F(ReplacementsTest, AacIsRefusedEvenBehindAnMp3NameOrTag) {
    const std::string aac = "is AAC, which Roblox can't play. Convert it to OGG or MP3.";
    EXPECT_EQ(Refusal("jump", "song.mp3", kAdts), "song.mp3 " + aac);
    EXPECT_EQ(Refusal("jump", "tagged.mp3", Id3Then(kAdts, 40)), "tagged.mp3 " + aac);
    EXPECT_EQ(Refusal("jump", "two-tags.mp3", Id3Then(Id3Then(kAdts, 20), 30)), "two-tags.mp3 " + aac);
    EXPECT_EQ(Refusal("jump", "voice.m4a",
                      std::string("\0\0\0\x20"
                                  "ftypM4A ",
                                  12) +
                          std::string(64, '\0')),
              "voice.m4a " + aac);
}

TEST_F(ReplacementsTest, SoundRefusesWhatRobloxCannotDecode) {
    EXPECT_EQ(Refusal("death", "voice.opus", OggWith("OpusHead")),
              "voice.opus is an Ogg file without Vorbis audio. Convert it to OGG Vorbis or MP3.");
    EXPECT_EQ(Refusal("death", "notes.txt", std::string(80, 'x')), "notes.txt is not an OGG, MP3 or WAV sound.");
    EXPECT_EQ(Refusal("death", "tiny.mp3", "ID3"), "tiny.mp3 is not an OGG, MP3 or WAV sound.");
    EXPECT_EQ(Refusal("death", "silent.mp3", Id3Then(std::string(64, '\0'), 30)),
              "silent.mp3 is not an OGG, MP3 or WAV sound.");
    Result<fs::path> missing = InstallReplacement(store, Slot("death"), scratch.path() / "gone.ogg");
    EXPECT_EQ(missing ? std::string() : missing.error().message, "Nightcap can't read gone.ogg.");
    EXPECT_EQ(Refusal("death", "big.mp3", kMp3Frame + std::string(9 << 20, '\0')), "big.mp3 is larger than 8 MiB.");
}

TEST_F(ReplacementsTest, PickReplacesThePreviousOneAndRemoveGoesBackToRoblox) {
    const ReplacementSlot& death = Slot("death");
    EXPECT_FALSE(CurrentReplacement(store, death));
    ASSERT_TRUE(InstallReplacement(store, death, Write("first.ogg", OggWith("\x01vorbis"))));
    Result<fs::path> second = InstallReplacement(store, death, Write("classic-oof.mp3", kMp3Frame));
    ASSERT_TRUE(second) << second.error().message;
    EXPECT_EQ(second->filename(), "classic-oof.mp3");
    EXPECT_EQ(CurrentReplacement(store, death), *second);
    EXPECT_EQ(std::distance(fs::directory_iterator(store / "death"), fs::directory_iterator()), 1);

    EXPECT_FALSE(InstallReplacement(store, death, Write("bad.mp3", kAdts)));
    EXPECT_EQ(CurrentReplacement(store, death), *second);

    ASSERT_TRUE(RemoveReplacement(store, death));
    EXPECT_FALSE(CurrentReplacement(store, death));
    EXPECT_TRUE(RemoveReplacement(store, death));
}

TEST_F(ReplacementsTest, AHiddenFileNameIsStillFoundOncePicked) {
    const ReplacementSlot& jump = Slot("jump");
    ASSERT_TRUE(InstallReplacement(store, jump, Write("first.mp3", kMp3Frame)));
    Result<fs::path> hidden = InstallReplacement(store, jump, Write(".hidden.mp3", kMp3Frame));
    ASSERT_TRUE(hidden) << hidden.error().message;
    EXPECT_EQ(hidden->filename(), "hidden.mp3");
    EXPECT_EQ(CurrentReplacement(store, jump), *hidden);
}

TEST_F(ReplacementsTest, PlanMapsEveryStockName) {
    const fs::path resources = scratch.path() / "Resources";
    ASSERT_TRUE(InstallReplacement(store, Slot("arrow"), Write("arrow.png", Png(32, 32))));
    ASSERT_TRUE(InstallReplacement(store, Slot("death"), Write("oof.ogg", OggWith("\x01vorbis"))));
    const fs::path arrow = *CurrentReplacement(store, Slot("arrow"));
    const fs::path death = *CurrentReplacement(store, Slot("death"));

    const auto has = [](const std::vector<ReplacementOverlay>& plan, const fs::path& guest, const fs::path& host) {
        return std::ranges::any_of(plan,
                                   [&](const ReplacementOverlay& o) { return o.guest == guest && o.host == host; });
    };
    const std::vector<ReplacementOverlay> plan = PlanReplacementOverlays(store, resources);
    EXPECT_TRUE(has(plan, resources / "content/textures/ArrowFarCursor.png", arrow));
    EXPECT_TRUE(has(plan, resources / "content/textures/Cursors/KeyboardMouse/ArrowFarCursor.png", arrow));
    EXPECT_TRUE(has(plan, resources / "PlatformContent/pc/textures/Cursors/KeyboardMouse/ArrowFarCursor.png", arrow));
    EXPECT_TRUE(has(plan, resources / "content/sounds/oof.ogg", death));
    EXPECT_TRUE(has(plan, resources / "content/sounds/ouch.ogg", death));
    EXPECT_FALSE(std::ranges::any_of(plan, [](const ReplacementOverlay& o) {
        return o.guest.filename() == "ArrowCursor.png" || o.guest.filename() == "action_jump.mp3";
    }));
}

TEST_F(ReplacementsTest, AShiftLockPickStandsInForTheClientsCrosshair) {
    const ReplacementSlot* slot = FindReplacementSlot("shift_lock");
    ASSERT_NE(slot, nullptr);
    ASSERT_TRUE(InstallReplacement(store, *slot, Write("dot.png", Png(32, 32))));
    const std::vector<ReplacementOverlay> plan = PlanReplacementOverlays(store, scratch.path());
    const fs::path stock = scratch.path() / "content/textures/MouseLockedCursor.png";
    EXPECT_TRUE(std::ranges::any_of(plan, [&](const ReplacementOverlay& at) { return at.guest == stock; }));
}

// Settings can change a pick while the game runs; the game loads sounds late, so it must keep its own.
TEST_F(ReplacementsTest, AHeldPlanStillReadsThePickAfterSettingsReplacesIt) {
    const std::string first = OggWith("\x01vorbis") + "first";
    ASSERT_TRUE(InstallReplacement(store, Slot("death"), Write("a.ogg", first)));
    ASSERT_TRUE(InstallReplacement(store, Slot("arrow"), Write("arrow.png", Png(32, 32))));
    const std::vector<ReplacementOverlay> held =
        HoldReplacementOverlays(PlanReplacementOverlays(store, scratch.path()));
    ASSERT_FALSE(held.empty());

    ASSERT_TRUE(InstallReplacement(store, Slot("death"), Write("b.ogg", OggWith("\x01vorbis") + "second")));
    ASSERT_TRUE(RemoveReplacement(store, Slot("arrow")));
    for (const ReplacementOverlay& overlay : held) {
        std::ifstream in(overlay.host, std::ios::binary);
        ASSERT_TRUE(in) << overlay.guest;
        const std::string bytes{std::istreambuf_iterator<char>(in), {}};
        EXPECT_EQ(bytes, overlay.guest.extension() == ".png" ? Png(32, 32) : first) << overlay.guest;
    }
}

}
}
