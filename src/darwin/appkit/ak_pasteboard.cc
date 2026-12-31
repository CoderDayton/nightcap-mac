// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The Carbon Pasteboard API, which Qt's clipboard is built on. Each named
// pasteboard is one shared object; the clipboard shares text and Roblox's own
// formats with the host's, and sends it pictures.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ak.h"
#include "ak_print.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/dispatch.h"
#include "registry.h"
#include "standard_icons.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

constexpr std::int32_t kNoErr = 0;
constexpr std::int32_t kParamErr = -50;
constexpr std::int32_t kBadIndex = -25131;
constexpr std::int32_t kBadItem = -25132;
constexpr std::int32_t kBadFlavor = -25133;
constexpr std::int32_t kDuplicateFlavor = -25134;
constexpr std::int32_t kNotOwner = -25135;
constexpr std::int32_t kNoPromiseKeeper = -25136;
constexpr std::uint32_t kModified = 1, kClientIsOwner = 2;
constexpr std::uint32_t kFlavorPromised = 1u << 9;
constexpr std::string_view kClipboardName = "com.apple.pasteboard.clipboard";
constexpr std::string_view kUtf8Text = "public.utf8-plain-text";
constexpr std::string_view kUtf16Text = "public.utf16-plain-text";
constexpr std::string_view kPicture = "public.tiff";  // a PNG inside: see image_io.cc
constexpr std::string_view kPngStart = "\x89PNG";
// Qt's name for a MIME type the Mac has none for, with "--" for the slash.
constexpr std::string_view kQtFlavor = "com.trolltech.anymime.application--";
constexpr std::string_view kHostType = "application/";
constexpr std::string_view kRobloxFormat = "x-roblox";

using PromiseKeeper = std::int32_t (*)(Id board, void* item, Id flavor, void* context);

struct Flavor {
    std::string type;
    Id data = nullptr;  // retained; null while promised
    std::uint32_t flags = 0;
    bool on_host = false;
};
struct Item {
    void* id;
    std::vector<Flavor> flavors;
};
struct Board {
    std::string name;
    bool clipboard = false;
    std::recursive_mutex mutex;
    std::vector<Item> items;
    bool owner = false;
    std::string host_text;  // the host clipboard as last seen or written
    std::optional<std::uint64_t> host_changes;
    // What the last clear removed from the host. Clipboard managers put it back; that is not a new copy.
    std::string cleared_text;
    PromiseKeeper keeper = nullptr;
    void* keeper_context = nullptr;
    bool resolve_queued = false;
    bool resolving = false;

    void clear() {
        for (Item& item : items) {
            for (Flavor& flavor : item.flavors) objc::release(flavor.data);
        }
        items.clear();
    }
    bool holds_host_formats() const {
        return std::ranges::any_of(items, [](const Item& item) {
            return std::ranges::any_of(item.flavors, [](const Flavor& flavor) { return flavor.on_host; });
        });
    }
    Item* find(void* id) {
        for (Item& item : items) {
            if (item.id == id) return &item;
        }
        return nullptr;
    }
};

fnd::Class g_board_class;

Board& board_of(Id self) { return *fnd::state<Board>(self); }

void board_dealloc(Id self, objc::Sel) {
    Board* board = fnd::state<Board>(self);
    board->clear();
    delete board;
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

bool is_text(std::string_view type) { return type == kUtf8Text || type == kUtf16Text; }

std::string host_type_of(std::string_view flavor) {
    if (!flavor.starts_with(kQtFlavor)) return {};
    flavor.remove_prefix(kQtFlavor.size());
    return flavor.starts_with(kRobloxFormat) ? std::string(kHostType) + std::string(flavor) : std::string();
}

std::vector<std::string> roblox_types_on_host() {
    std::vector<std::string> types = appkit_backend().clipboard_types();
    std::erase_if(types, [](std::string_view type) {
        return !type.starts_with(kHostType) || !type.substr(kHostType.size()).starts_with(kRobloxFormat);
    });
    return types;
}

std::string text_of(std::string_view type, Id data) {
    const std::string_view bytes = fnd::data_view(data);
    if (type == kUtf8Text) return std::string(bytes);
    std::u16string wide(bytes.size() / 2, u'\0');
    std::memcpy(wide.data(), bytes.data(), wide.size() * 2);
    return fnd::utf8_of(fnd::string_from(std::move(wide)));
}

Id data_for(std::string_view type, const std::string& text) {
    if (type == kUtf8Text) return fnd::new_data_from(text.data(), text.size());
    const std::u16string wide = fnd::utf16_of(fnd::string_utf8(text));
    return fnd::new_data_from(wide.data(), wide.size() * 2);
}

// The caller holds the lock.
void adopt_host(Board& board, std::string text, const std::vector<std::string>& types) {
    board.clear();
    board.owner = false;
    board.cleared_text.clear();
    board.host_text = std::move(text);
    if (board.host_text.empty() && types.empty()) return;
    Item item{reinterpret_cast<void*>(std::uintptr_t{1}), {}};
    for (const std::string& type : types) {
        item.flavors.push_back(
            {.type = std::string(kQtFlavor) + type.substr(kHostType.size()), .data = nullptr, .on_host = true});
    }
    if (!board.host_text.empty()) {
        for (std::string_view type : {kUtf8Text, kUtf16Text}) {
            item.flavors.push_back({.type = std::string(type), .data = data_for(type, board.host_text)});
        }
    }
    board.items.push_back(std::move(item));
}

void write_host_text(Board& board, const std::string& text) {
    board.host_text = text;
    appkit_backend().set_clipboard(text);
}

// The caller holds the lock. The host takes a copy whole, so its text and formats go together.
void write_host_copy(Board& board) {
    std::string text, picture;
    std::vector<ClipboardFormat> formats;
    for (const Item& item : board.items) {
        for (const Flavor& flavor : item.flavors) {
            if (flavor.data == nullptr) continue;
            if (is_text(flavor.type)) {
                text = text_of(flavor.type, flavor.data);
            } else if (flavor.type == kPicture) {
                picture = fnd::data_view(flavor.data);
            } else if (std::string type = host_type_of(flavor.type); !type.empty()) {
                formats.push_back({std::move(type), std::string(fnd::data_view(flavor.data))});
            }
        }
    }
    if (text.empty() && formats.empty()) return;
    board.cleared_text.clear();
    if (formats.empty()) {
        write_host_text(board, text);
        return;
    }
    if (text.empty() && picture.starts_with(kPngStart)) formats.push_back({"image/png", std::move(picture)});
    board.host_text = text;
    appkit_backend().set_clipboard_formats(text, std::move(formats));
    board.host_changes = appkit_backend().clipboard_changes();
}

// The host holds text or a picture, and text wins.
void write_host_picture(Board& board, Id data) {
    const std::string_view png = fnd::data_view(data);
    if (!png.starts_with(kPngStart)) return;
    for (const Item& item : board.items) {
        if (std::ranges::any_of(item.flavors, [](const Flavor& flavor) { return is_text(flavor.type); })) return;
    }
    for (const Item& item : board.items) {
        if (std::ranges::any_of(item.flavors, [](const Flavor& flavor) {
                return flavor.data != nullptr && !host_type_of(flavor.type).empty();
            })) {
            if (!board.resolving) write_host_copy(board);
            return;
        }
    }
    board.cleared_text.clear();
    appkit_backend().set_clipboard_image(std::string(png));
}

Id board_named(const std::string& name) {
    static std::mutex mutex;
    static std::map<std::string, Id> boards;
    const std::lock_guard lock(mutex);
    Id& slot = boards[name];
    if (slot == nullptr) {
        slot = fnd::make_instance(g_board_class);
        auto* board = new Board;
        board->name = name;
        board->clipboard = name == kClipboardName;
        fnd::state_slot(slot) = board;
    }
    return objc::retain(slot);
}

std::int32_t pasteboard_create(Id name, Id* out) {
    if (out == nullptr) return kParamErr;
    static std::atomic<std::uint64_t> unique{0};
    if (name != nullptr) {
        *out = board_named(fnd::utf8_of(name));
        return kNoErr;
    }
    Id self = fnd::make_instance(g_board_class);
    auto* board = new Board;
    board->name = "com.nightcap.pasteboard.unique." + std::to_string(++unique);
    fnd::state_slot(self) = board;
    *out = self;
    return kNoErr;
}

std::uint32_t pasteboard_synchronize(Id self) {
    if (self == nullptr) return 0;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    if (board.clipboard) {
        const std::uint64_t changes = appkit_backend().clipboard_changes();
        std::vector<std::string> types;
        bool formats_gone = false;
        if (std::exchange(board.host_changes, changes) != changes) {
            types = roblox_types_on_host();
            formats_gone = types.empty() && board.holds_host_formats();
        }
        std::string text = appkit_backend().clipboard();
        const bool put_back = board.owner && !text.empty() && text == board.cleared_text;
        // Two copies of different instances can have the same text, or none.
        if (!put_back && (!types.empty() || formats_gone || text != board.host_text)) {
            adopt_host(board, std::move(text), types);
            return kModified;
        }
    }
    return board.owner ? kClientIsOwner : 0;
}

std::int32_t pasteboard_clear(Id self) {
    if (self == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    board.clear();
    board.owner = true;
    if (board.clipboard) {
        if (std::string text = appkit_backend().clipboard(); !text.empty()) board.cleared_text = std::move(text);
        write_host_text(board, "");
        // Else synchronize takes the client's next copy for another program's.
        board.host_changes = appkit_backend().clipboard_changes();
    }
    return kNoErr;
}

std::int32_t pasteboard_copy_name(Id self, Id* out) {
    if (self == nullptr || out == nullptr) return kParamErr;
    *out = fnd::new_string_utf8(board_of(self).name);
    return kNoErr;
}

std::int32_t pasteboard_item_count(Id self, unsigned long* out) {
    if (self == nullptr || out == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    *out = board.items.size();
    return kNoErr;
}

std::int32_t pasteboard_item_identifier(Id self, long index, void** out) {
    if (self == nullptr || out == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    if (index < 1 || static_cast<std::size_t>(index) > board.items.size()) return kBadIndex;
    *out = board.items[static_cast<std::size_t>(index - 1)].id;
    return kNoErr;
}

std::int32_t pasteboard_copy_flavors(Id self, void* id, Id* out) {
    if (self == nullptr || out == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    const Item* item = board.find(id);
    if (item == nullptr) return kBadItem;
    std::vector<Id> types;
    for (const Flavor& flavor : item->flavors) types.push_back(fnd::string_utf8(flavor.type));
    *out = fnd::new_array(types);
    return kNoErr;
}

std::int32_t pasteboard_flavor_flags(Id self, void* id, Id type, std::uint32_t* out) {
    if (self == nullptr || type == nullptr || out == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    Item* item = board.find(id);
    if (item == nullptr) return kBadItem;
    const std::string name = fnd::utf8_of(type);
    for (const Flavor& flavor : item->flavors) {
        if (flavor.type == name) {
            *out = flavor.flags | (flavor.data == nullptr ? kFlavorPromised : 0);
            return kNoErr;
        }
    }
    return kBadFlavor;
}

// Runs the keeper unlocked: it answers by putting the flavor's data.
std::int32_t keep_promise(Id self, Board& board, void* id, const std::string& type) {
    PromiseKeeper keeper;
    void* context;
    {
        const std::lock_guard lock(board.mutex);
        keeper = board.keeper;
        context = board.keeper_context;
    }
    if (keeper == nullptr) return kNoPromiseKeeper;
    return keeper(self, id, fnd::string_utf8(type), context);
}

std::int32_t pasteboard_copy_flavor_data(Id self, void* id, Id type, Id* out) {
    if (self == nullptr || type == nullptr || out == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::string name = fnd::utf8_of(type);
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool promised = false;
        // Fetched only now: another program sends it, and Qt asks what there is far more often than it pastes.
        {
            const std::lock_guard lock(board.mutex);
            Item* item = board.find(id);
            if (item == nullptr) return kBadItem;
            for (Flavor& flavor : item->flavors) {
                if (flavor.type != name) continue;
                if (flavor.on_host && flavor.data == nullptr) {
                    const std::string bytes = appkit_backend().clipboard_data(host_type_of(name));
                    if (bytes.empty()) return kBadFlavor;
                    flavor.data = fnd::new_data_from(bytes.data(), bytes.size());
                }
                if (flavor.data != nullptr) {
                    *out = objc::retain(flavor.data);
                    return kNoErr;
                }
                promised = true;
            }
        }
        if (!promised) return kBadFlavor;
        if (attempt == 0) {
            if (const std::int32_t status = keep_promise(self, board, id, name); status != kNoErr) return status;
        }
    }
    return kBadFlavor;
}

bool goes_to_host(std::string_view type) { return is_text(type) || type == kPicture || !host_type_of(type).empty(); }

void resolve_host_promises(void* raw) {
    Id self = static_cast<Id>(raw);
    Board& board = board_of(self);
    std::vector<std::pair<void*, std::string>> pending;
    {
        const std::lock_guard lock(board.mutex);
        board.resolve_queued = false;
        for (const Item& item : board.items) {
            for (const Flavor& flavor : item.flavors) {
                if (flavor.data == nullptr && !flavor.on_host && goes_to_host(flavor.type))
                    pending.emplace_back(item.id, flavor.type);
            }
        }
        board.resolving = true;
    }
    for (const auto& [id, type] : pending) keep_promise(self, board, id, type);
    {
        const std::lock_guard lock(board.mutex);
        board.resolving = false;
        if (board.owner) write_host_copy(board);
    }
    objc::release(self);
}

std::int32_t pasteboard_put_flavor(Id self, void* id, Id type, Id data, std::uint32_t flags) {
    if (self == nullptr || type == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    if (!board.owner) return kNotOwner;
    const std::string name = fnd::utf8_of(type);
    Item* item = board.find(id);
    if (item == nullptr) item = &board.items.emplace_back(Item{id, {}});
    Flavor* flavor = nullptr;
    for (Flavor& existing : item->flavors) {
        if (existing.type == name) flavor = &existing;
    }
    if (flavor != nullptr && (flavor->data != nullptr || data == nullptr)) return kDuplicateFlavor;
    if (flavor == nullptr) flavor = &item->flavors.emplace_back(Flavor{.type = name, .flags = flags});
    flavor->data = data != nullptr ? objc::retain(data) : nullptr;
    if (!board.clipboard || !goes_to_host(name)) return kNoErr;
    if (data != nullptr && name == kPicture) {
        write_host_picture(board, data);
    } else if (data != nullptr) {
        if (!board.resolving) write_host_copy(board);
    } else if (!board.resolve_queued) {
        // Qt records its promise after this call returns; resolve once it has.
        board.resolve_queued = true;
        queue_async_f(main_queue_object(), objc::retain(self), resolve_host_promises);
    }
    return kNoErr;
}

std::int32_t pasteboard_set_promise_keeper(Id self, PromiseKeeper keeper, void* context) {
    if (self == nullptr) return kParamErr;
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    board.keeper = keeper;
    board.keeper_context = context;
    return kNoErr;
}

std::int32_t pasteboard_resolve_promises(Id self) {
    if (self == nullptr) return kParamErr;
    if (reinterpret_cast<std::intptr_t>(self) == -1) return kNoErr;
    Board& board = board_of(self);
    std::vector<std::pair<void*, std::string>> pending;
    {
        const std::lock_guard lock(board.mutex);
        for (const Item& item : board.items) {
            for (const Flavor& flavor : item.flavors) {
                if (flavor.data == nullptr && !flavor.on_host) pending.emplace_back(item.id, flavor.type);
            }
        }
    }
    for (const auto& [id, type] : pending) {
        if (const std::int32_t status = keep_promise(self, board, id, type); status != kNoErr) return status;
    }
    return kNoErr;
}

struct Rect {
    double x, y, width, height;
};
Rect* hi_shape_get_bounds(Id shape, Rect* out) {
    if (out == nullptr) return out;
    double bounds[4];
    *out = hi_shape_bounds(shape, bounds) ? Rect{bounds[0], bounds[1], bounds[2], bounds[3]} : Rect{};
    return out;
}

}  // namespace

void ak::fill_drag_board(const std::vector<std::string>& files, const std::string& text) {
    if (g_board_class == nullptr) return;
    Id self = board_named("Apple CFPasteboard drag");
    Board& board = board_of(self);
    const std::lock_guard lock(board.mutex);
    board.clear();
    board.owner = false;
    std::uintptr_t id = 0;
    for (const std::string& file : files) {
        const Id url = fnd::cmsg(objc::class_named("NSURL"), "fileURLWithPath:", fnd::string_utf8(file));
        const std::string link = fnd::utf8_of(fnd::msg(url, "absoluteString"));
        board.items.push_back(
            {reinterpret_cast<void*>(++id), {{"public.file-url", fnd::new_data_from(link.data(), link.size()), 0}}});
    }
    if (files.empty() && !text.empty()) {
        Item item{reinterpret_cast<void*>(++id), {}};
        for (std::string_view type : {kUtf8Text, kUtf16Text})
            item.flavors.push_back({std::string(type), data_for(type, text), 0});
        board.items.push_back(std::move(item));
    }
    objc::release(self);
}

loader::HostLibrary make_applicationservices() {
    static std::once_flag once;
    std::call_once(once, [] {
        ensure_foundation_defined();
        g_board_class = fnd::Builder("NCPasteboard", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("dealloc", board_dealloc)
                            .finish();
    });
    loader::HostLibrary library{std::string(kApplicationServicesInstallName)};
    define(library, "_PasteboardCreate", &pasteboard_create);
    define(library, "_PasteboardSynchronize", &pasteboard_synchronize);
    define(library, "_PasteboardClear", &pasteboard_clear);
    define(library, "_PasteboardCopyName", &pasteboard_copy_name);
    define(library, "_PasteboardGetItemCount", &pasteboard_item_count);
    define(library, "_PasteboardGetItemIdentifier", &pasteboard_item_identifier);
    define(library, "_PasteboardCopyItemFlavors", &pasteboard_copy_flavors);
    define(library, "_PasteboardGetItemFlavorFlags", &pasteboard_flavor_flags);
    define(library, "_PasteboardCopyItemFlavorData", &pasteboard_copy_flavor_data);
    define(library, "_PasteboardPutItemFlavor", &pasteboard_put_flavor);
    define(library, "_PasteboardSetPromiseKeeper", &pasteboard_set_promise_keeper);
    define(library, "_PasteboardResolvePromises", &pasteboard_resolve_promises);
    define(library, "_HIShapeGetBounds", &hi_shape_get_bounds);
    register_printing(library);
    define_icon_drawing(library);
    return library;
}

}  // namespace nightcap::darwin
