// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <mutex>
#include <vector>

#include "coretext/text.h"
#include "registry.h"

namespace nightcap::darwin::text {

namespace {

using fnd::Id;

constexpr unsigned long kGraphicsFontTypeId = 0x7002;
constexpr unsigned long kDataProviderTypeId = 0x7003;

fnd::Class g_font_class;
fnd::Class g_provider_class;

struct FontState {
    FaceRef face;
};
struct ProviderState {
    std::vector<std::uint8_t> bytes;
};

template <typename State>
void dealloc(Id self, objc::Sel) {
    delete fnd::state<State>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
unsigned long font_type(Id, objc::Sel) { return kGraphicsFontTypeId; }
unsigned long provider_type(Id, objc::Sel) { return kDataProviderTypeId; }

Id new_provider(std::vector<std::uint8_t> bytes) {
    Id self = fnd::make_instance(g_provider_class);
    fnd::state_slot(self) = new ProviderState{std::move(bytes)};
    return self;
}

Id provider_with_cfdata(Id data) {
    if (data == nullptr) return nullptr;
    const std::string_view view = fnd::data_view(data);
    return new_provider({view.begin(), view.end()});
}

using ReleaseData = void (*)(void* info, const void* data, std::size_t size);
Id provider_with_data(void* info, const void* data, std::size_t size, ReleaseData release) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    Id provider =
        new_provider(bytes != nullptr ? std::vector<std::uint8_t>(bytes, bytes + size) : std::vector<std::uint8_t>{});
    // The bytes are copied, so the caller's buffer can go now.
    if (release != nullptr) release(info, data, size);
    return provider;
}

void release_object(Id object) {
    if (object != nullptr) objc::release(object);
}
Id retain_object(Id object) { return object != nullptr ? objc::retain(object) : nullptr; }

Id font_from_provider(Id provider) {
    if (!fnd::is_kind(provider, g_provider_class)) return nullptr;
    std::vector<FaceRef> faces = faces_in_data(fnd::state<ProviderState>(provider)->bytes);
    return faces.empty() ? nullptr : new_graphics_font(faces.front());
}

Id font_postscript_name(Id font) {
    const FaceRef face = face_of_graphics_font(font);
    return face != nullptr ? fnd::new_string_utf8(face->info().postscript_name) : nullptr;
}

Id font_table(Id font, std::uint32_t tag) {
    const FaceRef face = face_of_graphics_font(font);
    if (face == nullptr) return nullptr;
    const auto bytes = face->table(tag);
    return bytes ? fnd::new_data_from(bytes->data(), bytes->size()) : nullptr;
}

}  // namespace

void ensure_graphics_font_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_font_class = fnd::Builder("CGFont", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", dealloc<FontState>)
                           .method("_cfTypeID", font_type)
                           .finish();
        g_provider_class = fnd::Builder("CGDataProvider", &objc::g_nsobject_class)
                               .ivar("_impl")
                               .method("dealloc", dealloc<ProviderState>)
                               .method("_cfTypeID", provider_type)
                               .finish();
    });
}

Id new_graphics_font(FaceRef face) {
    if (face == nullptr) return nullptr;
    ensure_graphics_font_classes();
    Id self = fnd::make_instance(g_font_class);
    fnd::state_slot(self) = new FontState{std::move(face)};
    return self;
}

FaceRef face_of_graphics_font(Id font) {
    return fnd::is_kind(font, g_font_class) ? fnd::state<FontState>(font)->face : nullptr;
}

const std::vector<std::uint8_t>* provider_bytes(Id provider) {
    ensure_graphics_font_classes();
    return fnd::is_kind(provider, g_provider_class) ? &fnd::state<ProviderState>(provider)->bytes : nullptr;
}

void define_graphics_fonts(loader::HostLibrary& library) {
    ensure_graphics_font_classes();
    define(library, "_CGDataProviderCreateWithCFData", &provider_with_cfdata);
    define(library, "_CGDataProviderCreateWithData", &provider_with_data);
    define(library, "_CGDataProviderRelease", &release_object);
    define(library, "_CGFontCreateWithDataProvider", &font_from_provider);
    define(library, "_CGFontRetain", &retain_object);
    define(library, "_CGFontRelease", &release_object);
    define(library, "_CGFontCopyPostScriptName", &font_postscript_name);
    define(library, "_CGFontCopyTableForTag", &font_table);
}

}  // namespace nightcap::darwin::text
