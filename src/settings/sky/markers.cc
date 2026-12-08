// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <charconv>
#include <sstream>

#include "nightcap/base/fd.h"
#include "nightcap/runtime/text_file.h"
#include "settings/common/hash.h"
#include "sky_internal.h"

namespace nightcap::settings::sky_internal {
namespace {

constexpr std::string_view kMarkerFormat = "nightcap-sky 1";

template <typename T>
bool Number(std::string_view text, T& out, int base = 10) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return error == std::errc() && end == text.data() + text.size();
}

std::vector<std::string_view> Split(std::string_view line, char separator) {
    std::vector<std::string_view> parts;
    for (std::size_t start = 0;;) {
        const std::size_t end = line.find(separator, start);
        parts.push_back(line.substr(start, end - start));
        if (end == std::string_view::npos) return parts;
        start = end + 1;
    }
}

std::optional<std::map<std::string, FaceStamp>> ParseStamps(std::istringstream& in) {
    std::map<std::string, FaceStamp> stamps;
    for (std::string line; std::getline(in, line);) {
        if (line.empty()) continue;
        const std::vector<std::string_view> parts = Split(line, '\t');
        FaceStamp stamp;
        if (parts.size() != 4 || parts[0].empty() || parts[0].find('/') != std::string_view::npos ||
            !Number(parts[1], stamp.size) || !Number(parts[2], stamp.mtime_ns) || !Number(parts[3], stamp.hash, 16)) {
            return std::nullopt;
        }
        stamps[std::string(parts[0])] = stamp;
    }
    return stamps;
}

std::optional<std::string> ReadSmall(const fs::path& file) {
    runtime::TextRead read = runtime::ReadTextFile(file, true, 1 << 20);
    if (!read || read.missing) return std::nullopt;
    return std::move(read.text);
}

}

std::optional<FaceStamp> Stat(const fs::path& file) {
    struct stat info{};
    if (::stat(file.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return std::nullopt;
    return FaceStamp{
        static_cast<std::uintmax_t>(info.st_size),
        std::int64_t{info.st_mtim.tv_sec} * 1000000000 + info.st_mtim.tv_nsec, 0};
}

Result<std::uint64_t> HashFile(const fs::path& file, const std::stop_token& stop) {
    const UniqueFd fd(::open(file.c_str(), O_RDONLY | O_CLOEXEC));
    if (fd.get() < 0) return fail(runtime::ErrnoMessage("Cannot read " + file.filename().string(), errno));
    std::string buffer(1 << 20, '\0');
    std::uint64_t hash = common::kHashSeed;
    for (;;) {
        if (stop.stop_requested()) return fail("cancelled");
        const ssize_t got = ::read(fd.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return fail(runtime::ErrnoMessage("Cannot read " + file.filename().string(), errno));
        if (got == 0) return hash;
        hash = common::Hash64(std::string_view(buffer.data(), static_cast<std::size_t>(got)), hash);
    }
}

fs::path InstalledMarkerPath(const fs::path& library) { return library / ".installed"; }
fs::path KeptMarkerPath(const fs::path& pack) { return pack / ".kept"; }
fs::path PackStampsPath(const fs::path& pack) { return pack / ".stamps"; }

std::string StampsText(const std::map<std::string, FaceStamp>& stamps) {
    std::string out;
    for (const auto& [file, stamp] : stamps) {
        out += file + "\t" + std::to_string(stamp.size) + "\t" + std::to_string(stamp.mtime_ns) + "\t" +
               common::HashHex(stamp.hash) + "\n";
    }
    return out;
}

std::string MarkerText(const InstalledMarker& marker) {
    return marker.name + "\n" + std::string(kMarkerFormat) + "\n" + StampsText(marker.files);
}

std::optional<InstalledMarker> ReadInstalledMarker(const fs::path& library) {
    const std::optional<std::string> text = ReadSmall(InstalledMarkerPath(library));
    if (!text) return std::nullopt;
    std::istringstream in(*text);
    InstalledMarker marker;
    std::getline(in, marker.name);
    if (marker.name.empty()) return std::nullopt;
    std::string format;
    if (!std::getline(in, format) || format != kMarkerFormat) return marker;
    if (auto stamps = ParseStamps(in)) marker.files = std::move(*stamps);
    return marker;
}

std::optional<std::map<std::string, FaceStamp>> ReadPackStamps(const fs::path& pack) {
    const std::optional<std::string> text = ReadSmall(PackStampsPath(pack));
    if (!text) return std::nullopt;
    std::istringstream in(*text);
    return ParseStamps(in);
}

fs::path SkyFace(const fs::path& sky_folder, std::string_view kind, std::size_t face) {
    return sky_folder / (std::string(kind) + "_" + std::string(kFaces[face]) + ".tex");
}

bool ValidLibraryName(std::string_view name) {
    return !name.empty() && !name.starts_with('.') && name.find('/') == std::string_view::npos;
}

std::string CleanName(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        out += (c == '/' || c == '\\' || byte < 0x20 || byte == 0x7F) ? '-' : c;
    }
    out.erase(0, out.find_first_not_of(" ."));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > kNameBytes) {
        out.resize(kNameBytes);
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();
        if (!out.empty() && static_cast<unsigned char>(out.back()) >= 0xC0) out.pop_back();
        while (!out.empty() && out.back() == ' ') out.pop_back();
    }
    return out.empty() ? std::string("Sky") : out;
}

}

namespace nightcap::settings {

std::filesystem::path SkyFolder(const std::filesystem::path& asset_overlay) {
    return asset_overlay / "PlatformContent" / "pc" / "textures" / "sky";
}

bool HasCustomSky(const std::filesystem::path& asset_overlay) {
    const std::filesystem::path folder = SkyFolder(asset_overlay);
    for (std::size_t face = 0; face < sky_internal::kFaces.size(); ++face) {
        if (sky_internal::Stat(sky_internal::SkyFace(folder, "sky512", face))) return true;
    }
    return false;
}

}
