// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// DiskArbitration's volume lookup: a disk is the block device under a mounted
// path, and its description carries the device's model.

#include <sys/stat.h>
#include <sys/sysmacros.h>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "fnd.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using namespace fnd;
namespace fs = std::filesystem;

struct Disk {
    std::string path;
};

Class g_session_class;
Class g_disk_class;

void disk_dealloc(Id self, Sel) {
    delete state<Disk>(self);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// The mount table writes a space, tab, newline or backslash as \ and three octal digits.
std::string unescaped(const std::string& field) {
    const auto octal = [](char c) { return c >= '0' && c <= '7'; };
    std::string out;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 3 < field.size() && octal(field[i + 1]) && octal(field[i + 2]) &&
            octal(field[i + 3])) {
            out.push_back(
                static_cast<char>((field[i + 1] - '0') * 64 + (field[i + 2] - '0') * 8 + (field[i + 3] - '0')));
            i += 3;
        } else {
            out.push_back(field[i]);
        }
    }
    return out;
}

// Btrfs and other virtual-device filesystems report an anonymous st_dev, so
// the mount table's source device is the one to follow.
dev_t mount_device(const std::string& path) {
    std::ifstream mounts("/proc/self/mountinfo");
    std::string line, best_source;
    std::size_t best_length = 0;
    while (std::getline(mounts, line)) {
        std::istringstream fields(line);
        std::string id, parent, numbers, root, point, field;
        fields >> id >> parent >> numbers >> root >> point;
        point = unescaped(point);
        while (fields >> field && field != "-") {
        }
        std::string type, source;
        fields >> type >> source;
        source = unescaped(source);
        const bool inside = path == point || point == "/" ||
                            (path.starts_with(point) && path.size() > point.size() && path[point.size()] == '/');
        if (inside && point.size() >= best_length && source.starts_with("/dev/")) {
            best_length = point.size();
            best_source = source;
        }
    }
    struct stat info{};
    return !best_source.empty() && ::stat(best_source.c_str(), &info) == 0 ? info.st_rdev : 0;
}

std::string trimmed(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(0, 1);
    return text;
}

// Follows partitions to their disk and device-mapper volumes to what they map.
std::string device_model(dev_t device) {
    std::error_code error;
    fs::path node =
        fs::canonical("/sys/dev/block/" + std::to_string(major(device)) + ":" + std::to_string(minor(device)), error);
    for (int depth = 0; !error && depth < 8; ++depth) {
        if (fs::exists(node / "partition")) {
            node = node.parent_path();
            continue;
        }
        if (std::ifstream model(node / "device" / "model"); model) {
            std::string text((std::istreambuf_iterator<char>(model)), std::istreambuf_iterator<char>());
            return trimmed(std::move(text));
        }
        fs::directory_iterator slaves(node / "slaves", error);
        if (error || slaves == fs::directory_iterator()) break;
        node = fs::canonical(slaves->path(), error);
    }
    return {};
}

Id session_create(void*) { return make_instance(g_session_class); }

Id disk_create_from_volume_path(void*, Id session, Id url) {
    Id path = url != nullptr ? msg(url, "path") : nullptr;
    struct stat info{};
    if (session == nullptr || path == nullptr || ::stat(utf8_of(path).c_str(), &info) != 0) return nullptr;
    Id self = make_instance(g_disk_class);
    state_slot(self) = new Disk{utf8_of(path)};
    return self;
}

Id disk_copy_description(Id disk) {
    if (disk == nullptr) return nullptr;
    const std::string& path = state<Disk>(disk)->path;
    struct stat info{};
    dev_t device = ::stat(path.c_str(), &info) == 0 ? info.st_dev : 0;
    if (major(device) == 0) device = mount_device(path);
    std::vector<std::pair<Id, Id>> entries;
    if (const std::string model = device != 0 ? device_model(device) : ""; !model.empty()) {
        entries.emplace_back(constant_string("DADeviceModel"), string_utf8(model));
    }
    return new_dictionary_from(entries);
}

}  // namespace

void register_disk_arbitration(loader::HostLibrary& library) {
    static std::once_flag once;
    std::call_once(once, [] {
        g_session_class = Builder("DASession", &objc::g_nsobject_class).finish();
        g_disk_class =
            Builder("DADisk", &objc::g_nsobject_class).ivar("_impl").method("dealloc", disk_dealloc).finish();
    });
    define(library, "_DASessionCreate", &session_create);
    define(library, "_DADiskCreateFromVolumePath", &disk_create_from_volume_path);
    define(library, "_DADiskCopyDescription", &disk_copy_description);
}

}  // namespace nightcap::darwin
