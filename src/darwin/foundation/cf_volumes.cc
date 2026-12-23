// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Bookmark data and the mounted-volume enumerator from CFURL.

#include <sys/stat.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "fnd.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
using CFIndex = long;

constexpr std::int64_t kNoSuchFile = 4;
constexpr std::int64_t kReadNoSuchFile = 260;
constexpr std::int64_t kReadCorruptFile = 259;

void fail(Id* error, std::int64_t code, const char* text) {
    if (error != nullptr) *error = objc::retain(make_nserror("NSCocoaErrorDomain", code, text));
}

// Apple's "book" bookmark: a header whose size is at byte 12, then a data
// area. The data area starts with the offset of the first table of contents;
// each TOC lists {key, offset, reserved} entries and the next TOC's offset.
// Items are {length, type, bytes}. Offsets are from the data area, little-endian.
class Bookmark {
public:
    explicit Bookmark(std::string_view bytes) : bytes_(bytes) {}

    bool valid() const {
        std::uint32_t header = 0;
        return bytes_.size() >= 16 && bytes_.substr(0, 4) == "book" && u32(12, header) && header >= 16 &&
               header <= bytes_.size();
    }

    // The joined path components, or empty.
    std::string path() const {
        std::uint32_t header = 0, toc = 0;
        if (!valid() || !u32(12, header) || !u32(header, toc)) return {};
        base_ = header;
        for (int hops = 0; hops < 64 && toc != 0; ++hops) {
            std::uint32_t magic = 0, next = 0, count = 0;
            if (!data_u32(toc + 4, magic) || magic != 0xfffffffe || !data_u32(toc + 12, next) ||
                !data_u32(toc + 16, count) || count > 4096)
                return {};
            for (std::uint32_t i = 0; i < count; ++i) {
                std::uint32_t key = 0, offset = 0;
                const std::uint64_t entry = toc + 20ull + 12ull * i;
                if (!data_u32(entry, key) || !data_u32(entry + 4, offset)) return {};
                if (key == 0x1004) return components(offset);
            }
            toc = next;
        }
        return {};
    }

private:
    bool u32(std::uint64_t at, std::uint32_t& out) const {
        if (at > bytes_.size() || bytes_.size() - at < 4) return false;
        out = 0;
        for (std::size_t i = 4; i-- > 0;) out = (out << 8) | static_cast<std::uint8_t>(bytes_[at + i]);
        return true;
    }
    bool data_u32(std::uint64_t at, std::uint32_t& out) const { return u32(base_ + at, out); }

    bool item(std::uint32_t offset, std::uint32_t& type, std::string_view& body) const {
        std::uint32_t length = 0;
        if (!data_u32(offset, length) || !data_u32(offset + 4ull, type)) return false;
        const std::uint64_t at = base_ + offset + 8ull;
        if (at > bytes_.size() || bytes_.size() - at < length) return false;
        body = bytes_.substr(at, length);
        return true;
    }

    std::string components(std::uint32_t offset) const {
        std::uint32_t type = 0;
        std::string_view list;
        if (!item(offset, type, list) || type != 0x0601 || list.size() % 4 != 0) return {};
        std::string path;
        for (std::size_t i = 0; i < list.size(); i += 4) {
            std::uint32_t part_offset = 0;
            for (std::size_t b = 4; b-- > 0;) part_offset = (part_offset << 8) | static_cast<std::uint8_t>(list[i + b]);
            std::string_view part;
            if (!item(part_offset, type, part) || type != 0x0101) return {};
            path += "/";
            path += part;
        }
        return path.empty() ? "/" : path;
    }

    std::string_view bytes_;
    mutable std::uint64_t base_ = 0;
};

Id create_bookmark_from_file(void*, Id url, Id* error) {
    if (error != nullptr) *error = nullptr;
    Id path = url != nullptr ? msg(url, "path") : nullptr;
    const std::string name = path != nullptr ? utf8_of(path) : std::string();
    struct stat info{};
    std::ifstream file;
    // Reading a directory throws, and opening a pipe waits for its writer.
    const bool exists = ::stat(name.c_str(), &info) == 0;
    if (exists && S_ISREG(info.st_mode)) file.open(name, std::ios::binary);
    if (!exists || !file) {
        fail(error, kReadNoSuchFile, "The file doesn’t exist.");
        return nullptr;
    }
    // Qt asks about any file, however large; only an alias is read past its magic.
    std::string bytes;
    char magic[4] = {};
    if (file.is_open() && file.read(magic, sizeof magic) && std::string_view(magic, sizeof magic) == "book") {
        bytes.assign(magic, sizeof magic);
        bytes.append(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    if (!Bookmark(bytes).valid()) {
        fail(error, kReadCorruptFile, "The file isn’t an alias file.");
        return nullptr;
    }
    return new_data_from(bytes.data(), bytes.size());
}

Id create_by_resolving_bookmark(void*, Id bookmark, std::uint64_t, Id, Id, bool* is_stale, Id* error) {
    if (error != nullptr) *error = nullptr;
    if (is_stale != nullptr) *is_stale = false;
    const std::string path = bookmark != nullptr ? Bookmark(data_view(bookmark)).path() : std::string();
    struct stat info{};
    if (path.empty() || ::stat(path.c_str(), &info) != 0) {
        fail(error, kNoSuchFile, "The file couldn’t be opened because it doesn’t exist.");
        return nullptr;
    }
    return new_url_from_path(path);
}

struct EnumeratorState {
    std::vector<Id> urls;  // retained
    std::size_t next = 0;
};

// mountinfo writes a space in a path as \040.
std::string unescape_mount(const std::string& field) {
    std::string out;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && field.size() - i >= 4) {
            out.push_back(
                static_cast<char>(((field[i + 1] - '0') << 6) | ((field[i + 2] - '0') << 3) | (field[i + 3] - '0')));
            i += 3;
        } else {
            out.push_back(field[i]);
        }
    }
    return out;
}

// "/" and the block devices mounted where desktops put removable and extra
// disks, as the Finder would list them.
std::vector<std::string> mounted_volumes() {
    std::vector<std::string> volumes{"/"};
    std::ifstream mounts("/proc/self/mountinfo");
    std::string line;
    while (std::getline(mounts, line)) {
        std::istringstream fields(line);
        std::string id, parent, device, root, point, word;
        if (!(fields >> id >> parent >> device >> root >> point)) continue;
        while (fields >> word && word != "-") {
        }
        std::string type, source;
        if (!(fields >> type >> source) || !source.starts_with("/dev/")) continue;
        point = unescape_mount(point);
        if (point.starts_with("/media/") || point.starts_with("/run/media/") || point.starts_with("/mnt/"))
            volumes.push_back(point);
    }
    return volumes;
}

Class g_enumerator_class;

void enumerator_dealloc(Id self, Sel) {
    if (auto* s = state<EnumeratorState>(self)) {
        for (Id url : s->urls) objc::release(url);
        delete s;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id enumerator_for_mounted_volumes(void*, std::uint64_t, Id) {
    static std::once_flag once;
    std::call_once(once, [] {
        g_enumerator_class = Builder("__NSCFURLEnumerator", &objc::g_nsobject_class)
                                 .ivar("_impl")
                                 .method("dealloc", enumerator_dealloc)
                                 .finish();
    });
    Id enumerator = make_instance(g_enumerator_class);
    auto* s = new EnumeratorState;
    for (const std::string& volume : mounted_volumes()) s->urls.push_back(new_url_from_path(volume));
    state_slot(enumerator) = s;
    return enumerator;
}

enum Result : CFIndex { kSuccess = 1, kEnd = 2 };

// The URL stays owned by the enumerator.
CFIndex enumerator_next_url(Id enumerator, Id* url, Id* error) {
    if (error != nullptr) *error = nullptr;
    auto& s = *state<EnumeratorState>(enumerator);
    if (s.next >= s.urls.size()) {
        if (url != nullptr) *url = nullptr;
        return kEnd;
    }
    if (url != nullptr) *url = s.urls[s.next];
    ++s.next;
    return kSuccess;
}

}  // namespace

void register_cf_volumes(loader::HostLibrary& library) {
    define(library, "_CFURLCreateBookmarkDataFromFile", &create_bookmark_from_file);
    define(library, "_CFURLCreateByResolvingBookmarkData", &create_by_resolving_bookmark);
    define(library, "_CFURLEnumeratorCreateForMountedVolumes", &enumerator_for_mounted_volumes);
    define(library, "_CFURLEnumeratorGetNextURL", &enumerator_next_url);
}

}  // namespace nightcap::darwin
