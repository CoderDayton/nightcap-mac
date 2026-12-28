// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CFPropertyList to and from XML and binary (bplist00) data.

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fnd.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using CFIndex = long;

constexpr CFIndex kFormatOpenStep = 1;
constexpr CFIndex kFormatXml = 100;
constexpr CFIndex kFormatBinary = 200;
constexpr std::uint64_t kMutableContainers = 1;
constexpr std::uint64_t kMutableContainersAndLeaves = 2;
constexpr std::int64_t kReadCorrupt = 3840;
constexpr std::int64_t kWriteInvalid = 3852;
constexpr double kSince1970 = 978307200.0;
constexpr int kMaxDepth = 512;

enum class Kind { Unknown, Bool, Integer, Unsigned, Real, String, Data, Date, Array, Dictionary };

Kind kind_of(Id object) {
    if (object == nullptr) return Kind::Unknown;
    if (is_kind(object, g_classes.string)) return Kind::String;
    if (is_kind(object, g_classes.number)) {
        const char* type = msg<const char*>(object, "objCType");
        if (type == nullptr) return Kind::Integer;
        if (type[0] == 'c') return Kind::Bool;
        if (type[0] == 'd' || type[0] == 'f') return Kind::Real;
        if (type[0] == 'Q' && msg<std::uint64_t>(object, "unsignedLongLongValue") >
                                  static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            return Kind::Unsigned;
        return Kind::Integer;
    }
    if (is_kind(object, g_classes.data)) return Kind::Data;
    if (is_kind(object, g_classes.date)) return Kind::Date;
    if (is_kind(object, g_classes.array)) return Kind::Array;
    if (is_kind(object, g_classes.dictionary)) return Kind::Dictionary;
    return Kind::Unknown;
}

// Dictionary entries with string keys, sorted as CF writes them; false if a key is not a string.
bool sorted_entries(Id dictionary, std::vector<std::pair<std::u16string, Id>>& out) {
    const auto* keys = array_items(msg(dictionary, "allKeys"));
    if (keys == nullptr) return true;
    for (Id key : *keys) {
        if (kind_of(key) != Kind::String) return false;
        out.emplace_back(utf16_of(key), msg(dictionary, "objectForKey:", key));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return true;
}

double reference_seconds(Id date) { return msg<double>(date, "timeIntervalSinceReferenceDate"); }

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void append_base64(std::string& out, std::string_view bytes) {
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::size_t n = std::min<std::size_t>(3, bytes.size() - i);
        std::uint32_t triple = 0;
        for (std::size_t j = 0; j < 3; ++j)
            triple = (triple << 8) | (j < n ? static_cast<std::uint8_t>(bytes[i + j]) : 0);
        for (std::size_t j = 0; j < 4; ++j) out.push_back(j <= n ? kBase64[(triple >> (18 - 6 * j)) & 63] : '=');
    }
}

void append_escaped(std::string& out, std::string_view text) {
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out.push_back(c);
        }
    }
}

void append_real(std::string& out, double value) {
    if (std::isnan(value)) {
        out += "nan";
    } else if (std::isinf(value)) {
        out += value > 0 ? "+infinity" : "-infinity";
    } else {
        char buffer[32];
        const auto end = std::to_chars(buffer, buffer + sizeof buffer, value).ptr;
        out.append(buffer, end);
    }
}

bool write_xml(std::string& out, Id object, int depth) {
    if (depth > kMaxDepth) return false;
    const std::string indent(static_cast<std::size_t>(depth), '\t');
    out += indent;
    switch (kind_of(object)) {
    case Kind::Bool: out += msg<bool>(object, "boolValue") ? "<true/>\n" : "<false/>\n"; return true;
    case Kind::Integer:
        out += "<integer>" + std::to_string(msg<std::int64_t>(object, "longLongValue")) + "</integer>\n";
        return true;
    case Kind::Unsigned:
        out += "<integer>" + std::to_string(msg<std::uint64_t>(object, "unsignedLongLongValue")) + "</integer>\n";
        return true;
    case Kind::Real:
        out += "<real>";
        append_real(out, msg<double>(object, "doubleValue"));
        out += "</real>\n";
        return true;
    case Kind::String:
        out += "<string>";
        append_escaped(out, utf8_of(object));
        out += "</string>\n";
        return true;
    case Kind::Data:
        out += "<data>\n" + indent;
        append_base64(out, data_view(object));
        out += "\n" + indent + "</data>\n";
        return true;
    case Kind::Date: {
        const std::time_t seconds = static_cast<std::time_t>(std::floor(reference_seconds(object) + kSince1970));
        std::tm tm{};
        char stamp[32];
        ::gmtime_r(&seconds, &tm);
        std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tm);
        out += std::string("<date>") + stamp + "</date>\n";
        return true;
    }
    case Kind::Array: {
        const auto* items = array_items(object);
        if (items == nullptr || items->empty()) {
            out += "<array/>\n";
            return true;
        }
        out += "<array>\n";
        for (Id item : *items) {
            if (!write_xml(out, item, depth + 1)) return false;
        }
        out += indent + "</array>\n";
        return true;
    }
    case Kind::Dictionary: {
        std::vector<std::pair<std::u16string, Id>> entries;
        if (!sorted_entries(object, entries)) return false;
        if (entries.empty()) {
            out += "<dict/>\n";
            return true;
        }
        out += "<dict>\n";
        for (const auto& [key, value] : entries) {
            out += indent + "\t<key>";
            append_escaped(out, utf8_of(string_from(key)));
            out += "</key>\n";
            if (!write_xml(out, value, depth + 1)) return false;
        }
        out += indent + "</dict>\n";
        return true;
    }
    case Kind::Unknown: return false;
    }
    return false;
}

class BinaryWriter {
public:
    bool add(Id object, int depth) {
        if (depth > kMaxDepth) return false;
        const std::size_t index = objects_.size();
        objects_.push_back({object, kind_of(object), {}});
        Entry& entry = objects_[index];
        if (entry.kind == Kind::Unknown) return false;
        if (entry.kind == Kind::Array) {
            const auto* items = array_items(object);
            std::vector<std::size_t> refs;
            if (items != nullptr) {
                for (Id item : *items) {
                    refs.push_back(objects_.size());
                    if (!add(item, depth + 1)) return false;
                }
            }
            objects_[index].refs = std::move(refs);
        } else if (entry.kind == Kind::Dictionary) {
            std::vector<std::pair<std::u16string, Id>> entries;
            if (!sorted_entries(object, entries)) return false;
            std::vector<std::size_t> keys, values;
            for (const auto& [key, value] : entries) {
                keys.push_back(objects_.size());
                objects_.push_back({string_from(key), Kind::String, {}});
                values.push_back(objects_.size());
                if (!add(value, depth + 1)) return false;
            }
            keys.insert(keys.end(), values.begin(), values.end());
            objects_[index].refs = std::move(keys);
        }
        return true;
    }

    std::string finish() {
        ref_size_ = objects_.size() < 256 ? 1 : objects_.size() < 65536 ? 2 : 4;
        out_ = "bplist00";
        std::vector<std::uint64_t> offsets;
        offsets.reserve(objects_.size());
        for (const Entry& entry : objects_) {
            offsets.push_back(out_.size());
            write(entry);
        }
        const std::uint64_t table = out_.size();
        const int offset_size = table < 256 ? 1 : table < 65536 ? 2 : table < (1ull << 32) ? 4 : 8;
        for (std::uint64_t offset : offsets) put_be(offset, offset_size);
        out_.append(6, '\0');
        out_.push_back(static_cast<char>(offset_size));
        out_.push_back(static_cast<char>(ref_size_));
        put_be(objects_.size(), 8);
        put_be(0, 8);
        put_be(table, 8);
        return std::move(out_);
    }

private:
    struct Entry {
        Id object;
        Kind kind;
        std::vector<std::size_t> refs;
    };

    void put_be(std::uint64_t value, int size) {
        for (int i = size - 1; i >= 0; --i) out_.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
    }
    void put_double(double value) {
        std::uint64_t bits;
        std::memcpy(&bits, &value, sizeof bits);
        put_be(bits, 8);
    }
    void put_int(std::int64_t value) {
        if (value >= 0 && value <= 0xff) {
            out_.push_back('\x10');
            put_be(static_cast<std::uint64_t>(value), 1);
        } else if (value >= 0 && value <= 0xffff) {
            out_.push_back('\x11');
            put_be(static_cast<std::uint64_t>(value), 2);
        } else if (value >= 0 && value <= 0xffffffffll) {
            out_.push_back('\x12');
            put_be(static_cast<std::uint64_t>(value), 4);
        } else {
            out_.push_back('\x13');
            put_be(static_cast<std::uint64_t>(value), 8);
        }
    }
    void put_marker(std::uint8_t high, std::size_t count) {
        if (count < 15) {
            out_.push_back(static_cast<char>(high | count));
        } else {
            out_.push_back(static_cast<char>(high | 0x0f));
            put_int(static_cast<std::int64_t>(count));
        }
    }

    void write(const Entry& entry) {
        Id object = entry.object;
        switch (entry.kind) {
        case Kind::Bool: out_.push_back(msg<bool>(object, "boolValue") ? '\x09' : '\x08'); break;
        case Kind::Integer: put_int(msg<std::int64_t>(object, "longLongValue")); break;
        case Kind::Unsigned:
            out_.push_back('\x14');
            put_be(0, 8);
            put_be(msg<std::uint64_t>(object, "unsignedLongLongValue"), 8);
            break;
        case Kind::Real:
            out_.push_back('\x23');
            put_double(msg<double>(object, "doubleValue"));
            break;
        case Kind::Date:
            out_.push_back('\x33');
            put_double(reference_seconds(object));
            break;
        case Kind::Data: {
            const std::string_view bytes = data_view(object);
            put_marker(0x40, bytes.size());
            out_.append(bytes);
            break;
        }
        case Kind::String: {
            const std::u16string text = utf16_of(object);
            if (std::all_of(text.begin(), text.end(), [](char16_t c) { return c < 0x80; })) {
                put_marker(0x50, text.size());
                for (char16_t c : text) out_.push_back(static_cast<char>(c));
            } else {
                put_marker(0x60, text.size());
                for (char16_t c : text) put_be(c, 2);
            }
            break;
        }
        case Kind::Array:
            put_marker(0xa0, entry.refs.size());
            for (std::size_t ref : entry.refs) put_be(ref, ref_size_);
            break;
        case Kind::Dictionary:
            put_marker(0xd0, entry.refs.size() / 2);
            for (std::size_t ref : entry.refs) put_be(ref, ref_size_);
            break;
        case Kind::Unknown: break;
        }
    }

    std::vector<Entry> objects_;
    std::string out_;
    int ref_size_ = 1;
};

// ---- Binary reader. Every offset and count is checked against the data.

class BinaryReader {
public:
    explicit BinaryReader(std::string_view data) : data_(data) {}

    // Autoreleased, or nil when the data is not a valid bplist00.
    Id read() {
        if (data_.size() < 8 + 32 || data_.substr(0, 8) != "bplist00") return nullptr;
        const std::size_t trailer = data_.size() - 32;
        offset_size_ = static_cast<std::uint8_t>(data_[trailer + 6]);
        ref_size_ = static_cast<std::uint8_t>(data_[trailer + 7]);
        std::uint64_t count = 0, top = 0, table = 0;
        if (!be(trailer + 8, 8, count) || !be(trailer + 16, 8, top) || !be(trailer + 24, 8, table)) return nullptr;
        if (!valid_size(offset_size_) || !valid_size(ref_size_) || count == 0 || top >= count) return nullptr;
        if (table < 8 || table > trailer || count > (trailer - table) / offset_size_) return nullptr;
        table_ = table;
        count_ = count;
        return object(top, 0);
    }

private:
    static bool valid_size(std::uint64_t size) { return size == 1 || size == 2 || size == 4 || size == 8; }

    bool be(std::uint64_t at, std::size_t size, std::uint64_t& out) const {
        if (at > data_.size() || size > data_.size() - at) return false;
        out = 0;
        for (std::size_t i = 0; i < size; ++i) out = (out << 8) | static_cast<std::uint8_t>(data_[at + i]);
        return true;
    }

    bool offset_of(std::uint64_t index, std::uint64_t& out) const {
        return index < count_ && be(table_ + index * offset_size_, offset_size_, out) && out >= 8 && out < table_;
    }

    // The count in a marker's low nibble, or the integer that follows it.
    bool length(std::uint64_t& at, std::uint8_t low, std::uint64_t& out) const {
        if (low != 0x0f) {
            out = low;
            return true;
        }
        std::uint64_t marker = 0;
        if (!be(at, 1, marker) || (marker & 0xf0) != 0x10) return false;
        const std::size_t size = std::size_t{1} << (marker & 0x0f);
        if (size > 8 || !be(at + 1, size, out)) return false;
        at += 1 + size;
        return true;
    }

    bool span(std::uint64_t at, std::uint64_t count, std::uint64_t unit) const {
        return at <= table_ && count <= (table_ - at) / unit;
    }

    double real_at(std::uint64_t at, std::size_t size) const {
        std::uint64_t bits = 0;
        be(at, size, bits);
        if (size == 4) {
            float value;
            const auto narrow = static_cast<std::uint32_t>(bits);
            std::memcpy(&value, &narrow, sizeof value);
            return value;
        }
        double value;
        std::memcpy(&value, &bits, sizeof value);
        return value;
    }

    Id object(std::uint64_t index, int depth) {
        std::uint64_t at = 0, marker = 0;
        // Shared containers can repeat a subtree exponentially; a plain tree visits at most one object per byte.
        if (++visits_ > budget_ || depth > kMaxDepth || !offset_of(index, at) || !be(at, 1, marker)) return nullptr;
        ++at;
        const auto high = static_cast<std::uint8_t>(marker >> 4), low = static_cast<std::uint8_t>(marker & 0x0f);
        switch (high) {
        case 0x0:
            if (marker == 0x08) return boolean_object(false);
            if (marker == 0x09) return boolean_object(true);
            return nullptr;
        case 0x1: {
            const std::size_t size = std::size_t{1} << low;
            std::uint64_t value = 0;
            if (size == 16) {
                if (!be(at + 8, 8, value)) return nullptr;
                return cmsg(g_classes.number, "numberWithUnsignedLongLong:", value);
            }
            if (size > 8 || !be(at, size, value)) return nullptr;
            return keep(number_integer(static_cast<std::int64_t>(value)));
        }
        case 0x2:
            if ((low != 2 && low != 3) || !span(at, 1, std::size_t{1} << low)) return nullptr;
            return keep(number_double(real_at(at, std::size_t{1} << low)));
        case 0x3:
            if (marker != 0x33 || !span(at, 1, 8)) return nullptr;
            return cmsg(g_classes.date, "dateWithTimeIntervalSinceReferenceDate:", real_at(at, 8));
        case 0x4: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || !span(at, count, 1)) return nullptr;
            return data_from(data_.data() + at, count);
        }
        case 0x5: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || !span(at, count, 1)) return nullptr;
            std::u16string text;
            text.reserve(count);
            for (std::uint64_t i = 0; i < count; ++i) text.push_back(static_cast<std::uint8_t>(data_[at + i]));
            return string_from(std::move(text));
        }
        case 0x6: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || !span(at, count, 2)) return nullptr;
            std::u16string text;
            text.reserve(count);
            for (std::uint64_t i = 0; i < count; ++i) {
                std::uint64_t unit = 0;
                be(at + 2 * i, 2, unit);
                text.push_back(static_cast<char16_t>(unit));
            }
            return string_from(std::move(text));
        }
        case 0x7: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || !span(at, count, 1)) return nullptr;
            return string_utf8(data_.substr(at, count));
        }
        case 0x8: {
            std::uint64_t uid = 0;
            if (!be(at, low + 1u, uid)) return nullptr;
            return dictionary_from({{constant_string("CF$UID"), keep(number_integer(static_cast<std::int64_t>(uid)))}});
        }
        case 0xa:
        case 0xc: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || !span(at, count, ref_size_)) return nullptr;
            std::vector<Id> items;
            items.reserve(count);
            for (std::uint64_t i = 0; i < count; ++i) {
                std::uint64_t ref = 0;
                be(at + i * ref_size_, ref_size_, ref);
                Id item = object(ref, depth + 1);
                if (item == nullptr) return nullptr;
                items.push_back(item);
            }
            return array_from(items);
        }
        case 0xd: {
            std::uint64_t count = 0;
            if (!length(at, low, count) || count > std::numeric_limits<std::uint64_t>::max() / 2 ||
                !span(at, count * 2, ref_size_))
                return nullptr;
            std::vector<std::pair<Id, Id>> entries;
            entries.reserve(count);
            for (std::uint64_t i = 0; i < count; ++i) {
                std::uint64_t key_ref = 0, value_ref = 0;
                be(at + i * ref_size_, ref_size_, key_ref);
                be(at + (count + i) * ref_size_, ref_size_, value_ref);
                Id key = object(key_ref, depth + 1);
                Id value = object(value_ref, depth + 1);
                if (key == nullptr || value == nullptr) return nullptr;
                entries.emplace_back(key, value);
            }
            return dictionary_from(entries);
        }
        default: return nullptr;
        }
    }

    std::string_view data_;
    std::uint64_t table_ = 0, count_ = 0;
    std::uint64_t offset_size_ = 1, ref_size_ = 1;
    std::uint64_t visits_ = 0, budget_ = 4 * data_.size() + 1024;
};

// Autoreleased; containers become mutable, and strings and data too with leaves.
Id mutable_copy(Id object, bool leaves) {
    switch (kind_of(object)) {
    case Kind::Array: {
        Id out = keep(msg(cmsg(g_classes.mutable_array, "alloc"), "init"));
        if (const auto* items = array_items(object)) {
            for (Id item : *items) msg<void>(out, "addObject:", mutable_copy(item, leaves));
        }
        return out;
    }
    case Kind::Dictionary: {
        Id out = keep(msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init"));
        if (const auto* keys = array_items(msg(object, "allKeys"))) {
            for (Id key : *keys)
                msg<void>(out, "setObject:forKey:", mutable_copy(msg(object, "objectForKey:", key), leaves), key);
        }
        return out;
    }
    case Kind::String:
    case Kind::Data: return leaves ? keep(msg(object, "mutableCopy")) : object;
    default: return object;
    }
}

void fail(Id* error, std::int64_t code, const char* text) {
    if (error != nullptr) *error = objc::retain(make_nserror("NSCocoaErrorDomain", code, text));
}

Id property_list_create_data(void*, Id list, CFIndex format, std::uint64_t, Id* error) {
    if (error != nullptr) *error = nullptr;
    if (format == kFormatXml) {
        std::string xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
            "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\">\n";
        if (write_xml(xml, list, 0)) {
            xml += "</plist>\n";
            return new_data_from(xml.data(), xml.size());
        }
    } else if (format == kFormatBinary) {
        BinaryWriter writer;
        if (writer.add(list, 0)) {
            const std::string bytes = writer.finish();
            return new_data_from(bytes.data(), bytes.size());
        }
    } else if (format == kFormatOpenStep) {
        fail(error, kWriteInvalid, "Property list format kCFPropertyListOpenStepFormat not supported for writing");
        return nullptr;
    }
    fail(error, kWriteInvalid, "Property list invalid for format");
    return nullptr;
}

Id property_list_create_with_data(void*, Id data, std::uint64_t options, CFIndex* format, Id* error) {
    if (error != nullptr) *error = nullptr;
    const std::string_view bytes = data != nullptr ? data_view(data) : std::string_view{};
    Id list = plist_read(bytes);
    const CFIndex found = bytes.starts_with("bplist00") ? kFormatBinary : kFormatXml;
    if (list == nullptr) {
        fail(error, kReadCorrupt, "The data couldn’t be read because it isn’t in the correct format.");
        return nullptr;
    }
    if (format != nullptr) *format = found;
    if ((options & (kMutableContainers | kMutableContainersAndLeaves)) != 0)
        list = mutable_copy(list, (options & kMutableContainersAndLeaves) == kMutableContainersAndLeaves);
    return objc::retain(list);
}

}  // namespace

Id fnd::plist_read(std::string_view bytes) {
    if (bytes.starts_with("bplist00")) return BinaryReader(bytes).read();
    if (bytes.find("<plist") != std::string_view::npos) return parse_plist(bytes, true);
    return nullptr;
}

std::optional<std::string> fnd::plist_binary(Id list) {
    BinaryWriter writer;
    if (!writer.add(list, 0)) return std::nullopt;
    return writer.finish();
}

void register_cf_property_list(loader::HostLibrary& library) {
    define(library, "_CFPropertyListCreateData", &property_list_create_data);
    define(library, "_CFPropertyListCreateWithData", &property_list_create_with_data);
}

}  // namespace nightcap::darwin
