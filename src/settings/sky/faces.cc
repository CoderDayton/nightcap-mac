// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <map>

#include "nightcap/base/fd.h"
#include "settings/common/text.h"
#include "sky_internal.h"

namespace nightcap::settings::sky_internal {
namespace {

constexpr std::string_view kExtensions[] = {".tex", ".png", ".ktx", ".jpg", ".jpeg", ".dds", ".webp"};

std::uint32_t Be32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}
std::uint32_t Le32(const std::uint8_t* p) {
    return (std::uint32_t{p[3]} << 24) | (std::uint32_t{p[2]} << 16) | (std::uint32_t{p[1]} << 8) | p[0];
}
std::uint32_t Le16(const std::uint8_t* p) { return (std::uint32_t{p[1]} << 8) | p[0]; }
std::uint32_t Be16(const std::uint8_t* p) { return (std::uint32_t{p[0]} << 8) | p[1]; }

struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

std::size_t ReadAt(int fd, std::uint8_t* buffer, std::size_t size, off_t offset) {
    const ssize_t got = ::pread(fd, buffer, size, offset);
    return got < 0 ? 0 : static_cast<std::size_t>(got);
}

Result<Size> JpegSize(int fd, const std::string& name) {
    off_t at = 2;
    for (int segment = 0; segment < 256; ++segment) {
        std::uint8_t head[9] = {};
        if (ReadAt(fd, head, sizeof(head), at) < 4 || head[0] != 0xFF) break;
        const std::uint8_t marker = head[1];
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            return Size{Be16(head + 7), Be16(head + 5)};
        }
        at += 2 + static_cast<off_t>(Be16(head + 2));
    }
    return fail(name + " is a damaged JPEG.");
}

Result<Size> ImageSize(int fd, const std::string& name) {
    std::array<std::uint8_t, 44> h{};
    const std::size_t got = ReadAt(fd, h.data(), h.size(), 0);
    const auto starts = [&](std::string_view sig, std::size_t at = 0) {
        return got >= at + sig.size() &&
               std::equal(sig.begin(), sig.end(), h.begin() + static_cast<std::ptrdiff_t>(at),
                          [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
    };
    if (starts("\x89PNG\r\n\x1a\n") && starts("IHDR", 12) && got >= 24) return Size{Be32(&h[16]), Be32(&h[20])};
    if (starts("\xABKTX 11\xBB\r\n\x1a\n") && got >= 44) {
        const bool little = Le32(&h[12]) == 0x04030201;
        if (!little && Be32(&h[12]) != 0x04030201) return fail(name + " is not a PNG, JPEG, WebP, DDS or KTX image.");
        return little ? Size{Le32(&h[36]), Le32(&h[40])} : Size{Be32(&h[36]), Be32(&h[40])};
    }
    if (starts("RIFF") && starts("WEBP", 8)) {
        if (starts("VP8X", 12) && got >= 30) {
            return Size{(Le32(&h[24]) & 0xFFFFFF) + 1, (Le32(&h[27]) & 0xFFFFFF) + 1};
        }
        if (starts("VP8 ", 12) && got >= 30 && h[23] == 0x9D && h[24] == 0x01 && h[25] == 0x2A) {
            return Size{Le16(&h[26]) & 0x3FFF, Le16(&h[28]) & 0x3FFF};
        }
        if (starts("VP8L", 12) && got >= 25 && h[20] == 0x2F) {
            const std::uint32_t bits = Le32(&h[21]);
            return Size{(bits & 0x3FFF) + 1, ((bits >> 14) & 0x3FFF) + 1};
        }
        return fail(name + " is a damaged WebP.");
    }
    if (starts("DDS ") && got >= 20) return Size{Le32(&h[16]), Le32(&h[12])};
    if (starts("\xFF\xD8\xFF")) return JpegSize(fd, name);
    return fail(name + " is not a PNG, JPEG, WebP, DDS or KTX image.");
}

}

std::optional<FaceFile> RecognizeFace(const fs::path& file) {
    const std::string extension = Lower(file.extension().string());
    if (std::ranges::find(kExtensions, extension) == std::end(kExtensions)) return std::nullopt;
    const std::string stem = Lower(file.stem().string());
    if (stem.starts_with('.')) return std::nullopt;
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        const std::string suffix = "_" + std::string(kFaces[face]);
        if (stem.size() > suffix.size() && stem.ends_with(suffix)) {
            return FaceFile{stem.substr(0, stem.size() - suffix.size()), face, extension};
        }
    }
    return std::nullopt;
}

Result<void> CheckFaceImage(const fs::path& file) {
    const std::string name = file.filename().string();
    const UniqueFd fd(::open(file.c_str(), O_RDONLY | O_CLOEXEC));
    std::error_code error;
    const std::uintmax_t bytes = fs::file_size(file, error);
    if (fd.get() < 0 || error) return fail("Cannot read " + name + ".");
    if (bytes > kMaxFaceBytes) return fail(name + " is over 64 MiB.");
    NIGHTCAP_TRY(size, ImageSize(fd.get(), name));
    if (size.width == 0 || size.height == 0) return fail(name + " has no pixels.");
    if (size.width > kMaxFacePixels || size.height > kMaxFacePixels) {
        return fail(name + " is " + std::to_string(size.width) + "×" + std::to_string(size.height) +
                    " px; a sky face can be at most 2048 px.");
    }
    return {};
}

bool FaceGroup::complete() const {
    return std::ranges::all_of(files, [](const auto& face) { return face.size() == 1; });
}

std::size_t FaceGroup::count() const {
    return static_cast<std::size_t>(std::ranges::count_if(files, [](const auto& face) { return !face.empty(); }));
}

std::string FaceGroup::missing() const {
    std::string out;
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        if (files[face].size() == 1) continue;
        if (!out.empty()) out += ", ";
        out += kFaces[face];
    }
    return out;
}

Faces FaceGroup::faces() const {
    Faces out;
    for (std::size_t face = 0; face < kFaces.size(); ++face) out[face] = files[face].front();
    return out;
}

Result<std::vector<FaceGroup>> FindFaceGroups(const fs::path& root, ScanBudget& budget) {
    std::map<std::pair<fs::path, std::string>, FaceGroup> groups;
    std::error_code error;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
    if (error) return fail("Cannot read " + root.string() + ": " + error.message());
    for (; it != fs::recursive_directory_iterator(); it.increment(error)) {
        if (error) return fail("Cannot read " + root.string() + ": " + error.message());
        if (budget.stop.stop_requested()) break;
        if (budget.files_left == 0) {
            budget.exhausted = true;
            break;
        }
        --budget.files_left;
        if (it->is_directory(error)) {
            if (it.depth() + 1 >= kSearchDepth) it.disable_recursion_pending();
            continue;
        }
        const std::optional<FaceFile> face = RecognizeFace(it->path());
        if (!face || !it->is_regular_file(error)) continue;
        FaceGroup& group = groups[{it->path().parent_path(), face->prefix}];
        group.folder = it->path().parent_path();
        group.prefix = face->prefix;
        group.files[face->face].push_back(it->path());
    }
    std::vector<FaceGroup> out;
    for (auto& [key, group] : groups) out.push_back(std::move(group));
    return out;
}

std::string GroupLabel(const FaceGroup& group, const fs::path& root) {
    std::error_code error;
    const fs::path rel = fs::relative(group.folder, root, error);
    const std::string pattern = group.prefix + "_*";
    return error || rel.empty() || rel == "." ? pattern : (rel / pattern).string();
}

Result<Faces> PickPack(const fs::path& source) {
    std::error_code error;
    if (!fs::is_directory(source, error)) return fail(source.string() + " is not a folder.");
    ScanBudget budget;
    NIGHTCAP_TRY(groups, FindFaceGroups(source, budget));
    std::vector<const FaceGroup*> complete;
    for (const FaceGroup& group : groups) {
        if (group.complete()) complete.push_back(&group);
    }
    if (complete.size() > 1 && std::ranges::any_of(complete, [](auto* g) { return g->prefix == "sky512"; })) {
        std::erase_if(complete, [](auto* g) { return g->prefix != "sky512"; });
    }
    if (complete.empty()) {
        if (groups.empty()) {
            return fail("No sky faces (*_bk, *_dn, *_ft, *_lf, *_rt, *_up) in " + source.string() + ".");
        }
        const auto most = std::ranges::max_element(groups, {}, &FaceGroup::count);
        return fail(GroupLabel(*most, source) + " needs exactly one of each face; check " + most->missing() + ".");
    }
    if (complete.size() > 1) {
        std::string sets;
        for (const FaceGroup* group : complete) {
            if (!sets.empty()) sets += ", ";
            sets += GroupLabel(*group, source);
        }
        return fail("More than one sky in " + source.string() + ": " + sets + ". Choose the folder of one.");
    }
    const Faces faces = complete.front()->faces();
    for (const fs::path& face : faces) NIGHTCAP_TRY_VOID(CheckFaceImage(face));
    return faces;
}

}
