// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/editor.h"

#include <gtest/gtest.h>

#include <memory>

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
        editor_.OnPointer({kind, left, x / 1000.0F, y / 600.0F});
    }
    Rect Stats() const { return stack_->Where(Item::kStats).value_or(Rect{}); }

    test_support::ScratchDir scratch_;
    std::filesystem::path file_ = scratch_.path() / "overlay.json";
    std::shared_ptr<Stack> stack_ = Stack::Create(file_);
    std::unique_ptr<Stack::Attachment> overlay_ = stack_->Attach([] {});
    bool nothing_on_ = false;
    // A 200 by 50 bar, so at 400,275 in this view.
    Editor editor_{stack_, [this](const EditBarLook& look) {
                       nothing_on_ = look.nothing_on;
                       return EditBar{Bitmap(200, 50), {10, 10, 80, 30}, {110, 10, 80, 30}};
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
    EXPECT_EQ(stack_->Frame()->count, kFirstOutlineLayer);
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
