// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/coreservices.h"

#include <locale.h>
#include <wchar.h>
#include <wctype.h>

#include <algorithm>
#include <cctype>
#include <compare>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fnd.h"
#include "appkit/keyboard.h"
#include "nightcap/darwin/coregraphics.h"
#include "registry.h"
#include "uti.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

using fnd::Id;

Id g_filename_extension_tag = nullptr;
Id g_image_type = nullptr;
Id g_movie_type = nullptr;
Id g_bundle_type = nullptr;
Id g_file_url_type = nullptr;
Id g_tiff_type = nullptr;
Id g_ostype_tag = nullptr;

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

// Keys past the table: navigation, F-keys (all 0x10) and the keypad, as a Mac layout gives them. Qt matches their
// shortcuts by these; the Player has always had none.
char16_t far_key_character(std::uint16_t key) {
    switch (key) {
    case 115: return 0x01;
    case 119: return 0x04;
    case 116: return 0x0b;
    case 121: return 0x0c;
    case 96:
    case 97:
    case 98:
    case 99:
    case 100:
    case 101:
    case 103:
    case 109:
    case 111:
    case 118:
    case 120:
    case 122: return 0x10;
    case 65: return u'.';
    case 67: return u'*';
    case 69: return u'+';
    case 75: return u'/';
    case 76: return 0x03;
    case 78: return u'-';
    case 81: return u'=';
    case 91: return u'8';
    case 92: return u'9';
    default: return key >= 82 && key <= 89 ? static_cast<char16_t>(u'0' + (key - 82)) : u'\0';
    }
}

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
    if (key >= kTableSize) return host_displays() ? far_key_character(key) : u'\0';
    const auto typed = [&](bool shift) {
        const std::optional<char16_t> own = host_displays() ? layout_character(key, shift) : std::nullopt;
        return own.value_or(us_character(key, shift));
    };
    const char16_t base = typed(false);
    const bool letter = base >= u'a' && base <= u'z';
    if (letter && (modifiers & kControlState) != 0) return base & 0x1f;
    if (letter && (modifiers & kAlphaLockState) != 0) return static_cast<char16_t>(base - u'a' + u'A');
    return (modifiers & kShiftState) != 0 ? typed(true) : base;
}

}  // namespace

char16_t us_character(std::uint16_t key, bool shift) {
    if (key >= kTableSize) return 0;
    return static_cast<unsigned char>(shift ? kShifted[key] : kBase[key]);
}

namespace {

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

constexpr std::int32_t kNoSuchIcon = -2581;
constexpr std::int64_t kApplicationNotFound = -10814;
constexpr std::uint32_t kCollateCaseInsensitive = 1u << 3;
constexpr std::uint32_t kCollateDigitsAsNumber = 1u << 17;

// macOS has no call to free a LocaleRef, so each distinct name gets one for the life of the process.
struct LocaleName {
    std::string name;
};

std::int32_t locale_ref_from_string(const char* text, LocaleName** out) {
    if (text == nullptr || out == nullptr) return kParamError;
    static std::mutex lock;
    static std::map<std::string, LocaleName*, std::less<>> names;
    std::scoped_lock guard(lock);
    LocaleName*& name = names[text];
    if (name == nullptr) name = new LocaleName{text};
    *out = name;
    return 0;
}

// glibc collates in UTF-32, and wcsxfrm's keys are 32-bit like UCCollationValue.
struct Collator {
    locale_t locale;
    std::uint32_t options;
};

// The LocaleRef's language ("en_US", "de-DE"), else the desktop's, else C.
locale_t collation_locale(const LocaleName* locale) {
    constexpr int kMask = LC_COLLATE_MASK | LC_CTYPE_MASK;
    if (locale != nullptr && !locale->name.empty()) {
        std::string name = locale->name;
        std::ranges::replace(name, '-', '_');
        if (locale_t found = ::newlocale(kMask, (name + ".UTF-8").c_str(), nullptr)) return found;
    }
    if (locale_t desktop = ::newlocale(kMask, "", nullptr)) return desktop;
    return ::newlocale(kMask, "C", nullptr);
}

// Digit runs without leading zeros, zero-padded to one width, so they collate by value.
std::wstring pad_numbers(const std::wstring& text) {
    constexpr std::size_t kWidth = 20;
    const auto digit = [](wchar_t c) { return c >= L'0' && c <= L'9'; };
    std::wstring out;
    for (std::size_t i = 0; i < text.size();) {
        if (!digit(text[i])) {
            out.push_back(text[i++]);
            continue;
        }
        std::size_t end = i;
        while (end < text.size() && digit(text[end])) ++end;
        while (i + 1 < end && text[i] == L'0') ++i;
        if (end - i < kWidth) out.append(kWidth - (end - i), L'0');
        out.append(text, i, end - i);
        i = end;
    }
    return out;
}

std::wstring collation_text(const Collator& collator, const char16_t* text, std::size_t length) {
    std::wstring out;
    out.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        char32_t c = text[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < length && text[i + 1] >= 0xdc00 && text[i + 1] < 0xe000)
            c = 0x10000 + ((c - 0xd800) << 10) + (text[++i] - 0xdc00);
        auto wide = static_cast<wint_t>(c);
        if ((collator.options & kCollateCaseInsensitive) != 0) wide = ::towlower_l(wide, collator.locale);
        out.push_back(static_cast<wchar_t>(wide));
    }
    return (collator.options & kCollateDigitsAsNumber) != 0 ? pad_numbers(out) : out;
}

void put_order(int compared, unsigned char* equivalent, std::int32_t* order) {
    if (equivalent != nullptr) *equivalent = compared == 0;
    if (order != nullptr) *order = (compared > 0) - (compared < 0);
}

std::int32_t uc_create_collator(LocaleName* locale, std::uint32_t, std::uint32_t options, Collator** out) {
    if (out == nullptr) return kParamError;
    *out = new Collator{collation_locale(locale), options};
    return 0;
}
std::int32_t uc_dispose_collator(Collator** collator) {
    if (collator == nullptr || *collator == nullptr) return kParamError;
    ::freelocale((*collator)->locale);
    delete *collator;
    *collator = nullptr;
    return 0;
}
std::int32_t uc_compare_text(Collator* collator, const char16_t* a, std::size_t a_length, const char16_t* b,
                             std::size_t b_length, unsigned char* equivalent, std::int32_t* order) {
    if (collator == nullptr || (a == nullptr && a_length != 0) || (b == nullptr && b_length != 0)) return kParamError;
    const std::wstring left = collation_text(*collator, a, a_length);
    const std::wstring right = collation_text(*collator, b, b_length);
    put_order(::wcscoll_l(left.c_str(), right.c_str(), collator->locale), equivalent, order);
    return 0;
}
std::int32_t uc_get_collation_key(Collator* collator, const char16_t* text, std::size_t length, std::size_t max_size,
                                  std::size_t* actual_size, std::uint32_t* key) {
    if (collator == nullptr || actual_size == nullptr || (text == nullptr && length != 0)) return kParamError;
    const std::wstring source = collation_text(*collator, text, length);
    const std::size_t size = ::wcsxfrm_l(nullptr, source.c_str(), 0, collator->locale);
    *actual_size = size;
    if (size > max_size) return kBufferTooSmall;
    if (key == nullptr) return kParamError;
    std::wstring transformed(size, L'\0');
    ::wcsxfrm_l(transformed.data(), source.c_str(), size + 1, collator->locale);
    std::ranges::transform(transformed, key, [](wchar_t c) { return static_cast<std::uint32_t>(c); });
    return 0;
}
std::int32_t uc_compare_collation_keys(const std::uint32_t* a, std::size_t a_length, const std::uint32_t* b,
                                       std::size_t b_length, unsigned char* equivalent, std::int32_t* order) {
    if ((a == nullptr && a_length != 0) || (b == nullptr && b_length != 0)) return kParamError;
    const auto compared = std::lexicographical_compare_three_way(a, a + a_length, b, b + b_length);
    put_order(compared < 0 ? -1 : compared > 0 ? 1 : 0, equivalent, order);
    return 0;
}

// No Mac applications are registered, so Launch Services finds none, as macOS does for an unclaimed URL.
void not_found(Id* error) {
    if (error == nullptr) return;
    Id made = fnd::cmsg(objc::class_named("NSError"),
                        "errorWithDomain:code:userInfo:", fnd::constant_string("NSOSStatusErrorDomain"),
                        kApplicationNotFound, Id{nullptr});
    *error = made != nullptr ? objc::retain(made) : nullptr;
}
Id ls_copy_default_application(Id, std::uint32_t, Id* error) {
    not_found(error);
    return nullptr;
}
Id ls_copy_application_urls(Id, Id* error) {
    not_found(error);
    return nullptr;
}
std::int32_t get_icon_ref(std::int16_t, std::uint32_t, std::uint32_t, void** icon) {
    if (icon != nullptr) *icon = nullptr;
    return kNoSuchIcon;
}

// A four-character code from its string, big-endian like OSType.
std::uint32_t ut_get_ostype_from_string(Id string) {
    const std::string text = string != nullptr ? fnd::utf8_of(string) : std::string();
    if (text.size() != 4) return 0;
    std::uint32_t code = 0;
    for (const char c : text) code = (code << 8) | static_cast<unsigned char>(c);
    return code;
}

Id ut_type_copy_preferred_tag(Id type, Id tag_class) {
    if (type == nullptr || tag_class == nullptr || fnd::utf8_of(tag_class) != "public.filename-extension")
        return nullptr;
    const std::string extension = uti_preferred_extension(fnd::utf8_of(type));
    return extension.empty() ? nullptr : fnd::new_string_utf8(extension);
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
    g_bundle_type = fnd::constant_string("com.apple.bundle");
    g_file_url_type = fnd::constant_string("public.file-url");
    g_tiff_type = fnd::constant_string("public.tiff");
    g_ostype_tag = fnd::constant_string("com.apple.ostype");

    loader::HostLibrary library{std::string(kCoreServicesInstallName)};
    define(library, "_kUTTagClassFilenameExtension", &g_filename_extension_tag);
    define(library, "_kUTTypeImage", &g_image_type);
    define(library, "_kUTTypeMovie", &g_movie_type);
    define(library, "_kUTTypeBundle", &g_bundle_type);
    define(library, "_kUTTypeFileURL", &g_file_url_type);
    define(library, "_kUTTypeTIFF", &g_tiff_type);
    define(library, "_kUTTagClassOSType", &g_ostype_tag);
    define(library, "_UTTypeConformsTo", &ut_type_conforms_to);
    define(library, "_UTTypeCreatePreferredIdentifierForTag", &ut_type_create_preferred_identifier_for_tag);
    define(library, "_UCKeyTranslate", &uc_key_translate);
    define(library, "_UTGetOSTypeFromString", &ut_get_ostype_from_string);
    define(library, "_UTTypeCopyPreferredTagWithClass", &ut_type_copy_preferred_tag);
    define(library, "_LocaleRefFromLocaleString", &locale_ref_from_string);
    define(library, "_UCCreateCollator", &uc_create_collator);
    define(library, "_UCDisposeCollator", &uc_dispose_collator);
    define(library, "_UCCompareText", &uc_compare_text);
    define(library, "_UCGetCollationKey", &uc_get_collation_key);
    define(library, "_UCCompareCollationKeys", &uc_compare_collation_keys);
    define(library, "_LSCopyDefaultApplicationURLForURL", &ls_copy_default_application);
    define(library, "_LSCopyApplicationURLsForBundleIdentifier", &ls_copy_application_urls);
    define(library, "_GetIconRef", &get_icon_ref);
    register_fsevents(library);
    return library;
}

}  // namespace nightcap::darwin
