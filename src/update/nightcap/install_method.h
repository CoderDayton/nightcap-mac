// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_NIGHTCAP_INSTALL_METHOD_H_
#define NIGHTCAP_UPDATE_NIGHTCAP_INSTALL_METHOD_H_

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "update/io/util.h"

namespace nightcap::update {

enum class InstallKind { kAppImage, kArch, kDeb, kRpm, kFlatpak, kNix, kSource };

std::string_view InstallKindName(InstallKind kind);

struct InstallMethod {
    InstallKind kind = InstallKind::kSource;
    Path appimage;
    // The system package owning the executable; only "nightcap-mac" matches the release packages.
    std::string package;
    std::string distro_version;
    bool self_update = false;
    std::string command;
    std::string reason;
};

struct InstallProbe {
    Path executable;
    std::optional<std::string> appimage_variable;
    bool flatpak = false;
    std::string os_id;
    std::string os_version_id;
    // `manager` is pacman, dpkg or rpm; nullopt when it owns no package for `path`.
    std::function<std::optional<std::string>(std::string_view manager, const Path& path)> owner;
    std::function<bool(std::string_view program)> has_program;
    std::function<bool(const Path& file)> writable_regular_file;
};

InstallMethod DetectInstallMethod(const InstallProbe& probe);

InstallProbe SystemInstallProbe();

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_NIGHTCAP_INSTALL_METHOD_H_
