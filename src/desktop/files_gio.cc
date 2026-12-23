// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>
#include <thread>

#include "nightcap/desktop/files.h"

namespace nightcap::desktop {
namespace {

struct Unref {
    void operator()(void* object) const { g_object_unref(object); }
};

// `method` is OpenFile or OpenDirectory; the portal takes the file as a descriptor.
bool ask_portal(const char* method, const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const std::unique_ptr<GUnixFDList, Unref> files(g_unix_fd_list_new_from_array(&fd, 1));
    const std::unique_ptr<GDBusConnection, Unref> bus(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr));
    if (bus == nullptr) return false;
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    GVariant* reply = g_dbus_connection_call_with_unix_fd_list_sync(
        bus.get(), "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.OpenURI", method, g_variant_new("(sha{sv})", "", 0, &options), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, -1, files.get(), nullptr, nullptr, nullptr);
    if (reply == nullptr) return false;
    g_variant_unref(reply);
    return true;
}

bool open_with_default_app(const std::string& path) {
    const std::unique_ptr<GFile, Unref> file(g_file_new_for_path(path.c_str()));
    char* uri = g_file_get_uri(file.get());
    const bool opened = g_app_info_launch_default_for_uri(uri, nullptr, nullptr) != FALSE;
    g_free(uri);
    return opened;
}

// `fallback` is what a desktop without the portal opens instead.
bool hand_over(const char* method, const std::string& path, std::string fallback) {
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (!std::filesystem::is_directory(status) && !std::filesystem::is_regular_file(status)) return false;
    std::thread([method, path, fallback = std::move(fallback)] {
        if (!ask_portal(method, path) && !open_with_default_app(fallback))
            std::fputs("[nightcap] desktop files: nothing on this desktop opened the file\n", stderr);
    }).detach();
    return true;
}

}

bool OpenLocalFile(const std::string& path) { return hand_over("OpenFile", path, path); }

bool ShowInFolder(const std::string& path) {
    return hand_over("OpenDirectory", path, std::filesystem::path(path).parent_path().string());
}

bool MoveToTrash(const std::string& path) {
    const std::unique_ptr<GFile, Unref> file(g_file_new_for_path(path.c_str()));
    GError* error = nullptr;
    const bool moved = g_file_trash(file.get(), nullptr, &error) != FALSE;
    if (!moved) std::fprintf(stderr, "[nightcap] desktop files: trash failed, code %d\n", error->code);
    g_clear_error(&error);
    return moved;
}

}
