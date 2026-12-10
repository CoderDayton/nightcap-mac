// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSError, NSCharacterSet, NSJSONSerialization and NSAssertionHandler.

#include <cwctype>

#include "fnd_string.h"

namespace nightcap::darwin::fnd {
namespace {

Class g_error = nullptr, g_charset = nullptr;

// NSError.

struct ErrorState {
    Id domain, user_info;
    std::int64_t code;
};

Id error_init(Id self, Sel, Id domain, std::int64_t code, Id info) {
    state_slot(self) = new ErrorState{objc::retain(domain), objc::retain(info), code};
    return self;
}
Id error_make(Class cls, Sel, Id domain, std::int64_t code, Id info) {
    return keep(error_init(make_instance(cls), nullptr, domain, code, info));
}
Id error_domain(Id self, Sel) { return state<ErrorState>(self)->domain; }
std::int64_t error_code(Id self, Sel) { return state<ErrorState>(self)->code; }
Id error_info(Id self, Sel) { return state<ErrorState>(self)->user_info; }
Id error_description(Id self, Sel) {
    const ErrorState* s = state<ErrorState>(self);
    if (s->user_info != nullptr) {
        if (Id text = msg(s->user_info, "objectForKey:", constant_string("NSLocalizedDescription"))) return text;
    }
    return string_utf8("The operation couldn’t be completed. (" + utf8_of(s->domain) + " error " +
                       std::to_string(s->code) + ".)");
}
Id error_debug(Id self, Sel) {
    const ErrorState* s = state<ErrorState>(self);
    return string_utf8("Error Domain=" + utf8_of(s->domain) + " Code=" + std::to_string(s->code));
}
Id error_copy(Id self, Sel, void*) { return objc::retain(self); }
void error_dealloc(Id self, Sel) {
    if (auto* s = state<ErrorState>(self)) {
        objc::release(s->domain);
        objc::release(s->user_info);
        delete s;
    }
    objc::instance_dispose(self);
}

Id make_error(const char* domain, std::int64_t code, const std::string& text) {
    Id key = constant_string("NSLocalizedDescription");
    Id info = dictionary_from({{key, string_utf8(text)}});
    return error_make(g_error, nullptr, string_utf8(domain), code, info);
}

// NSCharacterSet.

enum Kind : int {
    kWhitespace,
    kWhitespaceNewline,
    kNewline,
    kDigit,
    kLetter,
    kAlnum,
    kLower,
    kUpper,
    kUrlQuery,
    kUrlPath,
    kUrlHost,
    kControl,
    kPunctuation,
    kSymbol,
    kCustom
};

// Unicode's P (punctuation) and S (symbol) categories: exact for ASCII and Latin-1, by block above that.
bool is_punctuation(char16_t c) {
    if (c < 0x80) return std::u16string_view(u"!\"#%&'()*,-./:;?@[\\]_{}").find(c) != std::u16string_view::npos;
    if (c < 0x100)
        return std::u16string_view(u"\u00a1\u00a7\u00ab\u00b6\u00b7\u00bb\u00bf").find(c) != std::u16string_view::npos;
    return (c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x205e) || (c >= 0x3001 && c <= 0x3003) ||
           (c >= 0x3008 && c <= 0x3011) || (c >= 0xff01 && c <= 0xff0f && c != 0xff04 && c != 0xff0b);
}
bool is_symbol(char16_t c) {
    if (c < 0x80) return std::u16string_view(u"$+<=>^`|~").find(c) != std::u16string_view::npos;
    return std::iswpunct(c) != 0 && !is_punctuation(c);
}
// Cc and Cf: control codes and invisible format characters.
bool is_control(char16_t c) {
    return c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0xad || (c >= 0x200b && c <= 0x200f) ||
           (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x2064) || c == 0xfeff;
}
struct CharsetState {
    int kind;
    std::u16string members;
    bool inverted;
};

bool in_set(const CharsetState& s, char16_t c) {
    bool hit = false;
    switch (s.kind) {
    case kWhitespace: hit = c == u' ' || c == u'\t' || c == 0xa0; break;
    case kWhitespaceNewline:
        hit = c == u' ' || c == u'\t' || c == u'\n' || c == u'\r' || c == 0xa0 || c == 0x0b || c == 0x0c;
        break;
    case kNewline: hit = c == u'\n' || c == u'\r' || c == 0x85 || c == 0x2028 || c == 0x2029; break;
    case kDigit: hit = std::iswdigit(c) != 0; break;
    case kLetter: hit = std::iswalpha(c) != 0; break;
    case kAlnum: hit = std::iswalnum(c) != 0; break;
    case kLower: hit = std::iswlower(c) != 0; break;
    case kUpper: hit = std::iswupper(c) != 0; break;
    case kUrlQuery:
        hit = (c < 128 && std::iswalnum(c) != 0) ||
              std::u16string_view(u"-._~!$&'()*+,;=:@/?").find(c) != std::u16string_view::npos;
        break;
    case kUrlPath:
        hit = (c < 128 && std::iswalnum(c) != 0) ||
              std::u16string_view(u"-._~!$&'()*+,;=:@/").find(c) != std::u16string_view::npos;
        break;
    case kUrlHost:
        hit = (c < 128 && std::iswalnum(c) != 0) ||
              std::u16string_view(u"-._~!$&'()*+,;=:[]").find(c) != std::u16string_view::npos;
        break;
    case kControl: hit = is_control(c); break;
    case kPunctuation: hit = is_punctuation(c); break;
    case kSymbol: hit = is_symbol(c); break;
    default: hit = s.members.find(c) != std::u16string::npos; break;
    }
    return hit != s.inverted;
}
[[gnu::always_inline]] inline Id charset_make(int kind, std::u16string members = {}, bool inverted = false) {
    Id self = make_instance(g_charset);
    state_slot(self) = new CharsetState{kind, std::move(members), inverted};
    return keep(self);
}
template <int K>
Id charset_class(Class, Sel) {
    return charset_make(K);
}
Id charset_with_string(Class, Sel, Id text) { return charset_make(kCustom, utf16_of(text)); }
bool charset_member(Id self, Sel, std::uint16_t c) { return in_set(*state<CharsetState>(self), c); }
Id charset_inverted(Id self, Sel) {
    const CharsetState& s = *state<CharsetState>(self);
    return charset_make(s.kind, s.members, !s.inverted);
}
Id charset_copy(Id self, Sel, void*) { return objc::retain(self); }
void charset_dealloc(Id self, Sel) {
    delete state<CharsetState>(self);
    objc::instance_dispose(self);
}
const CharsetState& charset_of(Id set) { return *state<CharsetState>(set); }

Id string_trim(Id self, Sel, Id set) {
    std::u16string text = utf16_of(self);
    std::size_t a = 0, b = text.size();
    while (a < b && in_set(charset_of(set), text[a])) ++a;
    while (b > a && in_set(charset_of(set), text[b - 1])) --b;
    return string_from(text.substr(a, b - a));
}
NSRange string_range_of_set(Id self, Sel, Id set) {
    const std::u16string text = utf16_of(self);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (in_set(charset_of(set), text[i])) return {i, 1};
    }
    return {0x7fffffffffffffffULL, 0};
}
Id string_split_set(Id self, Sel, Id set) {
    const std::u16string text = utf16_of(self);
    std::vector<Id> parts;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (!in_set(charset_of(set), text[i])) continue;
        parts.push_back(string_from(text.substr(start, i - start)));
        start = i + 1;
    }
    parts.push_back(string_from(text.substr(start)));
    return array_from(parts);
}
Id string_percent_encode(Id self, Sel, Id set) {
    std::string out;
    char hex[4];
    for (char16_t c : utf16_of(self)) {
        if (c < 128 && in_set(charset_of(set), c)) {
            out.push_back(static_cast<char>(c));
            continue;
        }
        for (char byte : to8(std::u16string(1, c))) {
            std::snprintf(hex, sizeof hex, "%%%02X", static_cast<unsigned char>(byte));
            out += hex;
        }
    }
    return string_utf8(out);
}

// NSJSONSerialization.

struct Parser {
    const char* p;
    const char* end;
    std::string failure;

    void skip() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    Id fail(const char* why) {
        if (failure.empty()) failure = why;
        return nullptr;
    }
    bool literal(const char* word) {
        const std::size_t n = std::strlen(word);
        if (static_cast<std::size_t>(end - p) < n || std::strncmp(p, word, n) != 0) return false;
        p += n;
        return true;
    }
    bool string_text(std::u16string& out) {
        ++p;
        while (p < end && *p != '"') {
            if (*p != '\\') {
                const char* start = p;
                while (p < end && *p != '"' && *p != '\\') ++p;
                out += to16(std::string_view(start, static_cast<std::size_t>(p - start)));
                continue;
            }
            if (++p >= end) return false;
            switch (*p++) {
            case 'n': out += u'\n'; break;
            case 't': out += u'\t'; break;
            case 'r': out += u'\r'; break;
            case 'b': out += u'\b'; break;
            case 'f': out += u'\f'; break;
            case '/': out += u'/'; break;
            case '\\': out += u'\\'; break;
            case '"': out += u'"'; break;
            case 'u': {
                if (end - p < 4) return false;
                out += static_cast<char16_t>(std::strtoul(std::string(p, 4).c_str(), nullptr, 16));
                p += 4;
                break;
            }
            default: return false;
            }
        }
        if (p >= end) return false;
        ++p;
        return true;
    }
    Id value(int depth) {
        skip();
        if (p >= end || depth > 512) return fail("unexpected end of input");
        if (*p == '{') {
            ++p;
            Id dict = cmsg(g_classes.mutable_dictionary, "new");
            skip();
            if (p < end && *p == '}') return ++p, keep(dict);
            while (true) {
                skip();
                std::u16string key;
                if (p >= end || *p != '"' || !string_text(key)) return fail("bad object key");
                skip();
                if (p >= end || *p++ != ':') return fail("expected ':'");
                Id item = value(depth + 1);
                if (item == nullptr) return nullptr;
                Id name = new_string(key);
                msg<void>(dict, "setObject:forKey:", item, name);
                objc::release(name);
                skip();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == '}') return ++p, keep(dict);
                return fail("expected ',' or '}'");
            }
        }
        if (*p == '[') {
            ++p;
            std::vector<Id> items;
            skip();
            if (p < end && *p == ']') return ++p, array_from(items);
            while (true) {
                Id item = value(depth + 1);
                if (item == nullptr) return nullptr;
                items.push_back(item);
                skip();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == ']') return ++p, array_from(items);
                return fail("expected ',' or ']'");
            }
        }
        if (*p == '"') {
            std::u16string text;
            return string_text(text) ? string_from(text) : fail("unterminated string");
        }
        if (literal("true")) return keep(number_bool(true));
        if (literal("false")) return keep(number_bool(false));
        if (literal("null")) return cmsg(g_classes.null, "null");
        const char* start = p;
        bool real = false;
        if (p < end && *p == '-') ++p;
        while (p < end && (std::isdigit(static_cast<unsigned char>(*p)) != 0 || *p == '.' || *p == 'e' || *p == 'E' ||
                           *p == '+' || *p == '-')) {
            real = real || *p == '.' || *p == 'e' || *p == 'E';
            ++p;
        }
        if (p == start) return fail("unexpected character");
        const std::string number(start, static_cast<std::size_t>(p - start));
        return keep(real ? number_double(std::strtod(number.c_str(), nullptr))
                         : number_integer(std::strtoll(number.c_str(), nullptr, 10)));
    }
};

Id json_parse(Class, Sel, Id data, std::uint64_t, Id* error) {
    const std::string_view bytes = data_view(data);
    Parser parser{bytes.data(), bytes.data() + bytes.size(), {}};
    Id result = parser.value(0);
    if (result != nullptr) {
        parser.skip();
        if (parser.p != parser.end) result = parser.fail("trailing characters");
    }
    if (result == nullptr && error != nullptr) {
        *error =
            make_error("NSCocoaErrorDomain", 3840,
                       "The data couldn’t be read because it isn’t in the correct format. (" + parser.failure + ")");
    }
    return result;
}

void json_write_string(std::string& out, const std::u16string& text) {
    out.push_back('"');
    std::u16string run;
    const auto flush = [&] {
        out += to8(run);
        run.clear();
    };
    for (char16_t c : text) {
        char buffer[8];
        const char* escape = nullptr;
        switch (c) {
        case u'"': escape = "\\\""; break;
        case u'\\': escape = "\\\\"; break;
        case u'\n': escape = "\\n"; break;
        case u'\r': escape = "\\r"; break;
        case u'\t': escape = "\\t"; break;
        default:
            if (c < 0x20) {
                std::snprintf(buffer, sizeof buffer, "\\u%04x", c);
                escape = buffer;
            }
        }
        if (escape != nullptr) {
            flush();
            out += escape;
        } else {
            run.push_back(c);
        }
    }
    flush();
    out.push_back('"');
}

bool json_write(std::string& out, Id value, bool pretty, int depth) {
    const auto newline = [&](int level) {
        if (!pretty) return;
        out.push_back('\n');
        out.append(static_cast<std::size_t>(level) * 2, ' ');
    };
    if (value == nullptr) return false;
    if (is_string(value)) return json_write_string(out, utf16_of(value)), true;
    if (is_kind(value, g_classes.number)) {
        const char* type = msg<const char*>(value, "objCType");
        if (type[0] == 'c')
            out += msg<bool>(value, "boolValue") ? "true" : "false";
        else
            out += utf8_of(msg(value, "stringValue"));
        return true;
    }
    if (is_kind(value, g_classes.null)) return out += "null", true;
    if (const auto* items = array_items(value)) {
        out.push_back('[');
        for (std::size_t i = 0; i < items->size(); ++i) {
            if (i != 0) out.push_back(',');
            newline(depth + 1);
            if (!json_write(out, (*items)[i], pretty, depth + 1)) return false;
        }
        if (!items->empty()) newline(depth);
        return out.push_back(']'), true;
    }
    if (is_kind(value, g_classes.dictionary)) {
        out.push_back('{');
        const auto* keys = array_items(msg(value, "allKeys"));
        for (std::size_t i = 0; keys != nullptr && i < keys->size(); ++i) {
            if (i != 0) out.push_back(',');
            newline(depth + 1);
            if (!is_string((*keys)[i])) return false;
            json_write_string(out, utf16_of((*keys)[i]));
            out += pretty ? " : " : ":";
            if (!json_write(out, msg(value, "objectForKey:", (*keys)[i]), pretty, depth + 1)) return false;
        }
        if (keys != nullptr && !keys->empty()) newline(depth);
        return out.push_back('}'), true;
    }
    return false;
}

Id json_data(Class, Sel, Id object, std::uint64_t options, Id* error) {
    std::string out;
    if (!json_write(out, object, (options & 1) != 0, 0)) {
        if (error != nullptr) *error = make_error("NSCocoaErrorDomain", 3840, "Invalid object in JSON write");
        return nullptr;
    }
    return data_from(out.data(), out.size());
}
bool json_valid(Class, Sel, Id object) {
    std::string out;
    return json_write(out, object, false, 0);
}

// NSAssertionHandler.

Id handler_current(Class cls, Sel) {
    static Id instance = make_instance(cls);
    return instance;
}
void handler_method(Id, Sel, Sel method, Id object, Id file, std::int64_t line, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    const std::string text = format != nullptr ? format_utf8(utf8_of(format), args) : "";
    va_end(args);
    objc::fatal("*** Assertion failure in -[%s %s], %s:%lld: %s",
                object != nullptr ? objc::class_name_of(objc::class_of(object)) : "?", method,
                file != nullptr ? utf8_pointer(file) : "?", static_cast<long long>(line), text.c_str());
}
void handler_function(Id, Sel, Id function, Id file, std::int64_t line, Id format, ...) {
    std::va_list args;
    va_start(args, format);
    const std::string text = format != nullptr ? format_utf8(utf8_of(format), args) : "";
    va_end(args);
    objc::fatal("*** Assertion failure in %s, %s:%lld: %s", function != nullptr ? utf8_pointer(function) : "?",
                file != nullptr ? utf8_pointer(file) : "?", static_cast<long long>(line), text.c_str());
}

}  // namespace

Id make_nserror(const char* domain, std::int64_t code, const std::string& text) {
    Id info = dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(text)}});
    return msg(as_id(objc::class_named("NSError")), "errorWithDomain:code:userInfo:", string_utf8(domain), code, info);
}

void define_extra() {
    Class root = &objc::g_nsobject_class;
    g_error = Builder("NSError", root)
                  .ivar("_impl")
                  .cmethod("errorWithDomain:code:userInfo:", error_make)
                  .method("initWithDomain:code:userInfo:", error_init)
                  .method("domain", error_domain)
                  .method("code", error_code)
                  .method("userInfo", error_info)
                  .method("localizedDescription", error_description)
                  .method("description", error_debug)
                  .method("copyWithZone:", error_copy)
                  .method("dealloc", error_dealloc)
                  .finish();
    g_charset = Builder("NSCharacterSet", root)
                    .ivar("_impl")
                    .cmethod("whitespaceCharacterSet", charset_class<kWhitespace>)
                    .cmethod("whitespaceAndNewlineCharacterSet", charset_class<kWhitespaceNewline>)
                    .cmethod("newlineCharacterSet", charset_class<kNewline>)
                    .cmethod("decimalDigitCharacterSet", charset_class<kDigit>)
                    .cmethod("letterCharacterSet", charset_class<kLetter>)
                    .cmethod("alphanumericCharacterSet", charset_class<kAlnum>)
                    .cmethod("lowercaseLetterCharacterSet", charset_class<kLower>)
                    .cmethod("uppercaseLetterCharacterSet", charset_class<kUpper>)
                    .cmethod("URLQueryAllowedCharacterSet", charset_class<kUrlQuery>)
                    .cmethod("URLPathAllowedCharacterSet", charset_class<kUrlPath>)
                    .cmethod("URLHostAllowedCharacterSet", charset_class<kUrlHost>)
                    .cmethod("controlCharacterSet", charset_class<kControl>)
                    .cmethod("punctuationCharacterSet", charset_class<kPunctuation>)
                    .cmethod("symbolCharacterSet", charset_class<kSymbol>)
                    .cmethod("characterSetWithCharactersInString:", charset_with_string)
                    .method("characterIsMember:", charset_member)
                    .method("invertedSet", charset_inverted)
                    .method("copyWithZone:", charset_copy)
                    .method("dealloc", charset_dealloc)
                    .finish();
    const auto add = [](const char* name, auto fn, const char* types) {
        objc::class_add_method(g_classes.string, objc::sel_register(name), reinterpret_cast<Imp>(fn), types);
    };
    add("stringByTrimmingCharactersInSet:", string_trim, "@24@0:8@16");
    add("rangeOfCharacterFromSet:", string_range_of_set, "{_NSRange=QQ}24@0:8@16");
    add("componentsSeparatedByCharactersInSet:", string_split_set, "@24@0:8@16");
    add("stringByAddingPercentEncodingWithAllowedCharacters:", string_percent_encode, "@24@0:8@16");
    Builder("NSJSONSerialization", root)
        .cmethod("JSONObjectWithData:options:error:", json_parse)
        .cmethod("dataWithJSONObject:options:error:", json_data)
        .cmethod("isValidJSONObject:", json_valid)
        .finish();
    Builder("NSAssertionHandler", root)
        .cmethod("currentHandler", handler_current)
        .raw("handleFailureInMethod:object:file:lineNumber:description:", handler_method, "v56@0:8:16@24@32q40@48")
        .raw("handleFailureInFunction:file:lineNumber:description:", handler_function, "v48@0:8@16@24q32@40")
        .finish();
}

}  // namespace nightcap::darwin::fnd
