// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define JSON_NOEXCEPTION 1

#include "nightcap/graphics/custom_font.h"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>
#include <vector>

#include "nightcap/runtime/text_file.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMaximumFamilyBytes = 1u << 20;
constexpr std::string_view kIncoming = ".incoming";

std::string lowercase(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
    return result;
}

std::string font_extension(const fs::path& path) { return lowercase(path.extension().string()); }

constexpr std::string_view kBuildFormat = "custom-font-overlay 1";

void describe_file(std::string& out, const fs::path& path) {
    std::error_code error;
    const fs::file_status status = fs::symlink_status(path, error);
    out += path.filename().string();
    out += '\0';
    if (fs::is_regular_file(status)) {
        out += std::to_string(fs::file_size(path, error));
        out += ':';
        out += std::to_string(fs::last_write_time(path, error).time_since_epoch().count());
    }
    out += '\n';
}

void describe_dir(std::string& out, const fs::path& dir) {
    std::vector<fs::path> entries;
    std::error_code error;
    for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error))
        entries.push_back(it->path());
    std::sort(entries.begin(), entries.end());
    for (const fs::path& entry : entries) describe_file(out, entry);
}

std::string build_key(const fs::path& font, const fs::path& stock_fonts_dir) {
    std::string described(kBuildFormat);
    described += '\n';
    describe_file(described, font);
    described += stock_fonts_dir.string() + '\n';
    describe_dir(described, stock_fonts_dir);
    describe_dir(described, stock_fonts_dir / "families");
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char c : described) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ULL;
    }
    std::array<char, 17> hex{};
    std::snprintf(hex.data(), hex.size(), "%016llx", static_cast<unsigned long long>(hash));
    return hex.data();
}

fs::path ready_marker(const fs::path& version) { return fs::path(version.string() + ".ready"); }

std::optional<CustomFontOverlay> read_ready(const fs::path& version, const fs::path& ready) {
    std::error_code error;
    if (!fs::is_directory(fs::symlink_status(version, error))) return std::nullopt;
    std::ifstream in(ready);
    CustomFontOverlay overlay{version, 0, 0};
    if (!(in >> overlay.fonts_linked >> overlay.families_rewritten)) return std::nullopt;
    return overlay;
}

Result<void> write_ready(const fs::path& ready, const CustomFontOverlay& overlay) {
    std::ofstream out(ready, std::ios::trunc);
    out << overlay.fonts_linked << ' ' << overlay.families_rewritten << '\n';
    out.close();
    if (!out) return fail("cannot write " + ready.string());
    return {};
}

bool regular_file(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(fs::symlink_status(path, error));
}

bool has_font_magic(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::array<char, 4> magic{};
    if (!in.read(magic.data(), magic.size())) return false;
    const std::string_view seen(magic.data(), magic.size());
    return seen == std::string_view("\0\1\0\0", 4) || seen == "OTTO" || seen == "true";
}

std::vector<fs::path> font_files(const fs::path& dir) {
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
        if (IsFontFileName(it->path()) && regular_file(it->path())) found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    return found;
}

Result<void> remove_fonts(const fs::path& dir, const fs::path& keep) {
    for (const fs::path& font : font_files(dir)) {
        if (font == keep) continue;
        std::error_code error;
        fs::remove(font, error);
        if (error) return fail("cannot remove " + font.filename().string() + ": " + error.message());
    }
    return {};
}

Result<std::size_t> rewrite_families(const fs::path& stock_families, const fs::path& families, std::string_view asset) {
    std::size_t rewritten = 0;
    std::error_code error;
    for (fs::directory_iterator it(stock_families, error), end; !error && it != end; it.increment(error)) {
        const fs::path& file = it->path();
        const std::string name = lowercase(file.filename().string());
        if (font_extension(file) != ".json" || name.starts_with("noto") || !regular_file(file)) continue;
        const runtime::TextRead text = runtime::ReadTextFile(file, false, kMaximumFamilyBytes);
        if (!text || text.text.size() > kMaximumFamilyBytes) continue;
        nlohmann::json family = nlohmann::json::parse(text.text, nullptr, false);
        if (family.is_discarded() || !family.is_object()) continue;
        const auto faces = family.find("faces");
        if (faces == family.end() || !faces->is_array()) continue;
        for (nlohmann::json& face : *faces) {
            if (face.is_object()) face["assetId"] = asset;
        }
        const fs::path target = families / file.filename();
        if (const Result<void> written = runtime::AtomicWritePrivate(target, family.dump(1, '\t')); !written) {
            return fail("cannot write " + target.string() + ": " + written.error().message);
        }
        ++rewritten;
    }
    return rewritten;
}

}

bool IsFontFileName(const fs::path& path) {
    const std::string extension = font_extension(path);
    return extension == ".ttf" || extension == ".otf";
}

bool IsReplaceableRobloxFont(std::string_view file_name) {
    const std::string name = lowercase(file_name);
    return IsFontFileName(name) && name.find("emoji") == std::string::npos && !name.starts_with("noto") &&
           !name.starts_with(lowercase(kCustomFontAssetStem));
}

fs::path InstalledCustomFont(const fs::path& font_dir) {
    const std::vector<fs::path> fonts = font_files(font_dir);
    return fonts.empty() ? fs::path() : fonts.front();
}

Result<fs::path> InstallCustomFont(const fs::path& font, const fs::path& font_dir) {
    const std::string name = font.filename().string();
    std::error_code error;
    if (!IsFontFileName(font) || !fs::is_regular_file(font, error)) return fail("not a .ttf or .otf file: " + name);
    const std::uintmax_t size = fs::file_size(font, error);
    if (error) return fail("cannot read " + name + ": " + error.message());
    if (size > kMaximumCustomFontBytes) return fail(name + " is larger than 32 MiB");
    if (!has_font_magic(font)) return fail(name + " is not a TrueType or OpenType font");
    fs::create_directories(font_dir, error);
    if (error) return fail("cannot create " + font_dir.string() + ": " + error.message());
    const fs::path incoming = font_dir / kIncoming;
    fs::copy_file(font, incoming, fs::copy_options::overwrite_existing, error);
    if (error) {
        fs::remove(incoming, error);
        return fail("cannot copy " + name + ": " + error.message());
    }
    const fs::path installed = font_dir / name;
    fs::rename(incoming, installed, error);
    if (error) {
        const std::string message = error.message();
        fs::remove(incoming, error);
        return fail("cannot install " + name + ": " + message);
    }
    // With an old font left over, either could load; keep the old one and report it instead.
    if (Result<void> removed = remove_fonts(font_dir, installed); !removed) {
        fs::remove(installed, error);
        return std::unexpected(std::move(removed.error()));
    }
    return installed;
}

Result<void> RemoveCustomFont(const fs::path& font_dir) { return remove_fonts(font_dir, {}); }

Result<CustomFontOverlay> BuildCustomFontOverlay(const fs::path& font, const fs::path& stock_fonts_dir,
                                                 const fs::path& out_dir) {
    std::error_code error;
    if (!IsFontFileName(font) || !fs::is_regular_file(font, error)) return fail("no font file at " + font.string());
    fs::remove_all(out_dir, error);
    if (error) return fail("cannot clear " + out_dir.string() + ": " + error.message());
    const fs::path fonts = out_dir / "content/fonts";
    const fs::path families = fonts / "families";
    fs::create_directories(families, error);
    if (error) return fail("cannot create " + families.string() + ": " + error.message());
    const std::string asset_name = std::string(kCustomFontAssetStem) + font_extension(font);
    fs::copy_file(font, fonts / asset_name, fs::copy_options::overwrite_existing, error);
    if (error) return fail("cannot copy " + font.string() + ": " + error.message());
    CustomFontOverlay overlay{out_dir, 0, 0};
    for (fs::directory_iterator it(stock_fonts_dir, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (!IsReplaceableRobloxFont(name) || !regular_file(it->path())) continue;
        fs::create_symlink(asset_name, fonts / name, error);
        if (error) return fail("cannot link " + (fonts / name).string() + ": " + error.message());
        ++overlay.fonts_linked;
    }
    NIGHTCAP_TRY(rewritten, rewrite_families(stock_fonts_dir / "families", families, "rbxasset://fonts/" + asset_name));
    overlay.families_rewritten = rewritten;
    return overlay;
}

Result<std::optional<CustomFontOverlay>> PrepareCustomFontOverlay(const fs::path& font_dir,
                                                                  const fs::path& stock_fonts_dir,
                                                                  const fs::path& overlay_root) {
    const fs::path font = InstalledCustomFont(font_dir);
    if (font.empty()) return std::optional<CustomFontOverlay>();
    const fs::path current = overlay_root / ("v-" + build_key(font, stock_fonts_dir));
    const fs::path ready = ready_marker(current);
    if (std::optional<CustomFontOverlay> reused = read_ready(current, ready)) return reused;
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    const fs::path version = overlay_root / ("build-" + std::to_string(stamp) + "-" + std::to_string(::getpid()));
    std::error_code error;
    Result<CustomFontOverlay> overlay = BuildCustomFontOverlay(font, stock_fonts_dir, version);
    if (!overlay) {
        fs::remove_all(version, error);
        return std::unexpected(std::move(overlay.error()));
    }
    fs::remove_all(current, error);
    fs::rename(version, current, error);
    if (error) {
        const std::string message = error.message();
        fs::remove_all(version, error);
        return fail("cannot keep " + current.string() + ": " + message);
    }
    overlay->root = current;
    NIGHTCAP_TRY_VOID(write_ready(ready, *overlay));
    // Another Nightcap starting at the same time may still be writing its build- folder.
    const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(1);
    std::vector<fs::path> stale;
    for (fs::directory_iterator it(overlay_root, error), end; !error && it != end; it.increment(error)) {
        if (it->path() == current || it->path() == ready) continue;
        std::error_code age_error;
        const bool building = it->path().filename().string().starts_with("build-") &&
                              fs::last_write_time(it->path(), age_error) > cutoff && !age_error;
        if (!building) stale.push_back(it->path());
    }
    for (const fs::path& old : stale) fs::remove_all(old, error);
    return std::optional<CustomFontOverlay>(std::move(*overlay));
}

}
