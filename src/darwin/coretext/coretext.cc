// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "coretext/text.h"
#include "foundation/fnd_url.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/security.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;
using text::FaceInfo;
using text::FaceRef;

constexpr unsigned long kFontTypeId = 4001;
constexpr unsigned long kRunTypeId = 4002;
constexpr unsigned long kDescriptorTypeId = 4003;
constexpr double kDefaultSize = 12.0;

constexpr std::uint32_t kItalicTrait = 1u << 0, kBoldTrait = 1u << 1, kExpandedTrait = 1u << 5,
                        kCondensedTrait = 1u << 6, kMonoSpaceTrait = 1u << 10, kColorGlyphsTrait = 1u << 13;

struct Point {
    double x, y;
};
struct Size {
    double width, height;
};
struct Rect {
    Point origin;
    Size size;
};
struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
};

// Exported CFString constants; the client only compares them with ours.
struct Keys {
    Id name, display_name, family, style, traits, size, url, languages, cascade, features, symbolic, weight, width,
        slant, copyright_name, family_name, subfamily_name, style_name, unique_name, full_name, postscript_name;
};
const Keys& keys() {
    static const Keys k{
        fnd::constant_string("NSFontNameAttribute"),
        fnd::constant_string("NSCTFontDisplayNameAttribute"),
        fnd::constant_string("NSFontFamilyAttribute"),
        fnd::constant_string("NSFontFaceAttribute"),
        fnd::constant_string("NSCTFontTraitsAttribute"),
        fnd::constant_string("NSFontSizeAttribute"),
        fnd::constant_string("NSCTFontFileURLAttribute"),
        fnd::constant_string("NSCTFontLanguagesAttribute"),
        fnd::constant_string("NSCTFontCascadeListAttribute"),
        fnd::constant_string("NSCTFontFeatureSettingsAttribute"),
        fnd::constant_string("NSCTFontSymbolicTrait"),
        fnd::constant_string("NSCTFontWeightTrait"),
        fnd::constant_string("NSCTFontProportionTrait"),
        fnd::constant_string("NSCTFontSlantTrait"),
        fnd::constant_string("CTFontCopyrightName"),
        fnd::constant_string("CTFontFamilyName"),
        fnd::constant_string("CTFontSubFamilyName"),
        fnd::constant_string("CTFontStyleName"),
        fnd::constant_string("CTFontUniqueName"),
        fnd::constant_string("CTFontFullName"),
        fnd::constant_string("CTFontPostScriptName"),
    };
    return k;
}

fnd::Class g_font_class;
fnd::Class g_descriptor_class;

struct DescriptorState {
    Id attributes = nullptr;
    std::optional<FaceInfo> face;
    FaceRef memory;
};
struct FontState {
    FaceRef face;
    double size = kDefaultSize;
    Matrix matrix;
};

template <typename State>
void dealloc(Id self, objc::Sel) {
    delete fnd::state<State>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
void descriptor_dealloc(Id self, objc::Sel sel) {
    if (auto* state = fnd::state<DescriptorState>(self); state != nullptr && state->attributes != nullptr)
        objc::release(state->attributes);
    dealloc<DescriptorState>(self, sel);
}
unsigned long font_type(Id, objc::Sel) { return kFontTypeId; }
unsigned long descriptor_type(Id, objc::Sel) { return kDescriptorTypeId; }

void ensure_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_font_class = fnd::Builder("CTFont", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", dealloc<FontState>)
                           .method("_cfTypeID", font_type)
                           .finish();
        g_descriptor_class = fnd::Builder("CTFontDescriptor", &objc::g_nsobject_class)
                                 .ivar("_impl")
                                 .method("dealloc", descriptor_dealloc)
                                 .method("_cfTypeID", descriptor_type)
                                 .finish();
    });
}

FontState* font_of(Id font) { return fnd::is_kind(font, g_font_class) ? fnd::state<FontState>(font) : nullptr; }
DescriptorState* descriptor_of(Id descriptor) {
    return fnd::is_kind(descriptor, g_descriptor_class) ? fnd::state<DescriptorState>(descriptor) : nullptr;
}

Id lookup(Id dictionary, Id key) {
    return dictionary != nullptr ? fnd::msg(dictionary, "objectForKey:", key) : nullptr;
}
std::string string_value(Id dictionary, Id key) {
    Id value = lookup(dictionary, key);
    return value != nullptr ? fnd::utf8_of(value) : std::string();
}
double double_value(Id number, double fallback) {
    return number != nullptr ? fnd::msg<double>(number, "doubleValue") : fallback;
}

std::uint32_t symbolic_traits(const FaceInfo& info) {
    std::uint32_t traits = 0;
    if (info.italic) traits |= kItalicTrait;
    if (info.bold) traits |= kBoldTrait;
    if (info.width > 0.1) traits |= kExpandedTrait;
    if (info.width < -0.1) traits |= kCondensedTrait;
    if (info.monospace) traits |= kMonoSpaceTrait;
    if (info.color) traits |= kColorGlyphsTrait;
    return traits;
}

// fnd's numbers come back owned; the dictionary keeps its own reference.
Id new_dictionary_releasing(const std::vector<std::pair<Id, Id>>& entries, std::initializer_list<Id> owned) {
    Id dictionary = fnd::new_dictionary_from(entries);
    for (Id value : owned) objc::release(value);
    return dictionary;
}

Id new_traits(const FaceInfo& info) {
    const Keys& k = keys();
    Id symbolic = fnd::number_integer(symbolic_traits(info)), weight = fnd::number_double(info.weight),
       width = fnd::number_double(info.width), slant = fnd::number_double(info.slant);
    return new_dictionary_releasing({{k.symbolic, symbolic}, {k.weight, weight}, {k.width, width}, {k.slant, slant}},
                                    {symbolic, weight, width, slant});
}

Id new_attributes(const FaceInfo& info, double size) {
    const Keys& k = keys();
    Id traits = new_traits(info);
    std::vector<std::pair<Id, Id>> entries{
        {k.name, fnd::string_utf8(info.postscript_name.empty() ? info.full_name : info.postscript_name)},
        {k.display_name, fnd::string_utf8(info.full_name)},
        {k.family, fnd::string_utf8(info.family)},
        {k.style, fnd::string_utf8(info.style)},
        {k.traits, traits},
    };
    Id size_number = size > 0 ? fnd::number_double(size) : nullptr;
    if (size_number != nullptr) entries.emplace_back(k.size, size_number);
    if (!info.path.empty()) entries.emplace_back(k.url, objc::autorelease(fnd::new_url_from_path(info.path)));
    if (!info.languages.empty()) {
        std::vector<Id> languages;
        languages.reserve(info.languages.size());
        for (const std::string& code : info.languages) languages.push_back(fnd::string_utf8(code));
        entries.emplace_back(k.languages, fnd::array_from(languages));
    }
    return new_dictionary_releasing(entries, {traits, size_number});
}

Id new_descriptor(Id owned_attributes, std::optional<FaceInfo> face, FaceRef memory) {
    ensure_classes();
    Id self = fnd::make_instance(g_descriptor_class);
    fnd::state_slot(self) = new DescriptorState{owned_attributes, std::move(face), std::move(memory)};
    return self;
}
Id new_descriptor_for(const FaceInfo& info, double size = 0) {
    return new_descriptor(new_attributes(info, size), info, nullptr);
}
Id new_descriptor_for(const FaceRef& memory, double size = 0) {
    return new_descriptor(new_attributes(memory->info(), size), memory->info(), memory);
}

// Owned items in, an owned array out holding the only references.
Id new_array_taking(const std::vector<Id>& owned) {
    Id array = fnd::new_array(owned);
    for (Id item : owned) objc::release(item);
    return array;
}

Id new_font(FaceRef face, double size, const Matrix* matrix) {
    if (face == nullptr) return nullptr;
    ensure_classes();
    Id self = fnd::make_instance(g_font_class);
    auto* state = new FontState{std::move(face), size > 0 ? size : kDefaultSize, {}};
    if (matrix != nullptr) state->matrix = *matrix;
    fnd::state_slot(self) = state;
    return self;
}

struct Wanted {
    double weight = 0;
    bool italic = false;
    std::string style;
};
Wanted wanted_from(Id attributes) {
    const Keys& k = keys();
    Wanted wanted;
    wanted.style = string_value(attributes, k.style);
    Id traits = lookup(attributes, k.traits);
    const auto symbolic = static_cast<std::uint32_t>(fnd::msg<long long>(lookup(traits, k.symbolic), "longLongValue"));
    wanted.weight = double_value(lookup(traits, k.weight), (symbolic & kBoldTrait) != 0 ? 0.4 : 0.0);
    wanted.italic = (symbolic & kItalicTrait) != 0 || double_value(lookup(traits, k.slant), 0) > 0;
    return wanted;
}

bool same_text(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

const FaceInfo* closest(const std::vector<FaceInfo>& faces, const Wanted& wanted) {
    const FaceInfo* best = nullptr;
    double best_score = 0;
    for (const FaceInfo& face : faces) {
        if (!wanted.style.empty() && same_text(face.style, wanted.style)) return &face;
        const double score = std::abs(face.weight - wanted.weight) + (face.italic != wanted.italic ? 1.0 : 0.0) +
                             std::abs(face.width) * 0.5;
        if (best == nullptr || score < best_score) best = &face, best_score = score;
    }
    return best;
}

std::string url_path(Id url) { return url != nullptr ? fnd::utf8_of(fnd::msg(url, "path")) : std::string(); }

// The installed face the attributes name, or nothing when none is installed.
std::optional<FaceInfo> installed_match(Id attributes) {
    const Keys& k = keys();
    if (const std::string name = string_value(attributes, k.name); !name.empty()) {
        if (auto face = text::face_named(name)) return face;
    }
    if (const std::string path = url_path(lookup(attributes, k.url)); !path.empty()) {
        std::vector<FaceInfo> faces = text::faces_in_file(path);
        if (!faces.empty()) return faces.front();
    }
    if (const std::string family = string_value(attributes, k.family); !family.empty()) {
        const std::vector<FaceInfo> faces = text::faces_of(family);
        if (const FaceInfo* face = closest(faces, wanted_from(attributes))) return *face;
    }
    return std::nullopt;
}

// What CTFontCreateWithFontDescriptor draws with: the match, else fontconfig's substitute.
FaceRef face_for(const DescriptorState& state) {
    if (state.memory != nullptr) return state.memory;
    if (state.face) return text::open_face(*state.face);
    if (auto face = installed_match(state.attributes)) return text::open_face(*face);
    const Keys& k = keys();
    std::string family = string_value(state.attributes, k.family);
    if (family.empty()) family = string_value(state.attributes, k.name);
    const Wanted wanted = wanted_from(state.attributes);
    const auto substitute =
        text::best_match(family.empty() ? "sans-serif" : family, wanted.weight >= 0.3, wanted.italic);
    return substitute ? text::open_face(*substitute) : nullptr;
}

Id descriptor_with_attributes(Id attributes) {
    return new_descriptor(attributes != nullptr ? fnd::msg(attributes, "copy") : fnd::new_dictionary_from({}),
                          std::nullopt, nullptr);
}

Id descriptor_with_name_and_size(Id name, double size) {
    const Keys& k = keys();
    std::vector<std::pair<Id, Id>> entries{{k.name, name}};
    Id size_number = size > 0 ? fnd::number_double(size) : nullptr;
    if (size_number != nullptr) entries.emplace_back(k.size, size_number);
    return new_descriptor(new_dictionary_releasing(entries, {size_number}), std::nullopt, nullptr);
}

Id descriptor_copy_attribute(Id descriptor, Id attribute) {
    const DescriptorState* state = descriptor_of(descriptor);
    Id value = state != nullptr ? lookup(state->attributes, attribute) : nullptr;
    return value != nullptr ? objc::retain(value) : nullptr;
}

Id descriptor_copy_with_attributes(Id descriptor, Id attributes) {
    const DescriptorState* state = descriptor_of(descriptor);
    if (state == nullptr) return descriptor_with_attributes(attributes);
    Id merged = fnd::msg(state->attributes, "mutableCopy");
    if (attributes != nullptr) fnd::msg<void>(merged, "addEntriesFromDictionary:", attributes);
    const Keys& k = keys();
    bool same_face = true;
    for (Id key : {k.name, k.family, k.style, k.traits, k.url}) {
        if (lookup(attributes, key) != nullptr) same_face = false;
    }
    return new_descriptor(merged, same_face ? state->face : std::nullopt, same_face ? state->memory : nullptr);
}

Id descriptor_matching(Id descriptor, Id) {
    const DescriptorState* state = descriptor_of(descriptor);
    if (state == nullptr) return nullptr;
    if (state->memory != nullptr) return new_descriptor_for(state->memory);
    if (state->face) return new_descriptor_for(*state->face);
    const auto face = installed_match(state->attributes);
    return face ? new_descriptor_for(*face) : nullptr;
}

Id descriptors_matching(Id descriptor, Id mandatory) {
    const DescriptorState* state = descriptor_of(descriptor);
    if (state == nullptr) return nullptr;
    const Keys& k = keys();
    bool family_only = !state->face && state->memory == nullptr;
    for (Id key : {k.name, k.url, k.style, k.traits}) {
        if (lookup(state->attributes, key) != nullptr) family_only = false;
    }
    std::vector<Id> found;
    if (family_only) {
        for (const FaceInfo& face : text::faces_of(string_value(state->attributes, k.family)))
            found.push_back(new_descriptor_for(face));
    } else if (Id match = descriptor_matching(descriptor, mandatory)) {
        found.push_back(match);
    }
    return found.empty() ? nullptr : new_array_taking(found);
}

Id font_with_descriptor(Id descriptor, double size, const Matrix* matrix) {
    const DescriptorState* state = descriptor_of(descriptor);
    if (state == nullptr) return nullptr;
    if (size <= 0) size = double_value(lookup(state->attributes, keys().size), kDefaultSize);
    return new_font(face_for(*state), size, matrix);
}

Id font_with_name(Id name, double size, const Matrix* matrix) {
    if (name == nullptr) return nullptr;
    const std::string wanted = fnd::utf8_of(name);
    auto face = text::face_named(wanted);
    if (!face) face = text::best_match(wanted);
    return face ? new_font(text::open_face(*face), size, matrix) : nullptr;
}

Id font_with_graphics_font(Id graphics_font, double size, const Matrix* matrix, Id) {
    return new_font(text::face_of_graphics_font(graphics_font), size, matrix);
}

Id font_copy_with_attributes(Id font, double size, const Matrix* matrix, Id) {
    const FontState* state = font_of(font);
    if (state == nullptr) return nullptr;
    return new_font(state->face, size > 0 ? size : state->size, matrix != nullptr ? matrix : &state->matrix);
}

struct UiFont {
    double size;
    bool bold;
};
// macOS sizes by CTFontUIFontType.
UiFont ui_font(std::uint32_t type) {
    switch (type) {
    case 1: return {10, false};
    case 3:
    case 18: return {13, true};
    case 4:
    case 17:
    case 21:
    case 24:
    case 25: return {11, false};
    case 5: return {11, true};
    case 6: return {9, false};
    case 7: return {9, true};
    case 0:
    case 8:
    case 9:
    case 19: return {12, false};
    case 20: return {12, true};
    case 10:
    case 22: return {10, false};
    case 11:
    case 12:
    case 13:
    case 14: return {14, false};
    default: return {13, false};
    }
}

Id font_for_ui(std::uint32_t type, double size, Id) {
    constexpr std::uint32_t kUserFixedPitch = 1;
    const UiFont spec = ui_font(type);
    const auto face = text::best_match(type == kUserFixedPitch ? "monospace" : "sans-serif", spec.bold);
    return face ? new_font(text::open_face(*face), size > 0 ? size : spec.size, nullptr) : nullptr;
}

Id font_copy_descriptor(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? new_descriptor_for(state->face, state->size) : nullptr;
}

Id font_copy_attribute(Id font, Id attribute) {
    Id descriptor = font_copy_descriptor(font);
    Id value = descriptor_copy_attribute(descriptor, attribute);
    if (descriptor != nullptr) objc::release(descriptor);
    return value;
}

Id font_copy_name(Id font, Id key) {
    const FontState* state = font_of(font);
    if (state == nullptr || key == nullptr) return nullptr;
    const FaceInfo& info = state->face->info();
    const Keys& k = keys();
    const std::string* found = nullptr;
    if (fnd::equal(key, k.family_name))
        found = &info.family;
    else if (fnd::equal(key, k.subfamily_name) || fnd::equal(key, k.style_name))
        found = &info.style;
    else if (fnd::equal(key, k.full_name) || fnd::equal(key, k.unique_name))
        found = &info.full_name;
    else if (fnd::equal(key, k.postscript_name))
        found = &info.postscript_name;
    return found != nullptr && !found->empty() ? fnd::new_string_utf8(*found) : nullptr;
}
Id font_copy_family_name(Id font) { return font_copy_name(font, keys().family_name); }
Id font_copy_postscript_name(Id font) { return font_copy_name(font, keys().postscript_name); }

Id font_copy_traits(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? new_traits(state->face->info()) : nullptr;
}
std::uint32_t font_symbolic_traits(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? symbolic_traits(state->face->info()) : 0;
}

Id font_copy_table(Id font, std::uint32_t tag, std::uint32_t) {
    const FontState* state = font_of(font);
    if (state == nullptr) return nullptr;
    const auto bytes = state->face->table(tag);
    return bytes ? fnd::new_data_from(bytes->data(), bytes->size()) : nullptr;
}

Id font_copy_graphics_font(Id font, Id* attributes) {
    if (attributes != nullptr) *attributes = nullptr;
    const FontState* state = font_of(font);
    return state != nullptr ? text::new_graphics_font(state->face) : nullptr;
}

Id font_cascade_list(Id font, Id) {
    const FontState* state = font_of(font);
    if (state == nullptr) return nullptr;
    std::vector<Id> list;
    for (const FaceInfo& face : text::fallbacks(state->face->info().family)) list.push_back(new_descriptor_for(face));
    return new_array_taking(list);
}

double scale_of(const FontState& state) { return state.size / state.face->metrics().units_per_em; }

template <typename F>
double metric(Id font, F read) {
    const FontState* state = font_of(font);
    return state != nullptr ? read(state->face->metrics()) * scale_of(*state) : 0.0;
}

double font_size(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? state->size : 0.0;
}
unsigned font_units_per_em(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? state->face->metrics().units_per_em : 0;
}
double font_ascent(Id font) {
    return metric(font, [](const text::FaceMetrics& m) { return m.ascent; });
}
double font_descent(Id font) {
    return metric(font, [](const text::FaceMetrics& m) { return m.descent; });
}
double font_leading(Id font) {
    return metric(font, [](const text::FaceMetrics& m) { return m.line_gap; });
}
double font_underline_position(Id font) {
    return metric(font, [](const text::FaceMetrics& m) { return m.underline_position; });
}
double font_underline_thickness(Id font) {
    return metric(font, [](const text::FaceMetrics& m) { return m.underline_thickness; });
}
double font_slant_angle(Id font) {
    const FontState* state = font_of(font);
    return state != nullptr ? state->face->metrics().italic_angle : 0.0;
}

// Fonts without OS/2 version 2 heights get them from a sample glyph.
double height_of(Id font, std::int32_t text::FaceMetrics::* field, char32_t sample) {
    const FontState* state = font_of(font);
    if (state == nullptr) return 0.0;
    double units = state->face->metrics().*field;
    if (units <= 0) {
        const text::GlyphBox box = state->face->bounds(state->face->glyph_for(sample));
        units = box.y + box.height;
    }
    return units * scale_of(*state);
}
double font_cap_height(Id font) { return height_of(font, &text::FaceMetrics::cap_height, U'H'); }
double font_x_height(Id font) { return height_of(font, &text::FaceMetrics::x_height, U'x'); }

Rect transformed(const FontState& state, double x, double y, double width, double height) {
    const double s = scale_of(state);
    const Matrix& m = state.matrix;
    double min_x = 0, min_y = 0, max_x = 0, max_y = 0;
    bool first = true;
    for (const auto& [px, py] : {std::pair{x, y}, {x + width, y}, {x, y + height}, {x + width, y + height}}) {
        const double tx = (m.a * px + m.c * py) * s, ty = (m.b * px + m.d * py) * s;
        if (first) min_x = max_x = tx, min_y = max_y = ty, first = false;
        min_x = std::min(min_x, tx), max_x = std::max(max_x, tx);
        min_y = std::min(min_y, ty), max_y = std::max(max_y, ty);
    }
    return {{min_x, min_y}, {max_x - min_x, max_y - min_y}};
}

Rect font_bounding_box(Id font) {
    const FontState* state = font_of(font);
    if (state == nullptr) return {};
    const text::FaceMetrics& m = state->face->metrics();
    return transformed(*state, m.x_min, m.y_min, m.x_max - m.x_min, m.y_max - m.y_min);
}

bool font_glyphs_for_characters(Id font, const char16_t* characters, std::uint16_t* glyphs, long count) {
    const FontState* state = font_of(font);
    if (state == nullptr || characters == nullptr || glyphs == nullptr) return false;
    bool all = true;
    for (long i = 0; i < count; ++i) {
        char32_t code = characters[i];
        const bool pair = code >= 0xd800 && code < 0xdc00 && i + 1 < count && characters[i + 1] >= 0xdc00 &&
                          characters[i + 1] < 0xe000;
        if (pair) code = 0x10000 + ((code - 0xd800) << 10) + (characters[i + 1] - 0xdc00);
        glyphs[i] = static_cast<std::uint16_t>(state->face->glyph_for(code));
        if (glyphs[i] == 0) all = false;
        if (pair) glyphs[++i] = 0;
    }
    return all;
}

double font_advances(Id font, std::uint32_t, const std::uint16_t* glyphs, Size* advances, long count) {
    const FontState* state = font_of(font);
    if (state == nullptr || glyphs == nullptr) return 0.0;
    const double s = scale_of(*state);
    double total = 0;
    for (long i = 0; i < count; ++i) {
        const double width = state->face->advance(glyphs[i]) * s;
        const Size advance{state->matrix.a * width, state->matrix.b * width};
        if (advances != nullptr) advances[i] = advance;
        total += advance.width;
    }
    return total;
}

Rect font_glyph_rects(Id font, std::uint32_t, const std::uint16_t* glyphs, Rect* rects, long count) {
    const FontState* state = font_of(font);
    if (state == nullptr || glyphs == nullptr) return {};
    Rect all{};
    bool any = false;
    for (long i = 0; i < count; ++i) {
        const text::GlyphBox box = state->face->bounds(glyphs[i]);
        const bool empty = box.width <= 0 && box.height <= 0;
        const Rect rect = empty ? Rect{} : transformed(*state, box.x, box.y, box.width, box.height);
        if (rects != nullptr) rects[i] = rect;
        if (empty) continue;
        if (!any) {
            all = rect, any = true;
            continue;
        }
        const double x0 = std::min(all.origin.x, rect.origin.x), y0 = std::min(all.origin.y, rect.origin.y);
        const double x1 = std::max(all.origin.x + all.size.width, rect.origin.x + rect.size.width);
        const double y1 = std::max(all.origin.y + all.size.height, rect.origin.y + rect.size.height);
        all = {{x0, y0}, {x1 - x0, y1 - y0}};
    }
    return all;
}

Id available_families() {
    std::vector<Id> names;
    for (const std::string& family : text::families()) names.push_back(fnd::string_utf8(family));
    return fnd::new_array(names);
}

Id descriptor_from_data(Id data) {
    if (data == nullptr) return nullptr;
    const std::string_view view = fnd::data_view(data);
    std::vector<FaceRef> faces = text::faces_in_data({view.begin(), view.end()});
    return faces.empty() ? nullptr : new_descriptor_for(faces.front());
}

Id descriptors_from_url(Id url) {
    std::vector<Id> found;
    for (const FaceInfo& face : text::faces_in_file(url_path(url))) found.push_back(new_descriptor_for(face));
    return found.empty() ? nullptr : new_array_taking(found);
}

std::uint32_t core_text_version() { return 0x000D0000; }
unsigned long font_type_id() { return kFontTypeId; }
unsigned long run_type_id() { return kRunTypeId; }
unsigned long descriptor_type_id() { return kDescriptorTypeId; }

Id g_constants[32];

}  // namespace

// Studio only: the Player's text would change face.
std::string text::app_fonts_folder() {
    if (!host_displays()) return {};
    Id bundle = fnd::cmsg(objc::class_named("NSBundle"), "mainBundle");
    Id path = fnd::msg(bundle, "objectForInfoDictionaryKey:", fnd::constant_string("ATSApplicationFontsPath"));
    if (path == nullptr) return {};
    return fnd::utf8_of(fnd::msg(bundle, "resourcePath")) + "/" + fnd::utf8_of(path);
}

bool text::font_parts(Id font, FontParts& out) {
    const FontState* state = font_of(font);
    if (state == nullptr) return false;
    const Matrix& m = state->matrix;
    out = {state->face, state->size, {m.a, m.b, m.c, m.d, m.tx, m.ty}};
    return true;
}
Id text::new_font_with(const FontParts& parts) {
    const Matrix m{parts.matrix[0], parts.matrix[1], parts.matrix[2],
                   parts.matrix[3], parts.matrix[4], parts.matrix[5]};
    return new_font(parts.face, parts.size, &m);
}
Id text::new_default_font() { return font_with_name(fnd::constant_string("Helvetica"), kDefaultSize, nullptr); }

loader::HostLibrary make_coretext() {
    ensure_foundation_defined();
    ensure_classes();
    text::ensure_graphics_font_classes();
    loader::HostLibrary library{std::string(kCoreTextInstallName)};
    const Keys& k = keys();
    std::size_t slot = 0;
    for (const auto& [symbol, value] : std::initializer_list<std::pair<const char*, Id>>{
             {"_kCTFontNameAttribute", k.name},
             {"_kCTFontDisplayNameAttribute", k.display_name},
             {"_kCTFontFamilyNameAttribute", k.family},
             {"_kCTFontStyleNameAttribute", k.style},
             {"_kCTFontTraitsAttribute", k.traits},
             {"_kCTFontSizeAttribute", k.size},
             {"_kCTFontURLAttribute", k.url},
             {"_kCTFontLanguagesAttribute", k.languages},
             {"_kCTFontCascadeListAttribute", k.cascade},
             {"_kCTFontFeatureSettingsAttribute", k.features},
             {"_kCTFontSymbolicTrait", k.symbolic},
             {"_kCTFontWeightTrait", k.weight},
             {"_kCTFontWidthTrait", k.width},
             {"_kCTFontSlantTrait", k.slant},
             {"_kCTFontCopyrightNameKey", k.copyright_name},
             {"_kCTFontFamilyNameKey", k.family_name},
             {"_kCTFontSubFamilyNameKey", k.subfamily_name},
             {"_kCTFontStyleNameKey", k.style_name},
             {"_kCTFontUniqueNameKey", k.unique_name},
             {"_kCTFontFullNameKey", k.full_name},
             {"_kCTFontPostScriptNameKey", k.postscript_name},
             {"_kCTFontFeatureTypeIdentifierKey", fnd::constant_string("CTFeatureTypeIdentifier")},
             {"_kCTFontFeatureSelectorIdentifierKey", fnd::constant_string("CTFeatureSelectorIdentifier")},
             {"_kCTFontAttributeName", fnd::constant_string("NSFont")},
             {"_kCTForegroundColorAttributeName", fnd::constant_string("CTForegroundColor")},
             {"_kCTKernAttributeName", fnd::constant_string("NSKern")},
             {"_kCTLanguageAttributeName", fnd::constant_string("NSLanguage")},
             {"_kCTVerticalFormsAttributeName", fnd::constant_string("CTVerticalForms")},
             {"_kCTTypesetterOptionForcedEmbeddingLevel",
              fnd::constant_string("CTTypesetterOptionForcedEmbeddingLevel")},
         }) {
        g_constants[slot] = value;
        define(library, symbol, &g_constants[slot++]);
    }
    define(library, "_CTGetCoreTextVersion", &core_text_version);
    define(library, "_CTFontGetTypeID", &font_type_id);
    define(library, "_CTRunGetTypeID", &run_type_id);
    define(library, "_CTFontDescriptorGetTypeID", &descriptor_type_id);
    define(library, "_CTFontDescriptorCreateWithAttributes", &descriptor_with_attributes);
    define(library, "_CTFontDescriptorCreateWithNameAndSize", &descriptor_with_name_and_size);
    define(library, "_CTFontDescriptorCopyAttribute", &descriptor_copy_attribute);
    define(library, "_CTFontDescriptorCreateCopyWithAttributes", &descriptor_copy_with_attributes);
    define(library, "_CTFontDescriptorCreateMatchingFontDescriptor", &descriptor_matching);
    define(library, "_CTFontDescriptorCreateMatchingFontDescriptors", &descriptors_matching);
    define(library, "_CTFontCreateWithFontDescriptor", &font_with_descriptor);
    define(library, "_CTFontCreateWithName", &font_with_name);
    define(library, "_CTFontCreateWithGraphicsFont", &font_with_graphics_font);
    define(library, "_CTFontCreateCopyWithAttributes", &font_copy_with_attributes);
    define(library, "_CTFontCreateUIFontForLanguage", &font_for_ui);
    define(library, "_CTFontCopyFontDescriptor", &font_copy_descriptor);
    define(library, "_CTFontCopyAttribute", &font_copy_attribute);
    define(library, "_CTFontCopyName", &font_copy_name);
    define(library, "_CTFontCopyFamilyName", &font_copy_family_name);
    define(library, "_CTFontCopyPostScriptName", &font_copy_postscript_name);
    define(library, "_CTFontCopyTraits", &font_copy_traits);
    define(library, "_CTFontGetSymbolicTraits", &font_symbolic_traits);
    define(library, "_CTFontCopyTable", &font_copy_table);
    define(library, "_CTFontCopyGraphicsFont", &font_copy_graphics_font);
    define(library, "_CTFontCopyDefaultCascadeListForLanguages", &font_cascade_list);
    define(library, "_CTFontGetSize", &font_size);
    define(library, "_CTFontGetUnitsPerEm", &font_units_per_em);
    define(library, "_CTFontGetAscent", &font_ascent);
    define(library, "_CTFontGetDescent", &font_descent);
    define(library, "_CTFontGetLeading", &font_leading);
    define(library, "_CTFontGetCapHeight", &font_cap_height);
    define(library, "_CTFontGetXHeight", &font_x_height);
    define(library, "_CTFontGetUnderlinePosition", &font_underline_position);
    define(library, "_CTFontGetUnderlineThickness", &font_underline_thickness);
    define(library, "_CTFontGetSlantAngle", &font_slant_angle);
    define(library, "_CTFontGetBoundingBox", &font_bounding_box);
    define(library, "_CTFontGetGlyphsForCharacters", &font_glyphs_for_characters);
    define(library, "_CTFontGetAdvancesForGlyphs", &font_advances);
    define(library, "_CTFontGetBoundingRectsForGlyphs", &font_glyph_rects);
    define(library, "_CTFontManagerCopyAvailableFontFamilyNames", &available_families);
    define(library, "_CTFontManagerCreateFontDescriptorFromData", &descriptor_from_data);
    define(library, "_CTFontManagerCreateFontDescriptorsFromURL", &descriptors_from_url);
    text::define_lines(library);
    return library;
}

}  // namespace nightcap::darwin
