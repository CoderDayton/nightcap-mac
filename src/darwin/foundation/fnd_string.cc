// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSString: UTF-16 storage, the compiler's constant strings, and the format engine.

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <unordered_map>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {

std::u16string to16(std::string_view text) {
    std::u16string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0xfffd;
        std::size_t n = 1;
        if (c < 0x80) {
            cp = c;
        } else if (c >= 0xc2 && c < 0xe0) {
            n = 2;
            cp = c & 0x1f;
        } else if (c >= 0xe0 && c < 0xf0) {
            n = 3;
            cp = c & 0x0f;
        } else if (c >= 0xf0 && c < 0xf5) {
            n = 4;
            cp = c & 0x07;
        }
        if (n > 1) {
            if (i + n > text.size()) {
                cp = 0xfffd;
                n = 1;
            } else {
                for (std::size_t k = 1; k < n; ++k) {
                    const auto cc = static_cast<unsigned char>(text[i + k]);
                    if ((cc & 0xc0) != 0x80) {
                        cp = 0xfffd;
                        n = 1;
                        break;
                    }
                    cp = (cp << 6) | (cc & 0x3f);
                }
            }
        }
        i += n;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xd800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xdc00 + (cp & 0x3ff)));
        } else {
            out.push_back(static_cast<char16_t>(cp));
        }
    }
    return out;
}

std::string to8(std::u16string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        std::uint32_t cp = text[i];
        if (cp >= 0xd800 && cp < 0xdc00 && i + 1 < text.size() && text[i + 1] >= 0xdc00 && text[i + 1] < 0xe000) {
            cp = 0x10000 + ((cp - 0xd800) << 10) + (text[i + 1] - 0xdc00);
            ++i;
        } else if (cp >= 0xd800 && cp < 0xe000) {
            cp = 0xfffd;
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
    }
    return out;
}

namespace {

constexpr std::string_view kPackedAlphabet = "eilotrm.apdnsIc ufkMShjTRxgC4013bDNvwyUL2O856P-B79AFKEWV_zGJ/HYX";

unsigned packed_bits(std::size_t length) { return length <= 7 ? 8 : length <= 9 ? 6 : 5; }

}

std::optional<Id> tagged_string(std::u16string_view text) {
    const std::size_t length = text.size();
    if (length == 0 || length > 11) return std::nullopt;
    const unsigned bits = packed_bits(length);
    std::uint64_t payload = length;
    for (std::size_t i = 0; i < length; ++i) {
        const char16_t c = text[i];
        if (c == 0 || c >= 0x80) return std::nullopt;
        std::uint64_t code = c;
        if (bits < 8) {
            const std::size_t at = kPackedAlphabet.find(static_cast<char>(c));
            if (at == std::string_view::npos || at >= (std::size_t{1} << bits)) return std::nullopt;
            code = at;
        }
        payload |= code << (4 + bits * i);
    }
    return objc::tagged_make(kTaggedStringTag, payload);
}

bool is_tagged_string(Id object) { return objc::is_tagged(object) && objc::tagged_index(object) == kTaggedStringTag; }

std::u16string tagged_text(Id string) {
    const std::uint64_t payload = objc::tagged_payload(string);
    const std::size_t length = payload & 0xf;
    const unsigned bits = packed_bits(length);
    const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
    std::u16string out(length, u'\0');
    for (std::size_t i = 0; i < length; ++i) {
        const std::uint64_t code = (payload >> (4 + bits * i)) & mask;
        out[i] = bits == 8 ? static_cast<char16_t>(code) : static_cast<char16_t>(kPackedAlphabet[code]);
    }
    return out;
}

bool is_string(Id object) { return object != nullptr && is_kind(object, g_classes.string); }

StringState* text_state(Id string) {
    // Guest subclasses of the two storage classes keep the same state slot.
    const Class cls = objc::class_of(string);
    if (objc::class_inherits(cls, g_classes.heap_string) || objc::class_inherits(cls, g_classes.mutable_string)) {
        return state<StringState>(string);
    }
    return nullptr;
}

std::u16string utf16_of(Id string) {
    if (string == nullptr) return {};
    if (is_tagged_string(string)) return tagged_text(string);
    if (const StringState* s = text_state(string)) return s->text;
    if (objc::class_of(string) == g_classes.constant_string) {
        const auto* literal = reinterpret_cast<const ConstantLayout*>(string);
        if ((literal->flags & 0x10) != 0) {
            return std::u16string(reinterpret_cast<const char16_t*>(literal->data),
                                  static_cast<std::size_t>(literal->length));
        }
        return to16(std::string_view(literal->data, static_cast<std::size_t>(literal->length)));
    }
    const auto length = msg<std::uint64_t>(string, "length");
    std::u16string out(length, u'\0');
    for (std::uint64_t i = 0; i < length; ++i) out[i] = msg<std::uint16_t>(string, "characterAtIndex:", i);
    return out;
}

std::string utf8_of(Id string) { return to8(utf16_of(string)); }

Id new_string(std::u16string text) {
    if (const auto tagged = tagged_string(text)) return *tagged;
    Id self = make_instance(g_classes.heap_string);
    state_slot(self) = new StringState{std::move(text), {}, false};
    return self;
}
Id new_string_utf8(std::string_view text) { return new_string(to16(text)); }
Id constant_string(const char* ascii) {
    static std::mutex lock;
    static std::map<std::string, Id> cache;
    const std::lock_guard guard(lock);
    const auto [it, fresh] = cache.try_emplace(ascii, nullptr);
    if (fresh) {
        // Laid out as a CFSTR literal, so retain and release pass it by as they do Apple's constants;
        // Qt's QSettings releases kCFPreferencesAnyHost once per instance.
        constexpr std::uint32_t kLiteralFlags = 0x7c8;
        auto* literal = new ConstantLayout{
            g_classes.constant_string, kLiteralFlags, 0, it->first.c_str(),
            static_cast<std::int64_t>(it->first.size())};
        it->second = reinterpret_cast<Id>(literal);
    }
    return it->second;
}

const char* utf8_pointer(Id string) {
    if (string == nullptr) return nullptr;
    if (is_tagged_string(string)) {
        static std::mutex lock;
        static std::unordered_map<std::uintptr_t, std::string> interned;
        const auto key = reinterpret_cast<std::uintptr_t>(string);
        const std::lock_guard guard(lock);
        if (const auto it = interned.find(key); it != interned.end()) return it->second.c_str();
        if (interned.size() < kInternedTaggedLimit)
            return interned.emplace(key, to8(tagged_text(string))).first->second.c_str();
    }
    if (objc::class_of(string) == g_classes.constant_string) {
        const auto* literal = reinterpret_cast<const ConstantLayout*>(string);
        if ((literal->flags & 0x10) == 0) return literal->data;
    }
    if (StringState* s = text_state(string)) {
        if (!s->utf8_valid) {
            s->utf8 = to8(s->text);
            s->utf8_valid = true;
        }
        return s->utf8.c_str();
    }
    // Foreign string: the autoreleased copy owns the bytes, as Apple's does.
    return utf8_pointer(string_from(utf16_of(string)));
}

namespace {

std::string object_description(Id object) {
    if (object == nullptr) return "(null)";
    if (is_string(object)) return utf8_of(object);
    Id text = msg(object, "description");
    return text != nullptr ? utf8_of(text) : "(null)";
}

}  // namespace

std::string format_utf8(const std::string& format, std::va_list args) {
    std::string out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') {
            out.push_back(format[i]);
            continue;
        }
        std::string spec = "%";
        ++i;
        while (i < format.size() && std::strchr("-+ #0'", format[i]) != nullptr) spec.push_back(format[i++]);
        while (i < format.size() && (std::isdigit(static_cast<unsigned char>(format[i])) != 0 || format[i] == '*')) {
            if (format[i] == '*') {
                spec += std::to_string(va_arg(args, int));
                ++i;
            } else {
                spec.push_back(format[i++]);
            }
        }
        if (i < format.size() && format[i] == '.') {
            spec.push_back(format[i++]);
            while (i < format.size() &&
                   (std::isdigit(static_cast<unsigned char>(format[i])) != 0 || format[i] == '*')) {
                if (format[i] == '*') {
                    spec += std::to_string(va_arg(args, int));
                    ++i;
                } else {
                    spec.push_back(format[i++]);
                }
            }
        }
        std::string length;
        while (i < format.size() && std::strchr("hlqzjtL", format[i]) != nullptr) length.push_back(format[i++]);
        if (i >= format.size()) break;
        const char conv = format[i];
        char buffer[512];
        const auto emit = [&](auto value, const std::string& mod) {
            std::string full = spec + mod + conv;
            const int n = std::snprintf(buffer, sizeof buffer, full.c_str(), value);
            if (n > 0) out.append(buffer, std::min<std::size_t>(static_cast<std::size_t>(n), sizeof buffer - 1));
        };
        const auto emit_text = [&](const std::string& text) {
            std::string full = spec + "s";
            std::vector<char> big(text.size() + 512);
            const int n = std::snprintf(big.data(), big.size(), full.c_str(), text.c_str());
            if (n > 0) out.append(big.data(), std::min<std::size_t>(static_cast<std::size_t>(n), big.size() - 1));
        };
        switch (conv) {
        case '%': out.push_back('%'); break;
        case '@': emit_text(object_description(va_arg(args, Id))); break;
        case 'd':
        case 'i':
            if (length == "l" || length == "q" || length == "z" || length == "j" || length == "t" || length == "ll") {
                emit(va_arg(args, long), "l");
            } else {
                emit(va_arg(args, int), length == "hh" ? "hh" : length == "h" ? "h" : "");
            }
            break;
        case 'u':
        case 'x':
        case 'X':
        case 'o':
            if (length == "l" || length == "q" || length == "z" || length == "j" || length == "t" || length == "ll") {
                emit(va_arg(args, unsigned long), "l");
            } else {
                emit(va_arg(args, unsigned), length == "hh" ? "hh" : length == "h" ? "h" : "");
            }
            break;
        case 'c': emit(va_arg(args, int), ""); break;
        case 'C': out += to8(std::u16string(1, static_cast<char16_t>(va_arg(args, int)))); break;
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G':
        case 'a':
        case 'A':
            if (length == "L") {
                emit(va_arg(args, long double), "L");
            } else {
                emit(va_arg(args, double), "");
            }
            break;
        case 's': {
            const char* text = va_arg(args, const char*);
            emit_text(text != nullptr ? text : "(null)");
            break;
        }
        case 'S': {
            const auto* wide = va_arg(args, const char16_t*);
            std::u16string text;
            for (; wide != nullptr && *wide != 0; ++wide) text.push_back(*wide);
            out += to8(text);
            break;
        }
        case 'p': emit(va_arg(args, void*), ""); break;
        default: out += spec + conv; break;
        }
    }
    return out;
}

}  // namespace nightcap::darwin::fnd
