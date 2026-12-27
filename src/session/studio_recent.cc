// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/studio_recent.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <variant>

#include "nightcap/runtime/text_file.h"

namespace nightcap::session {
namespace {

constexpr std::size_t kLargestPreferences = 16U << 20U;
// Property list dates count from 2001.
constexpr double kAppleEpoch = 978307200.0;

struct Date {
    std::int64_t unix_seconds = 0;
};
using Value = std::variant<std::monostate, std::string, std::int64_t, Date>;

// A binary property list, read only as far as a flat dictionary of strings, integers and dates.
class Plist {
public:
    explicit Plist(std::string_view data) : data_(data) {}

    std::vector<std::pair<std::string, Value>> TopDictionary() const {
        constexpr std::size_t kTrailer = 32;
        if (!data_.starts_with("bplist00") || data_.size() < 8 + kTrailer) return {};
        const std::size_t trailer = data_.size() - kTrailer;
        const std::size_t offset_size = Byte(trailer + 6);
        const std::size_t ref_size = Byte(trailer + 7);
        const std::uint64_t count = Big(trailer + 8, 8);
        const std::uint64_t top = Big(trailer + 16, 8);
        const std::uint64_t table = Big(trailer + 24, 8);
        if (offset_size == 0 || offset_size > 8 || ref_size == 0 || ref_size > 8) return {};
        if (table > trailer || count > (trailer - table) / offset_size || top >= count) return {};

        const auto offset_of = [&](std::uint64_t ref) -> std::size_t {
            return ref < count ? Big(table + ref * offset_size, offset_size) : data_.size();
        };
        std::size_t at = offset_of(top);
        if ((Byte(at) >> 4U) != 0xD) return {};
        const std::optional<std::uint64_t> entries = Length(at);
        if (!entries || *entries > (data_.size() - at) / (2 * ref_size)) return {};

        std::vector<std::pair<std::string, Value>> dictionary;
        dictionary.reserve(*entries);
        for (std::uint64_t i = 0; i < *entries; ++i) {
            const Value key = Read(offset_of(Big(at + i * ref_size, ref_size)));
            const auto* name = std::get_if<std::string>(&key);
            if (name == nullptr) continue;
            dictionary.emplace_back(*name, Read(offset_of(Big(at + (*entries + i) * ref_size, ref_size))));
        }
        return dictionary;
    }

private:
    std::uint8_t Byte(std::size_t at) const { return at < data_.size() ? static_cast<std::uint8_t>(data_[at]) : 0; }
    std::uint64_t Big(std::size_t at, std::size_t bytes) const {
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < bytes; ++i) value = (value << 8U) | Byte(at + i);
        return value;
    }
    // The count in the marker at `at`, which moves on to the first byte after it.
    std::optional<std::uint64_t> Length(std::size_t& at) const {
        std::uint64_t length = Byte(at++) & 0x0FU;
        if (length != 0x0F) return length;
        const std::uint8_t marker = Byte(at);
        if ((marker >> 4U) != 0x1 || (marker & 0x0FU) > 3) return std::nullopt;
        const std::size_t bytes = std::size_t{1} << (marker & 0x0FU);
        length = Big(at + 1, bytes);
        at += 1 + bytes;
        return length;
    }
    Value Read(std::size_t at) const {
        const std::uint8_t marker = Byte(at);
        switch (marker >> 4U) {
        case 0x1: {
            if ((marker & 0x0FU) > 3) return {};
            return static_cast<std::int64_t>(Big(at + 1, std::size_t{1} << (marker & 0x0FU)));
        }
        case 0x3: {
            const double seconds = std::bit_cast<double>(Big(at + 1, 8)) + kAppleEpoch;
            if (marker != 0x33 || !std::isfinite(seconds) || std::abs(seconds) > 1e12) return {};
            return Date{static_cast<std::int64_t>(seconds)};
        }
        case 0x5: {
            const std::optional<std::uint64_t> length = Length(at);
            if (!length || at > data_.size() || *length > data_.size() - at) return {};
            return std::string(data_.substr(at, *length));
        }
        case 0x6: return Utf16(at);
        default: return {};
        }
    }
    Value Utf16(std::size_t at) const {
        const std::optional<std::uint64_t> length = Length(at);
        if (!length || at > data_.size() || *length > (data_.size() - at) / 2) return {};
        std::string text;
        for (std::uint64_t i = 0; i < *length; ++i) {
            auto point = static_cast<std::uint32_t>(Big(at + i * 2, 2));
            if (point >= 0xD800 && point < 0xDC00 && i + 1 < *length) {
                const auto low = static_cast<std::uint32_t>(Big(at + (i + 1) * 2, 2));
                if (low >= 0xDC00 && low < 0xE000) {
                    point = 0x10000 + ((point - 0xD800) << 10U) + (low - 0xDC00);
                    ++i;
                }
            }
            Append(text, point);
        }
        return text;
    }
    static void Append(std::string& text, std::uint32_t point) {
        const auto put = [&text](std::uint32_t byte) { text.push_back(static_cast<char>(byte)); };
        if (point < 0x80) {
            put(point);
        } else if (point < 0x800) {
            put(0xC0 | (point >> 6U));
            put(0x80 | (point & 0x3F));
        } else if (point < 0x10000) {
            put(0xE0 | (point >> 12U));
            put(0x80 | ((point >> 6U) & 0x3F));
            put(0x80 | (point & 0x3F));
        } else {
            put(0xF0 | (point >> 18U));
            put(0x80 | ((point >> 12U) & 0x3F));
            put(0x80 | ((point >> 6U) & 0x3F));
            put(0x80 | (point & 0x3F));
        }
    }

    std::string_view data_;
};

// Newest first, each file once, at most the limit.
void Tidy(std::vector<StudioFile>& files) {
    std::ranges::stable_sort(files, std::ranges::greater{}, &StudioFile::opened);
    std::vector<StudioFile> kept;
    for (StudioFile& file : files) {
        if (kept.size() == kStudioFileLimit) break;
        if (std::ranges::find(kept, file.path, &StudioFile::path) == kept.end()) kept.push_back(std::move(file));
    }
    files = std::move(kept);
}

}

std::vector<StudioFile> ParseStudioFiles(std::string_view plist) {
    // The list flattens to "<user id>rbxRecentFiles_v03.<entry><field>" keys.
    std::map<std::string, StudioFile> entries;
    for (const auto& [key, value] : Plist(plist).TopDictionary()) {
        if (!key.contains("rbxRecentFiles_v03.")) continue;
        constexpr std::string_view kName = "name";
        constexpr std::string_view kTime = "lastReadTime";
        if (const auto* path = std::get_if<std::string>(&value); path != nullptr && key.ends_with(kName)) {
            entries[key.substr(0, key.size() - kName.size())].path = *path;
        } else if (const auto* date = std::get_if<Date>(&value); date != nullptr && key.ends_with(kTime)) {
            entries[key.substr(0, key.size() - kTime.size())].opened = date->unix_seconds;
        }
    }

    std::vector<StudioFile> files;
    for (auto& [entry, found] : entries) {
        if (!found.path.empty()) files.push_back(std::move(found));
    }
    Tidy(files);
    return files;
}

std::vector<StudioFile> ReadStudioFiles(const std::filesystem::path& preferences) {
    const runtime::TextRead read = runtime::ReadTextFile(preferences, true, kLargestPreferences);
    return read ? ParseStudioFiles(read.text) : std::vector<StudioFile>{};
}

}
