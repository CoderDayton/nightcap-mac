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

bool fits_a_socket(const fs::path& folder) { return (folder / "channel.sock").string().size() <= kSocketPathLimit; }

// This user's private folder for `key`, short enough for sockets.
fs::path runtime_folder(const std::string& key) {
    const std::string uid = std::to_string(::getuid());
    fs::path base;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR");
        runtime != nullptr && runtime[0] == '/' && private_base(runtime)) {
        base = runtime;
    } else if (private_base("/run/user/" + uid)) {
        base = "/run/user/" + uid;
    }
    if (base.empty()) return fs::path("/tmp/nightcap-" + uid) / key;
    const char* sandbox = std::getenv("FLATPAK_ID");
    return shared_base(base.lexically_normal(), sandbox == nullptr ? "" : sandbox) / "nightcap" / key;
}

Result<void> ensure_runtime_folder(const fs::path& folder) {
    if (!fits_a_socket(folder)) return fail((folder / "channel.sock").string() + ": too long for a socket path");
    NIGHTCAP_TRY_VOID(ensure_level(folder.parent_path()));
    return ensure_level(folder);
}

fs::path sockets_for(const fs::path& folder) {
    return fits_a_socket(folder) ? folder : runtime_folder(path_key(folder));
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
    const fs::path folder = runtime_folder(install_key());
    NIGHTCAP_TRY_VOID(ensure_runtime_folder(folder));
    return InstanceDir(folder, folder);
}

Result<InstanceDir> InstanceDir::at(fs::path folder) {
    if (!folder.is_absolute()) return fail(folder.string() + ": not an absolute path");
    folder = folder.lexically_normal();
    if (!folder.has_filename()) folder = folder.parent_path();
    const fs::path parent = folder.parent_path();
    struct stat info{};
    if (::stat(parent.c_str(), &info) != 0) return fail(parent.string() + ": cannot stat: " + error_text(errno));
    if (!S_ISDIR(info.st_mode)) return fail(parent.string() + ": not a directory");
    NIGHTCAP_TRY_VOID(ensure_level(folder));
    fs::path sockets = sockets_for(folder);
    if (sockets != folder) NIGHTCAP_TRY_VOID(ensure_runtime_folder(sockets));
    return InstanceDir(std::move(folder), std::move(sockets));
}

std::optional<InstanceDir> InstanceDir::from_environment() {
    const char* value = std::getenv(kInstanceDirVariable);
    if (value == nullptr || value[0] != '/') return std::nullopt;
    const fs::path folder = fs::path(value).lexically_normal();
    if (!check_level(folder)) return std::nullopt;
    const fs::path sockets = sockets_for(folder);
    if (sockets != folder && (!fits_a_socket(sockets) || !check_level(sockets))) return std::nullopt;
    return InstanceDir(folder, sockets);
}

}
