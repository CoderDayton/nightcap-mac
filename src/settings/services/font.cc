// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/font.h"

#include <fontconfig/fontconfig.h>
#include <fontconfig/fcfreetype.h>

#include "nightcap/graphics/custom_font.h"

namespace nightcap::settings {

Result<std::string> FontFamily(const std::filesystem::path& file) {
    const std::string refused = file.filename().string() + " is not a font Nightcap can read.";
    if (!graphics::IsFontFileName(file)) return fail(refused);
    if (std::error_code error; !std::filesystem::is_regular_file(file, error)) return fail(refused);
    int count = 0;
    FcPattern* pattern = FcFreeTypeQuery(reinterpret_cast<const FcChar8*>(file.c_str()), 0, nullptr, &count);
    if (pattern == nullptr) return fail(refused);
    FcChar8* family = nullptr;
    std::string name;
    if (FcPatternGetString(pattern, FC_FAMILY, 0, &family) == FcResultMatch && family != nullptr) {
        name = reinterpret_cast<const char*>(family);
    }
    FcPatternDestroy(pattern);
    if (name.empty()) return fail(refused);
    return name;
}

std::optional<InstalledFont> CurrentFont(const std::filesystem::path& font_dir) {
    const std::filesystem::path file = graphics::InstalledCustomFont(font_dir);
    if (file.empty()) return std::nullopt;
    Result<std::string> family = FontFamily(file);
    return InstalledFont{file, family ? *family : std::string()};
}

Result<InstalledFont> InstallFont(const std::filesystem::path& file, const std::filesystem::path& font_dir) {
    NIGHTCAP_TRY(family, FontFamily(file));
    NIGHTCAP_TRY(installed, graphics::InstallCustomFont(file, font_dir));
    return InstalledFont{installed, family};
}

Result<void> RemoveFont(const std::filesystem::path& font_dir) { return graphics::RemoveCustomFont(font_dir); }

}
