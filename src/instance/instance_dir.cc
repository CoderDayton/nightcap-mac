// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/instance_dir.h"

#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <string>
#include <string_view>
#include <system_error>

#include "nightcap/instance/install.h"

namespace nightcap::instance {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kSocketPathLimit = sizeof(sockaddr_un{}.sun_path) - 1;

std::string error_text(int error) { return std::error_code(error, std::generic_category()).message(); }

bool private_base(const fs::path& path) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) return false;
    return S_ISDIR(info.st_mode) && info.st_uid == ::getuid() && (info.st_mode & 077) == 0;
}

Result<void> check_level(const fs::path& path) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) return fail(path.string() + ": cannot stat: " + error_text(errno));
    if (!S_ISDIR(info.st_mode)) return fail(path.string() + ": not a directory");
    if (info.st_uid != ::getuid()) return fail(path.string() + ": not owned by this user");
    if ((info.st_mode & 07777) != 0700) return fail(path.string() + ": its mode is not 0700");
    return {};
}

Result<void> ensure_level(const fs::path& path) {
    if (::mkdir(path.c_str(), 0700) == 0) {
        struct stat info{};
        if (::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == ::getuid() &&
            (info.st_mode & 07777) != 0700 && ::chmod(path.c_str(), 0700) != 0) {
            return fail(path.string() + ": cannot set mode 0700: " + error_text(errno));
        }
    } else if (errno != EEXIST) {
        return fail(path.string() + ": cannot create: " + error_text(errno));
    }
    return check_level(path);
}

Result<void> check_socket_room(const fs::path& folder) {
    const std::string socket = (folder / "channel.sock").string();
    if (socket.size() > kSocketPathLimit) return fail(socket + ": too long for a socket path");
    return {};
}

}

fs::path shared_base(const fs::path& runtime_dir, std::string_view flatpak_id) {
    if (flatpak_id.empty() || flatpak_id == "." || flatpak_id == ".." ||
        flatpak_id.find('/') != std::string_view::npos) {
        return runtime_dir;
    }
    return runtime_dir / "app" / flatpak_id;
}

Result<InstanceDir> InstanceDir::for_this_install() {
    const std::string uid = std::to_string(::getuid());
    const std::string key = install_key();
    fs::path base;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR");
        runtime != nullptr && runtime[0] == '/' && private_base(runtime)) {
        base = runtime;
    } else if (private_base("/run/user/" + uid)) {
        base = "/run/user/" + uid;
    }
    if (!base.empty()) {
        const char* sandbox = std::getenv("FLATPAK_ID");
        const fs::path folder =
            shared_base(base.lexically_normal(), sandbox == nullptr ? "" : sandbox) / "nightcap" / key;
        NIGHTCAP_TRY_VOID(check_socket_room(folder));
        NIGHTCAP_TRY_VOID(ensure_level(folder.parent_path()));
        NIGHTCAP_TRY_VOID(ensure_level(folder));
        return InstanceDir(folder);
    }
    const fs::path folder = fs::path("/tmp/nightcap-" + uid) / key;
    NIGHTCAP_TRY_VOID(check_socket_room(folder));
    NIGHTCAP_TRY_VOID(ensure_level(folder.parent_path()));
    NIGHTCAP_TRY_VOID(ensure_level(folder));
    return InstanceDir(folder);
}

Result<InstanceDir> InstanceDir::at(fs::path folder) {
    if (!folder.is_absolute()) return fail(folder.string() + ": not an absolute path");
    folder = folder.lexically_normal();
    if (!folder.has_filename()) folder = folder.parent_path();
    NIGHTCAP_TRY_VOID(check_socket_room(folder));
    const fs::path parent = folder.parent_path();
    struct stat info{};
    if (::stat(parent.c_str(), &info) != 0) return fail(parent.string() + ": cannot stat: " + error_text(errno));
    if (!S_ISDIR(info.st_mode)) return fail(parent.string() + ": not a directory");
    NIGHTCAP_TRY_VOID(ensure_level(folder));
    return InstanceDir(std::move(folder));
}

std::optional<InstanceDir> InstanceDir::from_environment() {
    const char* value = std::getenv(kInstanceDirVariable);
    if (value == nullptr || value[0] != '/') return std::nullopt;
    const fs::path folder = fs::path(value).lexically_normal();
    if (!check_socket_room(folder) || !check_level(folder)) return std::nullopt;
    return InstanceDir(folder);
}

}
