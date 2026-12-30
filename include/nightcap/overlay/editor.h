// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

#include "nightcap/overlay/stack.h"

namespace nightcap::overlay {

enum class BarButton : std::uint8_t { kNone, kReset, kDone, kClose };

struct EditBar {
    std::shared_ptr<const graphics::OverlayBitmap> bitmap;
    Rect reset;
    Rect done;
    std::shared_ptr<const graphics::OverlayBitmap> close;  // the X in the corner
};

struct EditBarLook {
    float scale = 1.0F;
    BarButton hot = BarButton::kNone;
    bool nothing_on = false;
    std::uint32_t key = 0;  // the scancode that closes it, named under the X
};

using EditBarPainter = std::function<EditBar(const EditBarLook&)>;

struct KeyInput {
    std::uint32_t scancode = 0;  // as SDL numbers them; 0 is none
    bool pressed = false;
    bool repeat = false;
    bool modified = false;
    bool typing = false;
    bool shift = false;
    float scale = 1.0F;
};

struct PointerInput {
    enum class Kind : std::uint8_t { kMove, kPress, kRelease };
    Kind kind = Kind::kMove;
    bool left = false;
    bool shift = false;
    float x = 0.0F;  // 0 to 1 across the view
    float y = 0.0F;
};

// Only SetKey may be called off the input thread.
class Editor {
public:
    Editor(std::shared_ptr<Stack> stack, EditBarPainter paint) : stack_(std::move(stack)), paint_(std::move(paint)) {}
    ~Editor() { Close(); }
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void SetKey(std::uint32_t scancode) { key_.store(scancode, std::memory_order_relaxed); }

    bool open() const { return attachment_ != nullptr; }
    void Close();

    // True when the game must not see the input.
    bool OnKey(const KeyInput& key);
    bool OnPointer(const PointerInput& pointer);

private:
    struct Drag {
        Item item = Item::kLocation;
        std::int32_t grab_x = 0;
        std::int32_t grab_y = 0;
        std::int32_t x = 0;  // where the pointer is
        std::int32_t y = 0;
    };

    void Open(float scale);
    void Publish();
    void DragTo(std::int32_t x, std::int32_t y);
    void HoldShift(bool held);
    void EndDrag();
    BarButton ButtonAt(std::int32_t x, std::int32_t y) const;
    std::optional<Item> ItemAt(std::int32_t x, std::int32_t y) const;

    std::shared_ptr<Stack> stack_;
    EditBarPainter paint_;
    std::atomic<std::uint32_t> key_{0};
    std::unique_ptr<Stack::Attachment> attachment_;
    std::uint32_t swallow_ = 0;
    EditBarLook bar_look_;
    EditBar bar_;
    EditLook look_;
    std::optional<Drag> drag_;
    bool shift_ = false;
    BarButton pressed_ = BarButton::kNone;
};

void SetEditor(std::shared_ptr<Editor> editor);
std::shared_ptr<Editor> CurrentEditor();

}
