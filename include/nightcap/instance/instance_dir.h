// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "nightcap/base/result.h"

namespace nightcap::instance {

inline constexpr char kInstanceDirVariable[] = "NIGHTCAP_INSTANCE_DIR";

std::filesystem::path shared_base(const std::filesystem::path& runtime_dir, std::string_view flatpak_id);

class InstanceDir {
public:
    static Result<InstanceDir> for_this_install();
    static Result<InstanceDir> at(std::filesystem::path folder);
    static std::optional<InstanceDir> from_environment();

    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path lock_path() const { return path_ / "instance.lock"; }
    // Where the sockets go: this folder, or a short one in the runtime folder when a socket's path would not fit here.
    const std::filesystem::path& sockets() const { return sockets_; }
    std::filesystem::path channel_path() const { return sockets_ / "channel.sock"; }
    // Where the browser's answer to one sign-in goes. As long as channel.sock, so it fits wherever that does.
    std::filesystem::path sign_in_path(std::string_view key) const { return sockets_ / ("in-" + std::string(key)); }

private:
    InstanceDir(std::filesystem::path path, std::filesystem::path sockets)
        : path_(std::move(path)), sockets_(std::move(sockets)) {}

    std::filesystem::path path_;
    std::filesystem::path sockets_;
};

}
