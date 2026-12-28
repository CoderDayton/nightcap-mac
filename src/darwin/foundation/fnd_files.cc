// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSFileManager's URL methods and NSFileHandle.

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <system_error>

#include "fnd.h"
#include "fnd_url.h"
#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin::fnd {
namespace {

Class g_handle;
std::atomic<FileHandler> g_file_handler{nullptr};

Id path_of_url(Id url) { return url == nullptr ? nullptr : msg(url, "path"); }

Id manager_url_for_directory(Id self, Sel, std::int64_t directory, std::uint64_t, Id, bool create, Id* error) {
    if (error != nullptr) *error = nullptr;
    const std::string path = utf8_of(search_path(directory));
    if (create)
        msg<bool>(self, "createDirectoryAtPath:withIntermediateDirectories:attributes:error:", string_utf8(path), true,
                  nullptr, error);
    return url_from_path(path);
}
Id manager_urls_for_directory(Id, Sel, std::int64_t directory, std::uint64_t) {
    return array_from({url_from_path(utf8_of(search_path(directory)))});
}
bool manager_create_dir_url(Id self, Sel, Id url, bool intermediates, Id attributes, Id* error) {
    return msg<bool>(self, "createDirectoryAtPath:withIntermediateDirectories:attributes:error:", path_of_url(url),
                     intermediates, attributes, error);
}
bool manager_remove_url(Id self, Sel, Id url, Id* error) {
    return msg<bool>(self, "removeItemAtPath:error:", path_of_url(url), error);
}
// The item's place in the trash is left unknown, which the caller must allow for.
bool manager_trash_url(Id, Sel, Id url, Id* resulting, Id* error) {
    if (resulting != nullptr) *resulting = nullptr;
    if (error != nullptr) *error = nullptr;
    const FileHandler handler = file_handler();
    if (url != nullptr && handler != nullptr && handler(FileRequest::kTrash, utf8_of(path_of_url(url)))) return true;
    constexpr std::int64_t kWriteUnknown = 512;  // NSFileWriteUnknownError
    if (error != nullptr)
        *error = make_nserror("NSCocoaErrorDomain", kWriteUnknown, "The item couldn't be moved to the trash.");
    return false;
}
bool manager_move_url(Id self, Sel, Id from, Id to, Id* error) {
    return msg<bool>(self, "moveItemAtPath:toPath:error:", path_of_url(from), path_of_url(to), error);
}
// NSURLRelationship. The item need not exist; the folder must.
bool manager_relationship(Id, Sel, std::int64_t* relationship, Id directory, Id item, Id* error) {
    namespace fs = std::filesystem;
    constexpr std::int64_t kContains = 0, kSame = 1, kOther = 2;
    constexpr std::int64_t kNoSuchFile = 260;  // NSFileReadNoSuchFileError
    Id folder_path = directory != nullptr ? path_of_url(directory) : nullptr;
    Id item_path = item != nullptr ? path_of_url(item) : nullptr;
    std::error_code ec;
    if (folder_path == nullptr || item_path == nullptr || !fs::exists(utf8_of(folder_path), ec)) {
        if (error != nullptr) *error = make_nserror("NSCocoaErrorDomain", kNoSuchFile, "The folder doesn't exist.");
        return false;
    }
    const fs::path folder = fs::weakly_canonical(utf8_of(folder_path), ec);
    const fs::path other = fs::weakly_canonical(utf8_of(item_path), ec);
    std::int64_t found = kOther;
    if (folder == other || fs::equivalent(folder, other, ec)) {
        found = kSame;
    } else {
        const auto [stop, rest] = std::mismatch(folder.begin(), folder.end(), other.begin(), other.end());
        if (stop == folder.end() && rest != other.end()) found = kContains;
    }
    if (relationship != nullptr) *relationship = found;
    return true;
}
bool manager_copy_url(Id self, Sel, Id from, Id to, Id* error) {
    return msg<bool>(self, "copyItemAtPath:toPath:error:", path_of_url(from), path_of_url(to), error);
}
Id manager_contents_url(Id self, Sel, Id url, Id, std::uint64_t, Id* error) {
    Id names = msg(self, "contentsOfDirectoryAtPath:error:", path_of_url(url), error);
    std::vector<Id> urls;
    if (const auto* list = array_items(names)) {
        const std::filesystem::path base = utf8_of(path_of_url(url));
        for (Id name : *list) urls.push_back(url_from_path((base / utf8_of(name)).string()));
    }
    return names == nullptr ? nullptr : array_from(urls);
}
bool manager_create_file(Id, Sel, Id path, Id contents, Id) {
    const int fd = open(utf8_of(path).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    const std::string_view bytes = data_view(contents);
    const bool ok = write(fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size());
    close(fd);
    return ok;
}
Id manager_contents_at_path(Id, Sel, Id path) {
    const int fd = open(utf8_of(path).c_str(), O_RDONLY);
    if (fd < 0) return nullptr;
    std::string bytes;
    char buffer[65536];
    for (ssize_t n; (n = read(fd, buffer, sizeof buffer)) > 0;) bytes.append(buffer, static_cast<std::size_t>(n));
    close(fd);
    return data_from(bytes.data(), bytes.size());
}

struct HandleState {
    int fd = -1;
    bool owned = true;
};

HandleState& handle_of(Id self) { return *state<HandleState>(self); }

[[gnu::always_inline]] inline Id handle_make(int fd, bool owned) {
    Id self = make_instance(g_handle);
    state_slot(self) = new HandleState{fd, owned};
    return keep(self);
}
Id handle_open(const std::string& path, int flags) {
    const int fd = open(path.c_str(), flags | O_CLOEXEC);
    return fd < 0 ? nullptr : handle_make(fd, true);
}
Id handle_for_writing(Class, Sel, Id path) { return handle_open(utf8_of(path), O_WRONLY); }
Id handle_for_reading(Class, Sel, Id path) { return handle_open(utf8_of(path), O_RDONLY); }
Id handle_for_updating(Class, Sel, Id path) { return handle_open(utf8_of(path), O_RDWR); }
Id handle_stdin(Class, Sel) { return handle_make(0, false); }
Id handle_stdout(Class, Sel) { return handle_make(1, false); }
Id handle_stderr(Class, Sel) { return handle_make(2, false); }
Id handle_init_fd(Id self, Sel, int fd, bool close_on_dealloc) {
    state_slot(self) = new HandleState{fd, close_on_dealloc};
    return self;
}
Id handle_read_all(Id self, Sel) {
    std::string bytes;
    char buffer[65536];
    for (ssize_t n; (n = read(handle_of(self).fd, buffer, sizeof buffer)) > 0;)
        bytes.append(buffer, static_cast<std::size_t>(n));
    return data_from(bytes.data(), bytes.size());
}
Id handle_read_length(Id self, Sel, std::uint64_t length) {
    std::string bytes(length, '\0');
    const ssize_t n = read(handle_of(self).fd, bytes.data(), length);
    return data_from(bytes.data(), n > 0 ? static_cast<std::size_t>(n) : 0);
}
void handle_write(Id self, Sel, Id data) {
    const std::string_view bytes = data_view(data);
    std::size_t done = 0;
    while (done < bytes.size()) {
        const ssize_t n = write(handle_of(self).fd, bytes.data() + done, bytes.size() - done);
        if (n <= 0) return;
        done += static_cast<std::size_t>(n);
    }
}
std::uint64_t handle_seek_end(Id self, Sel) {
    return static_cast<std::uint64_t>(lseek(handle_of(self).fd, 0, SEEK_END));
}
void handle_seek(Id self, Sel, std::uint64_t offset) {
    lseek(handle_of(self).fd, static_cast<off_t>(offset), SEEK_SET);
}
std::uint64_t handle_offset(Id self, Sel) { return static_cast<std::uint64_t>(lseek(handle_of(self).fd, 0, SEEK_CUR)); }
void handle_truncate(Id self, Sel, std::uint64_t offset) {
    (void)ftruncate(handle_of(self).fd, static_cast<off_t>(offset));
}
void handle_sync(Id self, Sel) { fsync(handle_of(self).fd); }
void handle_close(Id self, Sel) {
    HandleState& h = handle_of(self);
    if (h.fd >= 0 && h.owned) close(h.fd);
    h.fd = -1;
}
int handle_descriptor(Id self, Sel) { return handle_of(self).fd; }
void handle_dealloc(Id self, Sel) {
    if (auto* h = state<HandleState>(self)) {
        if (h->fd >= 0 && h->owned) close(h->fd);
        delete h;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

template <typename R, typename... A>
void add_manager_method(const char* name, R (*fn)(Id, Sel, A...)) {
    objc::class_add_method(g_classes.file_manager, objc::sel_register(name), reinterpret_cast<Imp>(fn),
                           encode_method<R, A...>());
}

}  // namespace

FileHandler file_handler() { return g_file_handler.load(); }

void define_files() {
    add_manager_method("URLForDirectory:inDomain:appropriateForURL:create:error:", manager_url_for_directory);
    add_manager_method("URLsForDirectory:inDomains:", manager_urls_for_directory);
    add_manager_method("createDirectoryAtURL:withIntermediateDirectories:attributes:error:", manager_create_dir_url);
    add_manager_method("removeItemAtURL:error:", manager_remove_url);
    add_manager_method("trashItemAtURL:resultingItemURL:error:", manager_trash_url);
    add_manager_method("moveItemAtURL:toURL:error:", manager_move_url);
    add_manager_method("getRelationship:ofDirectoryAtURL:toItemAtURL:error:", manager_relationship);
    add_manager_method("copyItemAtURL:toURL:error:", manager_copy_url);
    add_manager_method("contentsOfDirectoryAtURL:includingPropertiesForKeys:options:error:", manager_contents_url);
    add_manager_method("createFileAtPath:contents:attributes:", manager_create_file);
    add_manager_method("contentsAtPath:", manager_contents_at_path);

    g_handle = Builder("NSFileHandle", &objc::g_nsobject_class)
                   .ivar("_impl")
                   .cmethod("fileHandleForWritingAtPath:", handle_for_writing)
                   .cmethod("fileHandleForReadingAtPath:", handle_for_reading)
                   .cmethod("fileHandleForUpdatingAtPath:", handle_for_updating)
                   .cmethod("fileHandleWithStandardInput", handle_stdin)
                   .cmethod("fileHandleWithStandardOutput", handle_stdout)
                   .cmethod("fileHandleWithStandardError", handle_stderr)
                   .method("initWithFileDescriptor:closeOnDealloc:", handle_init_fd)
                   .method("readDataToEndOfFile", handle_read_all)
                   .method("readDataOfLength:", handle_read_length)
                   .method("writeData:", handle_write)
                   .method("seekToEndOfFile", handle_seek_end)
                   .method("seekToFileOffset:", handle_seek)
                   .method("offsetInFile", handle_offset)
                   .method("truncateFileAtOffset:", handle_truncate)
                   .method("synchronizeFile", handle_sync)
                   .method("closeFile", handle_close)
                   .method("fileDescriptor", handle_descriptor)
                   .method("dealloc", handle_dealloc)
                   .finish();
}

}  // namespace nightcap::darwin::fnd

namespace nightcap::darwin {

void set_file_handler(FileHandler handler) { fnd::g_file_handler.store(handler); }

}
