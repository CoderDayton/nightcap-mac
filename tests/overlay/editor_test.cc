// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/editor.h"

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <thread>

#include "support/scratch.h"

namespace nightcap::overlay {
namespace {

constexpr std::uint32_t kF8 = 65, kInsert = 73, kEsc = 41, kW = 26;
using Kind = PointerInput::Kind;

std::shared_ptr<const graphics::OverlayBitmap> Bitmap(std::uint32_t width, std::uint32_t height) {
    auto bitmap = std::make_shared<graphics::OverlayBitmap>();
    bitmap->id = 1;
    bitmap->width = width;
    bitmap->height = height;
    bitmap->rgba.assign(std::size_t{width} * height * 4, 255);
    return bitmap;
}

class EditorTest : public ::testing::Test {
protected:
    void SetUp() override {
        editor_.SetKey(kF8);
        stack_->NoteView(1000, 600, 1.0F);
        const ItemLayer stats{Item::kStats, {Bitmap(100, 40), 24, 536, 1.0F}};
        stack_->Show({&stats, 1});
        stack_->SetBase(Item::kStats, "bottom_left");
    }
    void TearDown() override {
        editor_.Close();
        overlay_.reset();
        graphics::SetOverlaySource(nullptr);
    }

    bool Down(std::uint32_t code) { return editor_.OnKey({.scancode = code, .pressed = true}); }
    bool Up(std::uint32_t code) { return editor_.OnKey({.scancode = code}); }
    void Open() {
        Down(kF8);
        Up(kF8);
        stack_->NoteView(1000, 600, 1.0F);
    }
    void Mouse(Kind kind, float x, float y, bool left = true) {
        editor_.OnPointer({.kind = kind, .left = left, .x = x / 1000.0F, .y = y / 600.0F});
    }
    void Shift(bool held) { editor_.OnKey({.scancode = 225, .pressed = held, .shift = held}); }
    void ShiftMove(float x, float y) {
        editor_.OnPointer({.left = true, .shift = true, .x = x / 1000.0F, .y = y / 600.0F});
    }
    Rect Stats() const { return stack_->Where(Item::kStats).value_or(Rect{}); }

    test_support::ScratchDir scratch_;
    std::filesystem::path file_ = scratch_.path() / "overlay.json";
    std::shared_ptr<Stack> stack_ = Stack::Create(file_);
    std::unique_ptr<Stack::Attachment> overlay_ = stack_->Attach([] {});
    bool nothing_on_ = false;
    std::uint32_t key_shown_ = 0;
    // A 200 by 50 bar, so at 400,275 in this view, and an X at 950,16.
    Editor editor_{stack_, [this](const EditBarLook& look) {
                       nothing_on_ = look.nothing_on;
                       key_shown_ = look.key;
                       return EditBar{Bitmap(200, 50), {10, 10, 80, 30}, {110, 10, 80, 30}, Bitmap(34, 56)};
                   }};
};

TEST_F(EditorTest, TheKeyOpensAndClosesItAndTheGameSeesNeither) {
    EXPECT_FALSE(Down(kW));
    EXPECT_TRUE(Down(kF8));
    EXPECT_TRUE(editor_.open());
    EXPECT_TRUE(Up(kF8));
    EXPECT_TRUE(Down(kW));
    EXPECT_TRUE(Down(kF8));
    EXPECT_FALSE(editor_.open());
    EXPECT_TRUE(Up(kF8));
    EXPECT_FALSE(Up(kF8));
    Open();
    EXPECT_TRUE(Down(kEsc));
    EXPECT_FALSE(editor_.open());
    EXPECT_TRUE(Up(kEsc));
    EXPECT_FALSE(Down(kEsc));
}

TEST_F(EditorTest, ATextBoxKeepsTheKeysItUses) {
    editor_.SetKey(kInsert);
    EXPECT_FALSE(editor_.OnKey({.scancode = kInsert, .pressed = true, .typing = true}));
    EXPECT_TRUE(editor_.OnKey({.scancode = kInsert, .pressed = true}));
    editor_.Close();
    editor_.SetKey(kF8);
    EXPECT_TRUE(editor_.OnKey({.scancode = kF8, .pressed = true, .typing = true}));
    editor_.Close();
    EXPECT_FALSE(editor_.OnKey({.scancode = kF8, .pressed = true, .modified = true}));
    editor_.SetKey(0);
    EXPECT_FALSE(Down(kF8));
    EXPECT_FALSE(editor_.OnKey({.scancode = 0, .pressed = true}));
}

TEST_F(EditorTest, DraggingMovesAnItemAndSavesItWhenDropped) {
    Open();
    Mouse(Kind::kPress, 30, 540);
    Mouse(Kind::kMove, 206, 154);
    EXPECT_EQ(Stats(), (Rect{200, 150, 100, 40}));
    stack_->FinishSaving();
    EXPECT_FALSE(std::filesystem::exists(file_));
    Mouse(Kind::kRelease, 206, 154);
    Mouse(Kind::kMove, 700, 400, false);
    EXPECT_EQ(Stats(), (Rect{200, 150, 100, 40}));

    stack_->FinishSaving();
    const auto again = Stack::Create(file_);
    again->NoteView(1000, 600, 1.0F);
    again->SetBase(Item::kStats, "bottom_left");
    const ItemLayer stats{Item::kStats, {Bitmap(100, 40), 24, 536, 1.0F}};
    again->Show({&stats, 1});
    EXPECT_EQ(again->Where(Item::kStats), (Rect{200, 150, 100, 40}));
    again->SetBase(Item::kStats, "top_right");
    EXPECT_EQ(again->Where(Item::kStats), (Rect{24, 536, 100, 40}));
}

TEST_F(EditorTest, SnapsToTheMiddleAndTheMarginsAndStaysInside) {
    Open();
    Mouse(Kind::kPress, 24, 536);
    Mouse(Kind::kMove, 455, 150);
    EXPECT_EQ(Stats().x, 450);
    EXPECT_NE(stack_->Frame()->layers[kFirstGuideLayer].bitmap, nullptr);
    EXPECT_EQ(stack_->Frame()->layers[kFirstGuideLayer + 1].bitmap, nullptr);
    Mouse(Kind::kMove, 30, 150);
    EXPECT_EQ(Stats().x, 24);
    EXPECT_EQ(stack_->Frame()->layers[kFirstGuideLayer].bitmap, nullptr);
    Mouse(Kind::kMove, 2000, -90);
    EXPECT_EQ(Stats(), (Rect{900, 0, 100, 40}));
}

TEST_F(EditorTest, ShiftSnapsToTheGridAndSwitchesMidDrag) {
    Open();
    Mouse(Kind::kPress, 24, 536);
    Mouse(Kind::kMove, 207, 150);
    EXPECT_EQ(Stats().x, 207);
    Shift(true);
    // Lines at 500 - 12 * 24 = 212 and 300 - 6 * 24 = 156.
    EXPECT_EQ(Stats(), (Rect{212, 156, 100, 40}));
    ShiftMove(843, 150);
    EXPECT_EQ(Stats().x + 100, 500 + 18 * 24) << "the right edge lines up on the right";
    ShiftMove(446, 283);
    EXPECT_EQ(Stats(), (Rect{450, 280, 100, 40})) << "the middle is on the grid";
    Shift(false);
    Mouse(Kind::kMove, 207, 150);
    EXPECT_EQ(Stats().x, 207);
}

TEST_F(EditorTest, TheBorderGrowsFromHoverToDragAndGoesWithThePointer) {
    const std::size_t slot = kFirstBorderLayer + static_cast<std::size_t>(Item::kStats);
    const auto border = [&] { return stack_->Frame()->layers[slot]; };
    const auto settle = [&](const auto& done) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!done() && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            stack_->NoteView(1000, 600, 1.0F);
        }
        return done();
    };
    Open();
    Mouse(Kind::kMove, 300, 300, false);
    stack_->NoteView(1000, 600, 1.0F);
    EXPECT_EQ(border().bitmap, nullptr);
    const auto hovered = [&] { return border().bitmap != nullptr && border().bitmap->width == 106; };
    Mouse(Kind::kMove, 60, 550, false);
    EXPECT_TRUE(settle([&] { return hovered() && border().opacity > 0.54F; }));
    EXPECT_LT(border().opacity, 0.56F);
    Mouse(Kind::kPress, 60, 550);
    // Three pixels, and one for the soft edge.
    EXPECT_TRUE(settle([&] { return border().bitmap != nullptr && border().bitmap->width == 108; }));
    EXPECT_TRUE(settle([&] { return border().x == 20; }));
    Mouse(Kind::kRelease, 60, 550);
    EXPECT_TRUE(settle([&] { return hovered() && border().opacity < 0.56F; }));
    Mouse(Kind::kMove, 300, 300, false);
    EXPECT_TRUE(settle([&] { return border().bitmap == nullptr; }));
    const auto still = stack_->Frame();
    stack_->NoteView(1000, 600, 1.0F);
    stack_->NoteView(1000, 600, 1.0F);
    EXPECT_EQ(stack_->Frame(), still);
}

TEST_F(EditorTest, AReleaseTheWindowNeverSawEndsTheDrag) {
    Open();
    Mouse(Kind::kPress, 30, 540);
    Mouse(Kind::kMove, 206, 154);
    Mouse(Kind::kMove, 600, 154, false);
    EXPECT_EQ(Stats().x, 200);
    stack_->FinishSaving();
    EXPECT_TRUE(std::filesystem::exists(file_));
}

TEST_F(EditorTest, AnItemDroppedUnderTheBarCanBeDraggedOut) {
    Open();
    Mouse(Kind::kPress, 24, 536);
    Mouse(Kind::kMove, 450, 280);
    Mouse(Kind::kRelease, 450, 280);
    ASSERT_EQ(Stats(), (Rect{450, 280, 100, 40}));
    Mouse(Kind::kPress, 500, 300);
    Mouse(Kind::kMove, 250, 170);
    EXPECT_EQ(Stats(), (Rect{200, 150, 100, 40}));
}

TEST_F(EditorTest, ResetPutsEverythingBackAndDoneCloses) {
    Open();
    Mouse(Kind::kPress, 30, 540);
    Mouse(Kind::kMove, 206, 154);
    Mouse(Kind::kRelease, 206, 154);
    Mouse(Kind::kPress, 420, 295);
    EXPECT_TRUE(stack_->moved(Item::kStats));
    Mouse(Kind::kRelease, 420, 295);
    EXPECT_EQ(Stats(), (Rect{24, 536, 100, 40}));
    Mouse(Kind::kPress, 420, 295);
    Mouse(Kind::kRelease, 520, 295);
    EXPECT_TRUE(editor_.open());
    Mouse(Kind::kPress, 520, 295);
    Mouse(Kind::kRelease, 520, 295);
    EXPECT_FALSE(editor_.open());
    EXPECT_EQ(stack_->Frame()->count, kFirstBorderLayer);
}

TEST_F(EditorTest, ItemsTurnSolidWhileItIsOpenAndGoBackAfter) {
    const auto solid = Bitmap(100, 40);
    const ItemLayer stats{Item::kStats, {Bitmap(100, 40), 24, 536, 1.0F}, 20.0F, solid};
    stack_->Show({&stats, 1});
    const auto backing = [&] {
        return stack_->Frame()->layers[kFirstSolidLayer + static_cast<std::size_t>(Item::kStats)];
    };
    const auto settle = [&](const auto& done) {
        bool between = false;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!done() && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            stack_->NoteView(1000, 600, 1.0F);
            between = between || (backing().opacity > 0.1F && backing().opacity < 0.9F);
        }
        return done() && between;
    };
    EXPECT_EQ(backing().bitmap, nullptr);
    Open();
    EXPECT_TRUE(settle([&] { return backing().bitmap == solid && backing().opacity == 1.0F; }));
    EXPECT_EQ(backing().x, 24);
    editor_.Close();
    EXPECT_EQ(backing().bitmap, solid) << "it fades out rather than vanishing";
    EXPECT_TRUE(settle([&] { return backing().bitmap == nullptr; }));
    const auto still = stack_->Frame();
    stack_->NoteView(1000, 600, 1.0F);
    stack_->NoteView(1000, 600, 1.0F);
    EXPECT_EQ(stack_->Frame(), still);
}

TEST_F(EditorTest, TheXInTheCornerClosesItAndStaysClickableOverAnItem) {
    Open();
    EXPECT_EQ(key_shown_, kF8);
    EXPECT_EQ(stack_->CloseRect(), (Rect{950, 16, 34, 56}));
    Mouse(Kind::kPress, 30, 540);
    Mouse(Kind::kMove, 890, 24);
    Mouse(Kind::kRelease, 890, 24);
    const Rect under = Stats();
    ASSERT_TRUE(under.Contains(960, 40));
    Mouse(Kind::kPress, 960, 40);
    Mouse(Kind::kMove, 700, 300);
    EXPECT_EQ(Stats(), under);
    Mouse(Kind::kRelease, 700, 300);
    EXPECT_TRUE(editor_.open());
    Mouse(Kind::kPress, 960, 40);
    Mouse(Kind::kRelease, 960, 40);
    EXPECT_FALSE(editor_.open());
    EXPECT_EQ(stack_->CloseRect(), std::nullopt);
}

TEST_F(EditorTest, OpensWithNothingSwitchedOn) {
    const ItemLayer none{Item::kStats, {}};
    stack_->Show({&none, 1});
    overlay_.reset();
    EXPECT_EQ(graphics::CurrentOverlaySource(), nullptr);
    Open();
    EXPECT_TRUE(nothing_on_);
    ASSERT_NE(stack_->Frame(), nullptr);
    EXPECT_EQ(stack_->Frame()->layers[0].width, 1000U);
    editor_.Close();
    EXPECT_EQ(graphics::CurrentOverlaySource(), nullptr);
    EXPECT_EQ(stack_->Frame(), nullptr);
}

}
}
