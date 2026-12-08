// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Files Nightcap puts in front of the client's own, for reads only. The
// mappings are set before Mach-O code runs and never change after, so reads
// take no lock.

#include "file_overlay.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
namespace {

struct Mapping {
    std::string guest;
    std::string host;
    bool directory = false;
};

std::vector<Mapping>& mappings() {
    static auto* list = new std::vector<Mapping>;
    return *list;
}

const char* trace_filter() {
    static const char* filter = [] {
        const char* value = std::getenv("NIGHTCAP_FILE_TRACE");
        return value != nullptr && *value != '\0' ? value : nullptr;
    }();
    return filter;
}

bool exists(const std::string& path) {
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0;
}

std::string with_slash(std::string directory) {
    if (directory.empty() || directory.back() != '/') directory += '/';
    return directory;
}

// The client names some files through "..", as MacOS/../Resources/ssl.
std::string normal(std::string_view path) {
    if (path.find("/.") == std::string_view::npos && path.find("//") == std::string_view::npos)
        return std::string(path);
    return std::filesystem::path(path).lexically_normal().string();
}

const char* resolve(const char* path, std::string& storage) {
    const std::string wanted = normal(path);
    for (const Mapping& mapping : mappings()) {
        if (!mapping.directory) {
            if (wanted != mapping.guest) continue;
            storage = mapping.host;
            return storage.c_str();
        }
        if (!wanted.starts_with(mapping.guest)) continue;
        std::string candidate = mapping.host + wanted.substr(mapping.guest.size());
        if (!exists(candidate)) continue;
        storage = std::move(candidate);
        return storage.c_str();
    }
    return path;
}

}  // namespace

void overlay_directory(const std::filesystem::path& guest_dir, const std::filesystem::path& host_dir) {
    if (trace_filter() != nullptr)
        std::fprintf(stderr, "  [file] overlay %s/ <- %s/\n", guest_dir.c_str(), host_dir.c_str());
    mappings().push_back(
        {with_slash(guest_dir.lexically_normal().string()), with_slash(host_dir.lexically_normal().string()), true});
}

void overlay_file(const std::filesystem::path& guest_file, const std::filesystem::path& host_file) {
    if (trace_filter() != nullptr)
        std::fprintf(stderr, "  [file] overlay %s <- %s\n", guest_file.c_str(), host_file.c_str());
    // Ahead of the directories, so a file mapped inside one wins.
    mappings().insert(mappings().begin(), {guest_file.lexically_normal().string(), host_file.string(), false});
}

bool overlay_replaces(const std::filesystem::path& guest_file) {
    if (mappings().empty()) return false;
    const std::string wanted = guest_file.lexically_normal().string();
    std::string storage;
    const char* result = resolve(wanted.c_str(), storage);
    return result != wanted.c_str() && exists(result);
}

const char* overlay_read_path(const char* path, std::string& storage) {
    if (path == nullptr) return path;
    const char* result = mappings().empty() ? path : resolve(path, storage);
    if (const char* filter = trace_filter(); filter != nullptr && std::strstr(path, filter) != nullptr) {
        std::fprintf(stderr, "  [file] read %s%s%s\n", path, result != path ? " -> " : "",
                     result != path ? result : "");
    }
    return result;
}

}  // namespace nightcap::darwin
