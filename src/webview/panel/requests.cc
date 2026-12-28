// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// What the page's process asks of the display. The process shows web pages, so nothing it sends is trusted.

#include <fcntl.h>
#include <linux/memfd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <string_view>

#include "panel/server.h"

namespace nightcap::webview {
namespace {

using graphics::Box;
using panel::Arguments;
using panel::Role;

constexpr std::uint32_t kFirstServerId = 0xff000000;
constexpr std::size_t kMostObjects = 8192;
constexpr int kMostPoolBytes = 512 << 20;
constexpr std::string_view kText = "text/plain;charset=utf-8";

// Far outside any panel, and small enough that sums of a few don't overflow.
int bounded(std::int32_t value) { return std::clamp(value, -100000, 100000); }

Box read_box(Arguments& in) {
    const int x = bounded(in.i32()), y = bounded(in.i32());
    const int width = bounded(in.i32()), height = bounded(in.i32());
    return {x, y, x + std::max(width, 0), y + std::max(height, 0)};
}

bool text_type(std::string_view type) {
    return type == kText || type == "text/plain" || type == "UTF8_STRING" || type == "STRING" || type == "TEXT";
}

UniqueFd file_with(const std::string& text) {
    UniqueFd fd(::memfd_create("nightcap-panel-keymap", MFD_CLOEXEC));
    if (fd.get() < 0 || ::write(fd.get(), text.data(), text.size()) != static_cast<ssize_t>(text.size()))
        return UniqueFd();
    return fd;
}

}  // namespace

const PanelDisplay::Server::Global PanelDisplay::Server::kGlobals[] = {
    {"wl_compositor", 5, Kind::kCompositor},
    {"wl_shm", 1, Kind::kShm},
    {"wl_output", 4, Kind::kOutput},
    {"wl_data_device_manager", 3, Kind::kDataManager},
    {"wl_seat", 8, Kind::kSeat},
    {"xdg_wm_base", 6, Kind::kWmBase},
    {"wp_viewporter", 1, Kind::kViewporter},
    {"wp_fractional_scale_manager_v1", 1, Kind::kFractionalManager},
    {"wp_cursor_shape_manager_v1", 1, Kind::kCursorManager},
    {"zwp_text_input_manager_v3", 1, Kind::kTextInputManager},
};

bool PanelDisplay::Server::add(std::uint32_t id, Object object) {
    if (id == 0 || id >= kFirstServerId || objects_.size() >= kMostObjects) return false;
    return objects_.emplace(id, object).second;
}

void PanelDisplay::Server::remove(std::uint32_t id) {
    if (objects_.erase(id) == 0) return;
    if (id < kFirstServerId) event(1, 1).u32(id);
}

std::vector<std::uint32_t> PanelDisplay::Server::all(Kind kind) const {
    std::vector<std::uint32_t> out;
    for (const auto& [id, object] : objects_) {
        if (object.kind == kind) out.push_back(id);
    }
    return out;
}

panel::Surface* PanelDisplay::Server::surface(std::uint32_t id) {
    const auto found = surfaces_.find(id);
    return found != surfaces_.end() ? &found->second : nullptr;
}
const panel::Surface* PanelDisplay::Server::surface(std::uint32_t id) const {
    const auto found = surfaces_.find(id);
    return found != surfaces_.end() ? &found->second : nullptr;
}

bool PanelDisplay::Server::answer(const panel::Request& request) {
    const auto found = objects_.find(request.object);
    if (found == objects_.end()) return false;
    // A copy: answering may drop the object.
    const Object object = found->second;
    const std::uint32_t id = request.object;
    const std::uint16_t opcode = request.opcode;
    Arguments in(request.arguments, wire_.fds());
    switch (object.kind) {
    case Kind::kDisplay: return answer_display(opcode, in);
    case Kind::kRegistry: return answer_registry(opcode, in);
    case Kind::kCompositor: return answer_compositor(opcode, in);
    case Kind::kRegion: return answer_region(id, opcode, in);
    case Kind::kSurface: return answer_surface(id, opcode, in);
    case Kind::kShm:
    case Kind::kPool:
    case Kind::kBuffer: return answer_shm(object, id, opcode, in);
    case Kind::kSeat:
    case Kind::kPointer:
    case Kind::kKeyboard:
    case Kind::kTouch:
    case Kind::kOutput: return answer_seat(object, id, opcode, in);
    case Kind::kDataManager:
    case Kind::kDataDevice:
    case Kind::kDataSource:
    case Kind::kDataOffer: return answer_data(object, id, opcode, in);
    case Kind::kWmBase: return answer_wm_base(object, id, opcode, in);
    case Kind::kPositioner: return answer_positioner(id, opcode, in);
    case Kind::kXdgSurface: return answer_xdg_surface(object, id, opcode, in);
    case Kind::kToplevel:
    case Kind::kPopup: return answer_role(object, id, opcode, in);
    case Kind::kViewporter:
    case Kind::kViewport:
    case Kind::kFractionalManager:
    case Kind::kFractionalScale: return answer_scaling(object, id, opcode, in);
    case Kind::kCursorManager:
    case Kind::kCursorDevice: return answer_cursor(object, id, opcode, in);
    case Kind::kTextInputManager:
    case Kind::kTextInput: return answer_text_input(object, id, opcode, in);
    case Kind::kCallback: return false;
    }
    return false;
}

bool PanelDisplay::Server::answer_display(std::uint16_t opcode, Arguments& in) {
    const std::uint32_t id = in.u32();
    if (!in.ok()) return false;
    if (opcode == 0) {
        if (!add(id, {Kind::kCallback})) return false;
        event(id, 0).u32(next_serial());
        remove(id);
        return true;
    }
    if (opcode != 1 || !add(id, {Kind::kRegistry})) return false;
    std::uint32_t name = 0;
    for (const Global& global : kGlobals) event(id, 0).u32(++name).string(global.interface).u32(global.version);
    return true;
}

bool PanelDisplay::Server::answer_registry(std::uint16_t opcode, Arguments& in) {
    const std::uint32_t name = in.u32();
    const std::string interface = in.string();
    const std::uint32_t version = in.u32(), id = in.u32();
    if (opcode != 0 || !in.ok() || name == 0 || name > std::size(kGlobals)) return false;
    const Global& global = kGlobals[name - 1];
    if (interface != global.interface || version == 0 || version > global.version) return false;
    const Object object{global.kind, version};
    if (!add(id, object)) return false;
    bound(id, object);
    return true;
}

void PanelDisplay::Server::bound(std::uint32_t id, const Object& object) {
    if (object.kind == Kind::kShm) {
        event(id, 0).u32(0);
        event(id, 0).u32(1);
    } else if (object.kind == Kind::kSeat) {
        event(id, 0).u32(1 | 2);
        if (object.version >= 2) event(id, 1).string("panel");
    } else if (object.kind == Kind::kOutput) {
        describe_output(id, object.version);
    }
}

void PanelDisplay::Server::describe_output(std::uint32_t id, std::uint32_t version) {
    const int width = static_cast<int>(std::lround(size_.width * size_.scale));
    const int height = static_cast<int>(std::lround(size_.height * size_.scale));
    event(id, 0).i32(0).i32(0).i32(0).i32(0).i32(0).string("Nightcap").string("Panel").i32(0);
    event(id, 1).u32(1 | 2).i32(width).i32(height).i32(60000);
    if (version >= 2) event(id, 3).i32(static_cast<std::int32_t>(std::ceil(size_.scale)));
    if (version >= 4) event(id, 4).string("panel");
    if (version >= 2) event(id, 2);
}

// ---- Surfaces.

bool PanelDisplay::Server::answer_compositor(std::uint16_t opcode, Arguments& in) {
    const std::uint32_t id = in.u32();
    if (!in.ok() || opcode > 1 || !add(id, {opcode == 0 ? Kind::kSurface : Kind::kRegion})) return false;
    if (opcode == 0) {
        surfaces_[id].id = id;
    } else {
        regions_[id] = {};
    }
    return true;
}

bool PanelDisplay::Server::answer_region(std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    constexpr std::size_t kMostParts = 1024;
    if (opcode == 0) {
        regions_.erase(id);
        remove(id);
        return in.ok();
    }
    const Box box = read_box(in);
    panel::Region& region = regions_[id];
    if (opcode > 2 || !in.ok() || region.parts.size() >= kMostParts) return false;
    region.parts.emplace_back(opcode == 1, box);
    return true;
}

bool PanelDisplay::Server::answer_surface(std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    constexpr std::size_t kMostWaiting = 256;
    Surface& s = surfaces_.at(id);
    switch (opcode) {
    case 0:
        unmap(s);
        for (const std::uint32_t callback : s.frames) remove(callback);
        for (const std::uint32_t callback : s.pending.frames) remove(callback);
        surfaces_.erase(id);
        remove(id);
        return in.ok();
    case 1:
        s.pending.buffer = in.u32();
        (void)in.u32(), (void)in.u32();
        return in.ok();
    case 2:
    case 9: {
        std::vector<Box>& damage = opcode == 2 ? s.pending.damage : s.pending.buffer_damage;
        const Box box = read_box(in);
        if (damage.size() >= kMostWaiting) damage.assign(1, Box{0, 0, 100000, 100000});
        damage.push_back(box);
        return in.ok();
    }
    case 3: {
        const std::uint32_t callback = in.u32();
        if (!in.ok() || s.pending.frames.size() >= kMostWaiting || !add(callback, {Kind::kCallback})) return false;
        s.pending.frames.push_back(callback);
        return true;
    }
    case 4: (void)in.u32(); return in.ok();
    case 5: {
        const auto region = regions_.find(in.u32());
        s.pending.input.emplace(region != regions_.end() ? std::optional(region->second) : std::nullopt);
        return in.ok();
    }
    case 6: commit(s); return in.ok();
    case 7: (void)in.u32(); return in.ok();
    case 8: s.pending.scale = in.i32(); return in.ok() && *s.pending.scale >= 1 && *s.pending.scale <= 16;
    case 10: (void)in.u32(), (void)in.u32(); return in.ok();
    default: return false;
    }
}

void PanelDisplay::Server::commit(Surface& s) {
    Surface::Pending pending = std::exchange(s.pending, {});
    const Box before = pixels_of(s);
    s.scale = pending.scale.value_or(s.scale);
    s.size = pending.size.value_or(s.size);
    s.geometry = pending.geometry.value_or(s.geometry);
    if (pending.input) s.input = std::move(*pending.input);
    s.frames.insert(s.frames.end(), pending.frames.begin(), pending.frames.end());

    if (s.role != Role::kToplevel && s.role != Role::kPopup) {
        // A pointer's picture. Its shape is what counts, so the client gets its memory back unread.
        if (pending.buffer && buffers_.contains(*pending.buffer)) event(*pending.buffer, 0);
        return;
    }
    if (pending.buffer && *pending.buffer == 0) return unmap(s);
    if (!pending.buffer) {
        if (!s.mapped && s.configured == 0) configure(s);
        return;
    }
    const auto found = buffers_.find(*pending.buffer);
    if (found == buffers_.end() || s.configured == 0) return;
    const panel::Buffer& buffer = found->second;
    const bool resized = s.picture.width != buffer.width || s.picture.height != buffer.height;
    const double buffer_x = s.size.first > 0 ? buffer.width / static_cast<double>(s.size.first) : s.scale;
    const double buffer_y = s.size.second > 0 ? buffer.height / static_cast<double>(s.size.second) : s.scale;
    for (const Box& box : pending.damage) {
        pending.buffer_damage.push_back(
            {static_cast<int>(std::floor(box.x0 * buffer_x)), static_cast<int>(std::floor(box.y0 * buffer_y)),
             static_cast<int>(std::ceil(box.x1 * buffer_x)), static_cast<int>(std::ceil(box.y1 * buffer_y))});
    }
    graphics::Damage changed;
    for (const Box& box : pending.buffer_damage) {
        changed.Add(
            {std::max(box.x0, 0), std::max(box.y0, 0), std::min(box.x1, buffer.width),
             std::min(box.y1, buffer.height)});
    }
    if (resized) changed.Add({0, 0, buffer.width, buffer.height});
    bool read = true;
    for (const Box& box : changed.boxes()) read = read && s.picture.copy(buffer, box);
    event(found->first, 0);
    if (!read) return cut_off("its picture could not be read");
    const Box place = pixels_of(s);
    if (!s.mapped) return map(s);
    if (place != before) {
        damage_.Add(before);
        damage_.Add(place);
        return;
    }
    const double per_x = (place.x1 - place.x0) / static_cast<double>(buffer.width);
    const double per_y = (place.y1 - place.y0) / static_cast<double>(buffer.height);
    for (const Box& box : changed.boxes()) damage_.Add(pixels_of(s, box, per_x, per_y));
}

void PanelDisplay::Server::map(Surface& s) {
    s.mapped = true;
    stack_.push_back(s.id);
    for (const std::uint32_t output : all(Kind::kOutput)) event(s.id, 0).u32(output);
    damage_.Add(pixels_of(s));
    follow_focus();
    follow_pointer();
}

void PanelDisplay::Server::unmap(Surface& s) {
    if (!s.mapped) return;
    damage_.Add(pixels_of(s));
    std::erase(stack_, s.id);
    s.mapped = false;
    s.configured = s.acknowledged = 0;
    s.configure_again = false;
    s.picture = {};
    follow_focus();
    follow_pointer();
}

// ---- Shared memory.

bool PanelDisplay::Server::answer_shm(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (object.kind == Kind::kShm) {
        const std::uint32_t pool = in.u32();
        UniqueFd fd = in.fd();
        const std::int32_t size = in.i32();
        struct stat info{};
        // Reading any other kind of file could wait forever.
        if (opcode != 0 || !in.ok() || size <= 0 || size > kMostPoolBytes || ::fstat(fd.get(), &info) != 0 ||
            !S_ISREG(info.st_mode) || !add(pool, {Kind::kPool}))
            return false;
        pools_[pool] = std::make_shared<panel::Pool>(std::move(fd), size);
        return true;
    }
    if (object.kind == Kind::kBuffer) {
        buffers_.erase(id);
        remove(id);
        return opcode == 0 && in.ok();
    }
    const std::shared_ptr<panel::Pool> pool = pools_.at(id);
    if (opcode == 1) {
        pools_.erase(id);
        remove(id);
        return in.ok();
    }
    if (opcode == 2) {
        const std::int32_t size = in.i32();
        if (!in.ok() || size < pool->size || size > kMostPoolBytes) return false;
        pool->size = size;
        return true;
    }
    const std::uint32_t buffer = in.u32();
    panel::Buffer made{pool, in.i32()};
    made.width = in.i32(), made.height = in.i32(), made.stride = in.i32();
    const std::uint32_t format = in.u32();
    made.opaque = format == 1;
    if (opcode != 0 || !in.ok() || format > 1 || !made.valid() || !add(buffer, {Kind::kBuffer})) return false;
    buffers_[buffer] = std::move(made);
    return true;
}

// ---- The seat and the screen.

bool PanelDisplay::Server::send_keymap(std::uint32_t keyboard) {
    UniqueFd keymap = file_with(keymap_);
    if (keymap.get() < 0) return false;
    // The size counts the text's closing NUL, which a file reads as past its end.
    if (::ftruncate(keymap.get(), static_cast<off_t>(keymap_.size() + 1)) != 0) return false;
    event(keyboard, 0).u32(1).fd(std::move(keymap)).u32(static_cast<std::uint32_t>(keymap_.size() + 1));
    return true;
}

bool PanelDisplay::Server::answer_seat(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (object.kind == Kind::kSeat && opcode < 3) {
        const std::uint32_t device = in.u32();
        constexpr Kind kDevices[] = {Kind::kPointer, Kind::kKeyboard, Kind::kTouch};
        if (!in.ok() || !add(device, {kDevices[opcode], object.version})) return false;
        if (opcode == 1) {
            if (!send_keymap(device)) return false;
            // Repeats come from the client itself.
            if (object.version >= 4) event(device, 5).i32(25).i32(500);
            if (const Surface* s = surface(key_focus_)) {
                event(device, 1).u32(next_serial()).u32(s->id).array({});
                send_modifiers();
            }
        }
        return true;
    }
    if (object.kind == Kind::kPointer && opcode == 0) {
        (void)in.u32();
        const std::uint32_t picture = in.u32();
        (void)in.u32(), (void)in.u32();
        if (Surface* s = surface(picture)) {
            if (s->role != Role::kNone && s->role != Role::kCursor) return false;
            s->role = Role::kCursor;
        }
        if (in.ok() && pointer_focus_ != 0 && host_.cursor) host_.cursor(picture == 0 ? 0 : 1);
        return in.ok();
    }
    const std::uint16_t release = object.kind == Kind::kSeat ? 3 : object.kind == Kind::kPointer ? 1 : 0;
    if (opcode != release) return false;
    remove(id);
    return in.ok();
}

bool PanelDisplay::Server::answer_cursor(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (opcode == 0) {
        remove(id);
        return in.ok();
    }
    if (object.kind == Kind::kCursorManager) {
        const std::uint32_t device = in.u32();
        (void)in.u32();
        return opcode <= 2 && in.ok() && add(device, {Kind::kCursorDevice});
    }
    (void)in.u32();
    const std::uint32_t shape = in.u32();
    if (opcode != 1 || !in.ok() || shape == 0) return false;
    if (pointer_focus_ != 0 && host_.cursor) host_.cursor(shape);
    return true;
}

bool PanelDisplay::Server::answer_text_input(const Object& object, std::uint32_t id, std::uint16_t opcode,
                                             Arguments& in) {
    if (opcode == 0) {
        text_inputs_.erase(id);
        remove(id);
        return in.ok();
    }
    if (object.kind == Kind::kTextInputManager) {
        const std::uint32_t made = in.u32();
        (void)in.u32();
        if (opcode != 1 || !in.ok() || !add(made, {Kind::kTextInput, object.version})) return false;
        text_inputs_[made] = {};
        if (surface(key_focus_) != nullptr) event(made, 0).u32(key_focus_);
        return true;
    }
    TextInput& input = text_inputs_.at(id);
    switch (opcode) {
    case 1: input.pending = {true, false, {}}; return in.ok();
    case 2: input.pending = {}; return in.ok();
    case 3: (void)in.string(), (void)in.u32(), (void)in.u32(); return in.ok();
    case 4: (void)in.u32(); return in.ok();
    case 5: {
        constexpr std::uint32_t kHiddenText = 0x40, kSensitive = 0x80, kPassword = 8, kPin = 9;
        const std::uint32_t hint = in.u32(), purpose = in.u32();
        input.pending.secret = (hint & (kHiddenText | kSensitive)) != 0 || purpose == kPassword || purpose == kPin;
        return in.ok();
    }
    case 6: input.pending.caret = read_box(in); return in.ok();
    case 7:
        ++input.commits;
        input.now = key_focus_ != 0 ? input.pending : TextInput::State{};
        return in.ok();
    default: return false;
    }
}

bool PanelDisplay::Server::answer_scaling(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (object.kind == Kind::kViewporter || object.kind == Kind::kFractionalManager) {
        if (opcode == 0) {
            remove(id);
            return in.ok();
        }
        const std::uint32_t made = in.u32(), on = in.u32();
        const bool viewport = object.kind == Kind::kViewporter;
        if (opcode != 1 || !in.ok() || surface(on) == nullptr ||
            !add(made, {viewport ? Kind::kViewport : Kind::kFractionalScale, 1, on}))
            return false;
        if (!viewport) event(made, 0).u32(static_cast<std::uint32_t>(std::lround(size_.scale * 120)));
        return true;
    }
    Surface* const s = surface(object.link);
    if (opcode == 0) {
        if (s != nullptr && object.kind == Kind::kViewport) s->pending.size = {-1, -1};
        remove(id);
        return in.ok();
    }
    if (object.kind != Kind::kViewport || opcode > 2) return false;
    if (opcode == 1) {
        for (int i = 0; i < 4; ++i) (void)in.u32();
        return in.ok();
    }
    const int width = in.i32(), height = in.i32();
    const bool cleared = width == -1 && height == -1;
    if (!in.ok() || (!cleared && (width <= 0 || height <= 0 || width > 16384 || height > 16384))) return false;
    if (s != nullptr) s->pending.size = {width, height};
    return true;
}

// ---- Windows and popups.

bool PanelDisplay::Server::answer_wm_base(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    switch (opcode) {
    case 0: remove(id); return in.ok();
    case 1: {
        const std::uint32_t positioner = in.u32();
        if (!in.ok() || !add(positioner, {Kind::kPositioner, object.version})) return false;
        positioners_[positioner] = {};
        return true;
    }
    case 2: {
        const std::uint32_t xdg = in.u32(), on = in.u32();
        Surface* const s = surface(on);
        if (!in.ok() || s == nullptr || s->role != Role::kNone || s->xdg != 0 ||
            !add(xdg, {Kind::kXdgSurface, object.version, on}))
            return false;
        s->xdg = xdg;
        return true;
    }
    case 3: (void)in.u32(); return in.ok();
    default: return false;
    }
}

bool PanelDisplay::Server::answer_positioner(std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (opcode == 0) {
        positioners_.erase(id);
        remove(id);
        return in.ok();
    }
    panel::Positioner& p = positioners_[id];
    switch (opcode) {
    case 1: p.width = bounded(in.i32()), p.height = bounded(in.i32()); return in.ok() && p.width > 0 && p.height > 0;
    case 2: p.anchor = read_box(in); return in.ok();
    case 3: p.anchor_edge = in.u32(); return in.ok();
    case 4: p.gravity = in.u32(); return in.ok();
    case 5: p.adjustment = in.u32(); return in.ok();
    case 6: p.offset_x = bounded(in.i32()), p.offset_y = bounded(in.i32()); return in.ok();
    case 7: return in.ok();
    case 8: (void)in.u32(), (void)in.u32(); return in.ok();
    case 9: (void)in.u32(); return in.ok();
    default: return false;
    }
}

bool PanelDisplay::Server::answer_xdg_surface(const Object& object, std::uint32_t id, std::uint16_t opcode,
                                              Arguments& in) {
    Surface* const s = surface(object.link);
    if (opcode == 0) {
        if (s != nullptr) {
            unmap(*s);
            s->xdg = 0;
            s->role = Role::kNone;
        }
        remove(id);
        return in.ok();
    }
    if (s == nullptr) return false;
    switch (opcode) {
    case 1: {
        const std::uint32_t toplevel = in.u32();
        if (!in.ok() || s->role != Role::kNone || !add(toplevel, {Kind::kToplevel, object.version, s->id}))
            return false;
        s->role = Role::kToplevel;
        s->role_object = toplevel;
        return true;
    }
    case 2: {
        const std::uint32_t popup = in.u32(), parent = in.u32();
        const auto positioner = positioners_.find(in.u32());
        const auto owner = objects_.find(parent);
        if (!in.ok() || s->role != Role::kNone || positioner == positioners_.end() || owner == objects_.end() ||
            owner->second.kind != Kind::kXdgSurface || owner->second.link == s->id)
            return false;
        s->parent = owner->second.link;
        if (!add(popup, {Kind::kPopup, object.version, s->id})) return false;
        s->role = Role::kPopup;
        s->role_object = popup;
        s->grabs = false;
        place_popup(*s, positioner->second);
        return true;
    }
    case 3: s->pending.geometry = read_box(in); return in.ok();
    case 4: {
        const std::uint32_t serial = in.u32();
        if (!in.ok()) return false;
        s->acknowledged = serial;
        if (serial == s->configured && std::exchange(s->configure_again, false)) configure(*s);
        return true;
    }
    default: return false;
    }
}

void PanelDisplay::Server::place_popup(Surface& s, const panel::Positioner& positioner) {
    const Surface* const parent = surface(s.parent);
    const auto [x, y] = parent != nullptr ? window_origin(*parent) : std::pair{0.0, 0.0};
    const int left = static_cast<int>(x), top = static_cast<int>(y);
    s.place = positioner.place({-left, -top, size_.width - left, size_.height - top});
}

bool PanelDisplay::Server::answer_role(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    Surface* const s = surface(object.link);
    if (opcode == 0) {
        if (s != nullptr) {
            unmap(*s);
            s->role = Role::kNone;
            s->role_object = 0;
            s->configured = 0;
        }
        remove(id);
        return in.ok();
    }
    if (object.kind == Kind::kToplevel) {
        // A page's window always fills the panel, so its own wishes only have to be read.
        switch (opcode) {
        case 2:
        case 3: (void)in.string(); break;
        case 1:
        case 5:
        case 11: (void)in.u32(); break;
        case 4: (void)in.u32(), (void)in.u32(); [[fallthrough]];
        case 7:
        case 8: (void)in.u32(), (void)in.u32(); break;
        case 6: (void)in.u32(), (void)in.u32(), (void)in.u32(); break;
        case 9:
        case 10:
        case 12:
        case 13: break;
        default: return false;
        }
        if (opcode == 5) (void)in.u32();
        return in.ok();
    }
    if (opcode == 1) {
        (void)in.u32(), (void)in.u32();
        if (s != nullptr) s->grabs = true;
        return in.ok();
    }
    const auto positioner = positioners_.find(in.u32());
    const std::uint32_t token = in.u32();
    if (opcode != 2 || !in.ok() || positioner == positioners_.end()) return false;
    if (s == nullptr) return true;
    if (s->mapped) damage_.Add(pixels_of(*s));
    place_popup(*s, positioner->second);
    if (s->mapped) damage_.Add(pixels_of(*s));
    event(id, 2).u32(token);
    configure(*s);
    return true;
}

void PanelDisplay::Server::configure(Surface& s) {
    if (s.xdg == 0 || s.role_object == 0) return;
    if (s.role == Role::kPopup) {
        event(s.role_object, 0)
            .i32(s.place.x0)
            .i32(s.place.y0)
            .i32(s.place.x1 - s.place.x0)
            .i32(s.place.y1 - s.place.y0);
    } else {
        const std::uint32_t version = objects_.at(s.role_object).version;
        if (s.configured == 0 && version >= 5) event(s.role_object, 3).array({});
        std::vector<std::uint32_t> states{1};
        if (focused_) states.push_back(4);
        if (!visible_ && version >= 6) states.push_back(9);
        event(s.role_object, 0).i32(size_.width).i32(size_.height).array(states);
    }
    s.configured = next_serial();
    event(s.xdg, 0).u32(s.configured);
}

// One size at a time: a page still painting the last one gets the newest when it is done.
void PanelDisplay::Server::configure_toplevels() {
    for (auto& [id, s] : surfaces_) {
        if (s.role != Role::kToplevel || s.configured == 0) continue;
        if (s.acknowledged == s.configured) {
            configure(s);
        } else {
            s.configure_again = true;
        }
    }
}

void PanelDisplay::Server::close_popups() {
    for (auto at = stack_.rbegin(); at != stack_.rend(); ++at) {
        if (const Surface* s = surface(*at); s->role == Role::kPopup && s->grabs) event(s->role_object, 1);
    }
}

// ---- The clipboard. Text both ways; a picture only leaves the page.

bool PanelDisplay::Server::answer_data(const Object& object, std::uint32_t id, std::uint16_t opcode, Arguments& in) {
    if (object.kind == Kind::kDataManager) {
        const std::uint32_t made = in.u32();
        if (opcode == 1) (void)in.u32();
        if (opcode > 1 || !in.ok()) return false;
        if (!add(made, {opcode == 0 ? Kind::kDataSource : Kind::kDataDevice, object.version})) return false;
        if (opcode == 0) {
            sources_[made] = {};
        } else if (key_focus_ != 0) {
            offer_clipboard();
        }
        return true;
    }
    if (object.kind == Kind::kDataDevice) {
        if (opcode == 0) {
            // Nothing here takes a drag from a page.
            const std::uint32_t source = in.u32();
            (void)in.u32(), (void)in.u32(), (void)in.u32();
            if (sources_.contains(source)) event(source, 2);
            return in.ok();
        }
        if (opcode == 2) {
            remove(id);
            return in.ok();
        }
        const std::uint32_t source = in.u32(), serial = in.u32();
        if (opcode != 1 || !in.ok()) return false;
        if (selection_ != 0 && selection_ != source) event(selection_, 2);
        const auto found = sources_.find(source);
        selection_ = found != sources_.end() ? source : 0;
        if (selection_ == 0) return true;
        if (!in_use() || serial < first_press_) {
            event(std::exchange(selection_, 0), 2);
            if (key_focus_ != 0) offer_clipboard();
            return true;
        }
        // A picture comes with its address as text.
        auto type = host_.copied_image ? std::ranges::find(found->second, "image/png") : found->second.end();
        const bool picture = type != found->second.end();
        if (!picture) type = std::ranges::find_if(found->second, text_type);
        int ends[2] = {-1, -1};
        if (type == found->second.end() || ::pipe2(ends, O_CLOEXEC) != 0) return true;
        event(source, 1).string(*type).fd(UniqueFd(ends[1]));
        transfers_.receive(UniqueFd(ends[0]), [this, picture](std::string text) {
            if (picture) {
                copied_.clear();
                host_.copied_image(std::move(text));
                return;
            }
            copied_ = text;
            if (host_.copied) host_.copied(std::move(text));
        });
        return true;
    }
    if (object.kind == Kind::kDataSource) {
        constexpr std::size_t kMostTypes = 64;
        if (opcode == 1) {
            if (selection_ == id) selection_ = 0;
            sources_.erase(id);
            remove(id);
            return in.ok();
        }
        if (opcode == 2) {
            (void)in.u32();
            return in.ok();
        }
        std::string type = in.string();
        std::vector<std::string>& types = sources_[id];
        if (opcode != 0 || !in.ok()) return false;
        // The type goes back to the client as it came, so one the wire can't carry is left out.
        if (types.size() < kMostTypes && !type.empty()) types.push_back(std::move(type));
        return true;
    }
    switch (opcode) {
    case 0: (void)in.u32(), (void)in.string(); return in.ok();
    case 1: {
        (void)in.string();
        UniqueFd pipe = in.fd();
        if (!in.ok()) return false;
        transfers_.send(std::move(pipe), in_use() && host_.clipboard ? host_.clipboard() : std::string());
        return true;
    }
    case 2: remove(id); return in.ok();
    case 3: return in.ok();
    case 4: (void)in.u32(), (void)in.u32(); return in.ok();
    default: return false;
    }
}

// The page keeps what it copied itself until something else is on the clipboard.
void PanelDisplay::Server::offer_clipboard() {
    if (selection_ != 0) {
        if (!host_.clipboard || host_.clipboard() == copied_) return;
        event(std::exchange(selection_, 0), 2);
    }
    for (const std::uint32_t device : all(Kind::kDataDevice)) {
        const std::uint32_t offer = next_offer_++;
        if (next_offer_ < kFirstServerId) next_offer_ = kFirstServerId;
        objects_[offer] = {Kind::kDataOffer, objects_.at(device).version};
        event(device, 0).u32(offer);
        for (const std::string_view type : {kText, std::string_view("text/plain"), std::string_view("UTF8_STRING")})
            event(offer, 0).string(type);
        event(device, 5).u32(offer);
    }
}

}  // namespace nightcap::webview
