// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/coreservices.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "fnd.h"
#include "appkit/keyboard.h"
#include "registry.h"
#include "uti.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

Id g_filename_extension_tag = nullptr;
Id g_image_type = nullptr;
Id g_movie_type = nullptr;

const std::map<std::string, std::string>& extension_types() {
    static const std::map<std::string, std::string> table = {
        {"jpg", "public.jpeg"},        {"jpeg", "public.jpeg"},        {"png", "public.png"},
        {"gif", "com.compuserve.gif"}, {"bmp", "com.microsoft.bmp"},   {"tif", "public.tiff"},
        {"tiff", "public.tiff"},       {"heic", "public.heic"},        {"webp", "org.webmproject.webp"},
        {"ico", "com.microsoft.ico"},  {"svg", "public.svg-image"},    {"mov", "com.apple.quicktime-movie"},
        {"mp4", "public.mpeg-4"},      {"m4v", "com.apple.m4v-video"}, {"avi", "public.avi"},
        {"mpg", "public.mpeg"},        {"mpeg", "public.mpeg"},        {"webm", "org.webmproject.webm"},
        {"mkv", "org.matroska.mkv"},   {"txt", "public.plain-text"},   {"json", "public.json"},
        {"xml", "public.xml"},         {"zip", "public.zip-archive"},
    };
    return table;
}

const std::map<std::string, std::string>& mime_types() {
    static const std::map<std::string, std::string> table = {
        {"image/jpeg", "public.jpeg"},
        {"image/png", "public.png"},
        {"image/gif", "com.compuserve.gif"},
        {"image/bmp", "com.microsoft.bmp"},
        {"image/tiff", "public.tiff"},
        {"image/heic", "public.heic"},
        {"image/webp", "org.webmproject.webp"},
        {"image/x-icon", "com.microsoft.ico"},
        {"image/vnd.microsoft.icon", "com.microsoft.ico"},
        {"image/svg+xml", "public.svg-image"},
        {"video/quicktime", "com.apple.quicktime-movie"},
        {"video/mp4", "public.mpeg-4"},
        {"video/x-m4v", "com.apple.m4v-video"},
        {"video/x-msvideo", "public.avi"},
        {"video/avi", "public.avi"},
        {"video/mpeg", "public.mpeg"},
        {"video/webm", "org.webmproject.webm"},
        {"video/x-matroska", "org.matroska.mkv"},
        {"text/plain", "public.plain-text"},
        {"application/json", "public.json"},
        {"application/xml", "public.xml"},
        {"text/xml", "public.xml"},
        {"application/zip", "public.zip-archive"},
    };
    return table;
}

// Each type's direct parents in the UTI hierarchy.
const std::map<std::string, std::vector<std::string>>& type_parents() {
    static const std::map<std::string, std::vector<std::string>> table = {
        {"public.jpeg", {"public.image"}},
        {"public.png", {"public.image"}},
        {"com.compuserve.gif", {"public.image"}},
        {"com.microsoft.bmp", {"public.image"}},
        {"public.tiff", {"public.image"}},
        {"public.heic", {"public.image"}},
        {"org.webmproject.webp", {"public.image"}},
        {"com.microsoft.ico", {"public.image"}},
        {"public.svg-image", {"public.image", "public.xml"}},
        {"public.image", {"public.data"}},
        {"com.apple.quicktime-movie", {"public.movie"}},
        {"public.mpeg-4", {"public.movie"}},
        {"com.apple.m4v-video", {"public.mpeg-4"}},
        {"public.avi", {"public.movie"}},
        {"public.mpeg", {"public.movie"}},
        {"org.webmproject.webm", {"public.movie"}},
        {"org.matroska.mkv", {"public.movie"}},
        {"public.movie", {"public.audiovisual-content"}},
        {"public.audiovisual-content", {"public.data"}},
        {"public.plain-text", {"public.text"}},
        {"public.text", {"public.data"}},
        {"public.json", {"public.text"}},
        {"public.xml", {"public.text"}},
        {"public.zip-archive", {"public.data"}},
        {"public.data", {"public.item"}},
    };
    return table;
}

bool conforms(const std::string& type, const std::string& parent, std::set<std::string>& seen) {
    if (type == parent) return true;
    if (!seen.insert(type).second) return false;
    const auto found = type_parents().find(type);
    if (found == type_parents().end()) return false;
    return std::ranges::any_of(found->second, [&](const std::string& next) { return conforms(next, parent, seen); });
}

std::uint8_t ut_type_conforms_to(Id type, Id parent) {
    if (type == nullptr || parent == nullptr) return 0;
    return uti_conforms(fnd::utf8_of(type), fnd::utf8_of(parent)) ? 1 : 0;
}

// Owned, as CoreFoundation Create functions return. Unknown extensions get a
// dynamic type, which conforms to nothing.
Id ut_type_create_preferred_identifier_for_tag(Id tag_class, Id tag, Id) {
    if (tag_class == nullptr || tag == nullptr || fnd::utf8_of(tag_class) != "public.filename-extension")
        return nullptr;
    return fnd::new_string_utf8(uti_for_extension(fnd::utf8_of(tag)));
}

// US ANSI, indexed by Mac virtual key code; a NUL means the key types nothing.
constexpr char kBase[] = "asdfhgzxcv\0bqweryt123465=97-80]ou[ip\rlj'k;\\,/nm.\t `";
constexpr char kShifted[] = "ASDFHGZXCV\0BQWERYT!@#$^%+(&_*)}OU{IP\rLJ\"K:|<?NM>\t ~";
constexpr std::size_t kTableSize = sizeof kBase - 1;
static_assert(sizeof kShifted == sizeof kBase);

constexpr std::uint32_t kShiftState = 0x02;
constexpr std::uint32_t kAlphaLockState = 0x04;
constexpr std::uint32_t kControlState = 0x10;
constexpr std::int32_t kParamError = -50;
constexpr std::int32_t kBufferTooSmall = -25340;

char16_t key_character(std::uint16_t key, std::uint32_t modifiers) {
    switch (key) {
    case 51: return 0x08;
    case 53: return 0x1b;
    case 117: return 0x7f;
    case 123: return 0x1c;
    case 124: return 0x1d;
    case 125: return 0x1f;
    case 126: return 0x1e;
    default: break;
    }
    if (key >= kTableSize) return 0;
    char c = (modifiers & kShiftState) != 0 ? kShifted[key] : kBase[key];
    const bool letter = kBase[key] >= 'a' && kBase[key] <= 'z';
    if (letter && (modifiers & kAlphaLockState) != 0)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(kBase[key])));
    if (letter && (modifiers & kControlState) != 0) c = static_cast<char>(kBase[key] & 0x1f);
    return static_cast<char16_t>(static_cast<unsigned char>(c));
}

// The layout must be the blob Carbon hands out. Option is not applied, so
// option keys type their base character.
std::int32_t uc_key_translate(const void* layout, std::uint16_t key, std::uint16_t, std::uint32_t modifiers,
                              std::uint32_t, std::uint32_t, std::uint32_t* dead_key_state, std::size_t max_length,
                              std::size_t* actual_length, char16_t* output) {
    if (layout == nullptr || std::memcmp(layout, kKeyboardLayoutMagic, kKeyboardLayoutMagicSize) != 0)
        return kParamError;
    if (max_length < 1) return kBufferTooSmall;
    if (dead_key_state != nullptr) *dead_key_state = 0;
    const char16_t c = key_character(key, modifiers);
    if (c != 0) output[0] = c;
    if (actual_length != nullptr) *actual_length = c != 0 ? 1 : 0;
    return 0;
}

}  // namespace

std::string uti_for_extension(std::string extension) {
    std::ranges::transform(extension, extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto found = extension_types().find(extension);
    return found != extension_types().end() ? found->second : "dyn." + extension;
}

std::string uti_for_mime_type(std::string mime_type) {
    std::ranges::transform(mime_type, mime_type.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto found = mime_types().find(mime_type);
    return found != mime_types().end() ? found->second : "dyn." + mime_type;
}

bool uti_conforms(const std::string& type, const std::string& parent) {
    std::set<std::string> seen;
    return conforms(type, parent, seen);
}

// Apple prefers the long spelling ("jpeg", "tiff", "mpeg").
std::string uti_preferred_extension(const std::string& type) {
    std::string best;
    for (const auto& [extension, uti] : extension_types()) {
        if (uti == type && extension.size() > best.size()) best = extension;
    }
    return best;
}

loader::HostLibrary make_coreservices() {
    ensure_foundation_defined();
    g_filename_extension_tag = fnd::constant_string("public.filename-extension");
    g_image_type = fnd::constant_string("public.image");
    g_movie_type = fnd::constant_string("public.movie");

    loader::HostLibrary library{std::string(kCoreServicesInstallName)};
    define(library, "_kUTTagClassFilenameExtension", &g_filename_extension_tag);
    define(library, "_kUTTypeImage", &g_image_type);
    define(library, "_kUTTypeMovie", &g_movie_type);
    define(library, "_UTTypeConformsTo", &ut_type_conforms_to);
    define(library, "_UTTypeCreatePreferredIdentifierForTag", &ut_type_create_preferred_identifier_for_tag);
    define(library, "_UCKeyTranslate", &uc_key_translate);
    register_fsevents(library);
    return library;
}

}  // namespace nightcap::darwin
