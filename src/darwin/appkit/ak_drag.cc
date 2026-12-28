// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Drag and drop. In Studio a drag runs from AppKit's own events: the view under the pointer hears of it and can take
// the drop, and the dragged picture is the cursor. The Player has nothing to drop on, so its drags end at once.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "ak.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"

namespace nightcap::darwin::ak {

namespace {

// NSDragOperation: copy, link, generic, private, move and delete.
constexpr std::uint64_t kCopy = 1, kEveryOperation = 0x3f;
constexpr int kArrowShape = 0, kPictureShape = 3, kNotAllowedShape = 9;

struct Drag {
    Id source, session, info;  // retained; no source or session for a drag from another app
    Picture picture;           // empty without one
    Point hot{};
    bool* done = nullptr;
    Id target = nullptr;  // retained
    std::uint64_t operation = 0;
    Point at{};  // the pointer on the screen
    int shape = -1;
};
std::optional<Drag> g_drag;
// Esc ended a drag and its button is still down: the views get no more drag events until it's up.
bool g_cancelled = false;

constexpr std::array<std::string_view, 19> kArrow = {
    "#           ", "##          ", "#.#         ", "#..#        ", "#...#       ", "#....#      ", "#.....#     ",
    "#......#    ", "#.......#   ", "#........#  ", "#.........# ", "#......#####", "#...#..#    ", "#..##..#    ",
    "#.#  #..#   ", "##   #..#   ", "#     #..#  ", "      #..#  ", "       ##   ",
};

// The picture with an arrow at the hot spot, which moves with it.
Picture with_arrow(const Picture& picture, Point& hot) {
    const int hot_x = std::clamp(static_cast<int>(std::lround(hot.x)), 0, picture.width);
    const int hot_y = std::clamp(static_cast<int>(std::lround(hot.y)), 0, picture.height);
    hot = {static_cast<double>(hot_x), static_cast<double>(hot_y)};
    Picture out;
    out.width = std::max(picture.width, hot_x + static_cast<int>(kArrow[0].size()));
    out.height = std::max(picture.height, hot_y + static_cast<int>(kArrow.size()));
    out.rgba.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4);
    const auto at = [&out](int x, int y) {
        return out.rgba.begin() + (static_cast<std::ptrdiff_t>(y) * out.width + x) * 4;
    };
    for (int y = 0; y < picture.height; ++y) {
        const auto row = picture.rgba.begin() + static_cast<std::ptrdiff_t>(y) * picture.width * 4;
        std::copy(row, row + static_cast<std::ptrdiff_t>(picture.width) * 4, at(0, y));
    }
    for (std::size_t y = 0; y < kArrow.size(); ++y) {
        for (std::size_t x = 0; x < kArrow[y].size(); ++x) {
            if (kArrow[y][x] == ' ') continue;
            const unsigned char shade = kArrow[y][x] == '#' ? 0 : 255;
            const std::array<unsigned char, 4> pixel{shade, shade, shade, 255};
            std::ranges::copy(pixel, at(hot_x + static_cast<int>(x), hot_y + static_cast<int>(y)));
        }
    }
    return out;
}

void show_drag_cursor(bool refused) {
    Drag& drag = *g_drag;
    appkit_backend().accept_window_drag(!refused);
    const int shape = refused ? kNotAllowedShape : drag.picture.rgba.empty() ? kArrowShape : kPictureShape;
    if (shape == drag.shape) return;
    drag.shape = shape;
    if (shape == kPictureShape) {
        appkit_backend().set_cursor(shape, drag.picture.rgba.data(), drag.picture.width, drag.picture.height,
                                    static_cast<int>(drag.hot.x), static_cast<int>(drag.hot.y));
    } else {
        appkit_backend().set_cursor(shape, nullptr, 0, 0, 0, 0);
    }
}

void tell_source(Id source, Id session, Point at, std::uint64_t operation) {
    if (source == nullptr || !responds(source, "draggingSession:endedAtPoint:operation:")) return;
    msg<void, Id, Point, std::uint64_t>(source, "draggingSession:endedAtPoint:operation:", session, at, operation);
}

Id drop_view(Id window, Point at) {
    const Id content = S(window).content_view;
    Id view = content != nullptr ? msg<Id, Point>(content, "hitTest:", at) : nullptr;
    while (view != nullptr && object_prop(view, "registeredDraggedTypes") == nullptr) view = S(view).superview;
    return view;
}

// False once a handler ended the drag.
bool ask(Id view, const char* selector, Id info, std::uint64_t& operation) {
    if (responds(view, selector)) operation = msg<std::uint64_t, Id>(view, selector, info);
    return g_drag && g_drag->info == info;
}

void leave_target(Id target, Id info) {
    if (responds(target, "draggingExited:")) msg<void>(target, "draggingExited:", info);
    objc::release(target);
}

void move_drag(Id window, Point screen) {
    const Id info = objc::retain(g_drag->info);
    g_drag->at = screen;
    const Id over = window_under(window, screen);
    Point local;
    if (over != nullptr) local = {screen.x - S(over).frame.origin.x, screen.y - S(over).frame.origin.y};
    const Id view = over != nullptr ? drop_view(over, local) : nullptr;
    slot(info, "draggingLocation").v[0] = local.x;
    slot(info, "draggingLocation").v[1] = local.y;
    set_object_prop(info, "draggingDestinationWindow", over);
    bool open = true;
    std::uint64_t operation = view != nullptr ? g_drag->operation : 0;
    if (view != g_drag->target) {
        const Id before = std::exchange(g_drag->target, view != nullptr ? objc::retain(view) : nullptr);
        if (before != nullptr) leave_target(before, info);
        open = g_drag && g_drag->info == info;
        operation = 0;
        if (open && view != nullptr) open = ask(view, "draggingEntered:", info, operation);
    } else if (view != nullptr) {
        open = ask(view, "draggingUpdated:", info, operation);
    }
    if (open) {
        g_drag->operation = operation;
        show_drag_cursor(operation == 0);
    }
    objc::release(info);
}

bool drop_on(Id target, Id info) {
    if (responds(target, "prepareForDragOperation:") && msg<signed char>(target, "prepareForDragOperation:", info) == 0)
        return false;
    if (!responds(target, "performDragOperation:") || msg<signed char>(target, "performDragOperation:", info) == 0)
        return false;
    if (responds(target, "concludeDragOperation:")) msg<void>(target, "concludeDragOperation:", info);
    return true;
}

// The drag is over before the target takes the drop, which may open a dialog that needs the pointer.
void end_drag(bool drop) {
    const Drag drag = *std::exchange(g_drag, std::nullopt);
    appkit_backend().end_window_drag();
    show_current_cursor();
    std::uint64_t operation = 0;
    if (drag.target != nullptr && drop && drag.operation != 0) {
        if (drop_on(drag.target, drag.info)) operation = drag.operation;
        objc::release(drag.target);
    } else if (drag.target != nullptr) {
        leave_target(drag.target, drag.info);
    }
    tell_source(drag.source, drag.session, drag.at, operation);
    for (Id held : {drag.source, drag.session, drag.info}) {
        if (held != nullptr) objc::release(held);
    }
    if (drag.done != nullptr) *drag.done = true;
}

Id new_info(Id source, Id pasteboard) {
    Id info = make_instance(objc::class_named("NCDraggingInfo"));
    std::uint64_t mask = source != nullptr ? kEveryOperation : kCopy;
    constexpr std::int64_t kWithinApplication = 1;
    if (source != nullptr && responds(source, "draggingSession:sourceOperationMaskForDraggingContext:")) {
        mask = msg<std::uint64_t, Id, std::int64_t>(
                   source, "draggingSession:sourceOperationMaskForDraggingContext:", nullptr, kWithinApplication) &
               kEveryOperation;
    }
    set_number_prop(info, "draggingSourceOperationMask", static_cast<double>(mask));
    set_object_prop(info, "draggingSource", source);
    set_object_prop(info, "draggingPasteboard", pasteboard);
    return info;
}

Id drag_board() {
    return cmsg(objc::class_named("NSPasteboard"), "pasteboardWithName:", constant_string("Apple CFPasteboard drag"));
}

Id new_session(Id pasteboard) {
    Id session = make_instance(objc::class_named("NSDraggingSession"));
    set_object_prop(session, "draggingPasteboard", pasteboard);
    return session;
}

// Without a button down no release would ever end it.
bool start_drag(Id source, Id session, Id pasteboard, Id image, Point hot, Point at, bool* done) {
    if (!host_displays() || g_drag || pressed_buttons() == 0) return false;
    Drag drag{objc::retain(source), objc::retain(session), new_info(source, pasteboard), {}, hot};
    const Picture picture = drag_picture(image, drag.hot).value_or(Picture{});
    // The desktop shows the pointer over its own drags.
    appkit_backend().start_window_drag(picture.rgba.data(), picture.width, picture.height,
                                       static_cast<int>(std::lround(drag.hot.x)),
                                       static_cast<int>(std::lround(drag.hot.y)));
    if (!picture.rgba.empty()) drag.picture = with_arrow(picture, drag.hot);
    drag.done = done;
    drag.at = at;
    g_drag = std::move(drag);
    show_drag_cursor(false);
    return true;
}

Id window_of(Id receiver, Id event) {
    if (Id window = event != nullptr ? object_prop(event, "window") : nullptr) return window;
    return is_kind(receiver, objc::class_named("NSWindow")) ? receiver : S(receiver).window;
}

struct EndedDrag {
    Id source, session;
    Point at;
};
void end_later(void* context) {
    auto* drag = static_cast<EndedDrag*>(context);
    tell_source(drag->source, drag->session, drag->at, 0);
    objc::release(drag->session);
    objc::release(drag->source);
    delete drag;
}

// Returns at once: Qt waits for the end in an event loop it starts afterwards, so an end that is due now is queued.
Id begin_dragging(Id self, Sel, Id items, Id event, Id source) {
    const Point at = event != nullptr ? msg<Point>(event, "locationInWindow") : Point{};
    const Id board = host_displays() ? drag_board() : nullptr;
    Id session = new_session(board);
    Id image = nullptr;
    Point hot;
    const auto* list = items != nullptr ? array_items(items) : nullptr;
    if (host_displays() && list != nullptr && !list->empty()) {
        image = object_prop(list->front(), "contents");
        if (image != nullptr && !is_kind(image, objc::class_named("NSImage"))) image = nullptr;
        // Qt gives the hot spot as the frame's origin.
        const Slot& frame = slot(list->front(), "draggingFrame");
        hot = {frame.v[0], frame.v[1]};
    }
    const Id window = window_of(self, event);
    const Point screen = host_displays() && window != nullptr ? window_to_screen(window, at) : at;
    if (!start_drag(source, session, board, image, hot, screen, nullptr)) {
        queue_async_f(main_queue_object(), new EndedDrag{objc::retain(source), objc::retain(session), screen},
                      end_later);
    }
    return objc::autorelease(session);
}

// Returns once the drag is over, as Qt expects. `at` is the picture's lower-left corner.
void drag_image(Id self, Sel, Id image, Point at, Size, Id event, Id pasteboard, Id source, signed char) {
    if (!host_displays()) return;
    const Id window = window_of(self, event);
    const Point pointer = event != nullptr ? msg<Point>(event, "locationInWindow") : at;
    if (window != nullptr && window != self) at = msg<Point, Point, Id>(self, "convertPoint:toView:", at, nullptr);
    const Size size = image != nullptr ? msg<Size>(image, "size") : Size{};
    const Point hot{pointer.x - at.x, size.height - (pointer.y - at.y)};
    const Point screen = window != nullptr ? window_to_screen(window, pointer) : pointer;
    const Id session = new_session(pasteboard);
    bool done = false;
    if (!start_drag(source, session, pasteboard, image, hot, screen, &done)) {
        tell_source(source, session, screen, 0);
    } else {
        app_run_until(done);
        if (!done) end_drag(false);
    }
    objc::release(session);
}

}  // namespace

bool drag_active() { return g_drag.has_value(); }

bool drag_takes(const DragInput& input, Id window, Id event) {
    using Kind = DragInput::Kind;
    if (!g_drag) {
        if (!g_cancelled) return false;
        if (input.kind == Kind::kHover || (input.kind == Kind::kUp && pressed_buttons() == 0)) g_cancelled = false;
        return input.kind == Kind::kMove;
    }
    void* pool = objc::pool_push();
    bool taken = true;
    // Qt reads the modifier keys from it.
    set_current_event(event);
    switch (input.kind) {
    case Kind::kHover:
        // No button is down, so the release went missing.
        end_drag(false);
        break;
    case Kind::kMove: move_drag(window, window_to_screen(window, input.at)); break;
    case Kind::kUp:
        if (pressed_buttons() != 0) break;
        move_drag(window, window_to_screen(window, input.at));
        forget_held_views();
        if (g_drag) end_drag(true);
        break;
    case Kind::kDown: break;
    case Kind::kEscape:
        g_cancelled = true;
        end_drag(false);
        break;
    case Kind::kKeyDown: break;
    case Kind::kFlags:
        // The modifiers choose between moving and copying.
        move_drag(window, g_drag->at);
        taken = false;
        break;
    case Kind::kOther: taken = false; break;
    }
    objc::pool_pop(pool);
    return taken;
}

void drop_from_outside(Id window, const appkit::RawEvent& event) {
    if (g_drag || !host_displays() || S(window).content_view == nullptr) return;
    void* pool = objc::pool_push();
    fill_drag_board(event.files, event.text);
    g_drag = Drag{nullptr, nullptr, new_info(nullptr, drag_board()), {}, {}};
    const Point at{event.x, S(S(window).content_view).frame.size.height - event.y};
    move_drag(window, window_to_screen(window, at));
    if (g_drag) end_drag(true);
    objc::pool_pop(pool);
}

void add_drag_methods(Builder& builder) {
    builder.method("dragImage:at:offset:event:pasteboard:source:slideBack:", drag_image)
        .method("beginDraggingSessionWithItems:event:source:", begin_dragging);
}

void define_drag_info() {
    Builder info("NCDraggingInfo", &objc::g_nsobject_class);
    info.ivar("_impl").method("dealloc", ak_dealloc);
    add_fallback(info);
    define_props(info, {{"draggingLocation", 'p'},
                        {"draggedImageLocation", 'p'},
                        {"draggingSourceOperationMask", 'i'},
                        {"draggingSource", '@'},
                        {"draggingPasteboard", '@'},
                        {"draggingDestinationWindow", '@'},
                        {"draggedImage", '@'},
                        {"draggingSequenceNumber", 'i'},
                        {"draggingFormation", 'i'},
                        {"numberOfValidItemsForDrop", 'i'},
                        {"animatesToDestination", 'b'}});
    info.finish();
}

}  // namespace nightcap::darwin::ak
