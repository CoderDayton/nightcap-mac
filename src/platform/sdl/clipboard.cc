// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/sdl/clipboard.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>

#include <atomic>
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>

#include "error.h"

namespace nightcap::platform {
namespace {

struct SdlFree {
    void operator()(void* memory) const { SDL_free(memory); }
};

using Formats = std::vector<std::pair<std::string, std::string>>;

// What SDL offers its own text as.
constexpr const char* kTextTypes[] = {"text/plain;charset=utf-8", "text/plain", "TEXT", "UTF8_STRING", "STRING"};
// SDL sends X11 a format in one request, and the server refuses one over 16 MiB.
constexpr std::size_t kX11Limit = std::size_t{15} << 20;

std::atomic<std::uint64_t> g_changes{0};

bool SDLCALL CountChange(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_CLIPBOARD_UPDATE && !event->clipboard.owner) ++g_changes;
    return true;
}

}

Result<std::string> ReadClipboardText() {
    SDL_ClearError();
    const std::unique_ptr<char, SdlFree> text(SDL_GetClipboardText());
    if (!text) return SdlFailure("SDL_GetClipboardText");
    return std::string(text.get());
}

Result<void> WriteClipboardText(const std::string& text) {
    if (!SDL_SetClipboardText(text.c_str())) return SdlFailure("SDL_SetClipboardText");
    return {};
}

Result<void> WriteClipboardPng(std::string png) {
    const char* type = "image/png";
    const auto read = [](void* held, const char*, std::size_t* size) -> const void* {
        const auto* bytes = static_cast<const std::string*>(held);
        *size = bytes->size();
        return bytes->data();
    };
    // SDL holds the bytes until the clipboard changes, also when the call fails.
    const auto drop = [](void* held) { delete static_cast<std::string*>(held); };
    if (!SDL_SetClipboardData(read, drop, new std::string(std::move(png)), &type, 1))
        return SdlFailure("SDL_SetClipboardData");
    return {};
}

Result<void> WriteClipboardFormats(const std::string& text, Formats formats) {
    std::string left_out;
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::string_view(driver) == "x11") {
        std::erase_if(formats, [&](const auto& format) {
            if (format.second.size() <= kX11Limit) return false;
            left_out = format.first + " is too large for the X11 clipboard: " + std::to_string(format.second.size()) +
                       " bytes";
            return true;
        });
    }
    if (!text.empty()) {
        for (const char* type : kTextTypes) formats.emplace_back(type, text);
    }
    auto held = std::make_unique<Formats>(std::move(formats));
    std::vector<const char*> types;
    for (const auto& [type, bytes] : *held) types.push_back(type.c_str());
    const auto read = [](void* all, const char* wanted, std::size_t* size) -> const void* {
        for (const auto& [type, bytes] : *static_cast<const Formats*>(all)) {
            if (wanted == nullptr || type != wanted) continue;
            *size = bytes.size();
            return bytes.data();
        }
        *size = 0;
        return nullptr;
    };
    const auto drop = [](void* all) { delete static_cast<Formats*>(all); };
    if (types.empty()) {
        if (!SDL_ClearClipboardData()) return SdlFailure("SDL_ClearClipboardData");
    } else if (!SDL_SetClipboardData(read, drop, held.release(), types.data(), types.size())) {
        return SdlFailure("SDL_SetClipboardData");
    }
    if (!left_out.empty()) return fail(left_out);
    return {};
}

Result<std::string> ReadClipboardFormat(const std::string& type) {
    SDL_ClearError();
    std::size_t size = 0;
    const std::unique_ptr<void, SdlFree> bytes(SDL_GetClipboardData(type.c_str(), &size));
    if (!bytes) return SdlFailure("SDL_GetClipboardData");
    // On Wayland SDL returns what had arrived when the sender stalls, and only its error says so.
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::string_view(driver) == "wayland" && *SDL_GetError() != '\0')
        return SdlFailure("SDL_GetClipboardData");
    return std::string(static_cast<const char*>(bytes.get()), size);
}

std::vector<std::string> ClipboardTypes() {
    std::size_t count = 0;
    const std::unique_ptr<char*, SdlFree> types(SDL_GetClipboardMimeTypes(&count));
    if (!types) return {};
    return {types.get(), types.get() + count};
}

std::uint64_t ClipboardChanges() {
    static const bool watching = SDL_AddEventWatch(CountChange, nullptr);
    static_cast<void>(watching);
    return g_changes.load();
}

}
