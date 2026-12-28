// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// What libSystem answers for dyld: the loaded images, main executable first.

#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "generated/abi.h"
#include "images.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

extern "C" const char __ehdr_start __attribute__((visibility("hidden")));

namespace nightcap::darwin {
namespace {

struct Images {
    std::vector<std::string> paths;
    std::vector<std::uintptr_t> headers;
    std::vector<std::intptr_t> slides;
};

// Never freed: callers keep the name pointers _dyld_get_image_name returns.
std::atomic<const Images*> g_images{nullptr};

// dyld_all_image_infos version 2; with no dyld image, dyldImageLoadAddress stays null.
struct ImageEntry {
    const void* header;
    const char* path;
    std::uint64_t modified;
};

struct AllImageInfos {
    std::uint32_t version;
    std::uint32_t count;
    const ImageEntry* entries;
    void* notification;
    bool detached_from_shared_region;
    bool libsystem_initialized;
    const void* dyld_header;
};
static_assert(sizeof(ImageEntry) == 24);
static_assert(offsetof(AllImageInfos, entries) == 8 && offsetof(AllImageInfos, detached_from_shared_region) == 24 &&
              offsetof(AllImageInfos, dyld_header) == 32 && sizeof(AllImageInfos) == 40);

AllImageInfos g_all_image_infos{2, 0, nullptr, nullptr, false, true, nullptr};

const Images* images() { return g_images.load(std::memory_order_acquire); }

std::uint32_t darwin_dyld_image_count() {
    const Images* current = images();
    return current == nullptr ? 0 : static_cast<std::uint32_t>(current->paths.size());
}

const char* darwin_dyld_get_image_name(std::uint32_t index) {
    const Images* current = images();
    if (current == nullptr || index >= current->paths.size()) return nullptr;
    return current->paths[index].c_str();
}

// The image's mach_header as loaded; Qt reads the main one's load commands.
const void* darwin_dyld_get_image_header(std::uint32_t index) {
    const Images* current = images();
    if (current == nullptr || index >= current->headers.size()) return nullptr;
    return reinterpret_cast<const void*>(current->headers[index]);
}

// Fails with the size it needs when the buffer is short.
std::intptr_t darwin_dyld_get_image_vmaddr_slide(std::uint32_t index) {
    const Images* current = images();
    return current == nullptr || index >= current->slides.size() ? 0 : current->slides[index];
}

std::string& helper_launcher() {
    static auto* path = new std::string;
    return *path;
}

// Fails instead of faulting where nothing is mapped.
bool read_own_memory(std::uintptr_t from, void* to, std::size_t size) {
    const iovec local{to, size};
    const iovec remote{reinterpret_cast<void*>(from), size};
    return ::process_vm_readv(::getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(size);
}

// Studio has one function for its program's folder. Whoever called that function to find StudioMCP has the name as a
// constant right after the call. `frame` is the frame of what the function called.
bool wants_helper(const void* frame) {
    std::uintptr_t folder_frame = 0;
    std::uintptr_t caller[2] = {};
    char code[32];
    return read_own_memory(reinterpret_cast<std::uintptr_t>(frame), &folder_frame, sizeof folder_frame) &&
           read_own_memory(folder_frame, caller, sizeof caller) && read_own_memory(caller[1], code, sizeof code) &&
           std::string_view(code, sizeof code).find("StudioMC") != std::string_view::npos;
}

int darwin_NSGetExecutablePath(char* buffer, std::uint32_t* size) {
    if (size == nullptr) return -1;
    const std::string& launcher = helper_launcher();
    const std::string path =
        !launcher.empty() && wants_helper(__builtin_frame_address(0)) ? launcher : executable_path();
    const auto needed = static_cast<std::uint32_t>(path.size() + 1);
    if (buffer == nullptr || *size < needed) {
        *size = needed;
        return -1;
    }
    std::memcpy(buffer, path.c_str(), needed);
    return 0;
}

template <typename T>
T load(std::uintptr_t at) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof value);
    return value;
}

// The FDE that .eh_frame_hdr's search table gives for pc, or 0. Takes only the
// encodings GNU ld writes: pcrel sdata4 pointer, udata4 count, datarel sdata4 table.
std::uintptr_t find_host_fde(std::uintptr_t hdr, std::uintptr_t pc) {
    if (load<std::uint32_t>(hdr) != 0x3b031b01u) return 0;
    const auto count = load<std::uint32_t>(hdr + 8);
    const std::uintptr_t table = hdr + 12;
    const auto entry = [&](std::size_t i, int field) {
        return hdr +
               static_cast<std::uintptr_t>(load<std::int32_t>(table + i * 8 + static_cast<std::uintptr_t>(field)));
    };
    std::size_t low = 0, high = count;
    while (low < high) {
        const std::size_t mid = (low + high) / 2;
        if (entry(mid, 0) <= pc) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low == 0 ? 0 : entry(low - 1, 4);
}

// A personality here would be libstdc++'s, which can't read libunwind's context.
bool has_personality(std::uintptr_t fde) {
    if (load<std::uint32_t>(fde) == 0xffffffffu) return true;  // 64-bit DWARF: not parsed, so refused
    const std::uintptr_t cie = fde + 4 - load<std::uint32_t>(fde + 4);
    return std::strchr(reinterpret_cast<const char*>(cie + 9), 'P') != nullptr;
}

// Host code's .eh_frame, so an exception can cross a host function that calls
// back into Mach-O code, such as qsort.
bool host_unwind_sections(std::uintptr_t pc, abi::dyld_unwind_sections* info) {
    dl_find_object object{};
    if (_dl_find_object(reinterpret_cast<void*>(pc), &object) != 0 || object.dlfo_eh_frame == nullptr) return false;
    const auto hdr = reinterpret_cast<std::uintptr_t>(object.dlfo_eh_frame);
    const std::uintptr_t fde = find_host_fde(hdr, pc);
    if (fde == 0 || has_personality(fde)) return false;
    // libunwind scans from the start and stops at .eh_frame's zero terminator.
    const std::uintptr_t eh_frame = hdr + 4 + static_cast<std::uintptr_t>(load<std::int32_t>(hdr + 4));
    const auto end = reinterpret_cast<std::uintptr_t>(object.dlfo_map_end);
    info->mh = object.dlfo_map_start;
    info->dwarf_section = reinterpret_cast<void*>(eh_frame);
    info->dwarf_section_length = end - eh_frame;
    info->compact_unwind_section = nullptr;
    info->compact_unwind_section_length = 0;
    return true;
}

// libunwind's lookup of the tables covering a return address.
bool darwin_dyld_find_unwind_sections(void* address, abi::dyld_unwind_sections* info) {
    if (info == nullptr) return false;
    const auto found = find_unwind_sections(reinterpret_cast<std::uintptr_t>(address));
    if (!found) return host_unwind_sections(reinterpret_cast<std::uintptr_t>(address), info);
    info->mh = reinterpret_cast<void*>(found->header_address);
    info->dwarf_section = reinterpret_cast<void*>(found->eh_frame);
    info->dwarf_section_length = found->eh_frame_size;
    info->compact_unwind_section = reinterpret_cast<void*>(found->unwind_info);
    info->compact_unwind_section_length = found->unwind_info_size;
    return true;
}

// Images are never unloaded, so these callbacks never run.
void darwin_dyld_register_func_for_remove_image(void (*)(const void*, std::intptr_t)) {}

}

void set_helper_launcher(const std::filesystem::path& launcher) { helper_launcher() = launcher.string(); }

std::string executable_path() {
    if (const Images* current = images(); current != nullptr && !current->paths.empty()) return current->paths.front();
    char path[4096];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof path);
    return length > 0 ? std::string(path, static_cast<std::size_t>(length)) : std::string();
}

void set_loaded_images(std::span<const loader::ImageInfo> list) {
    auto* next = new Images;
    for (const loader::ImageInfo& image : list) {
        next->paths.push_back(image.path);
        next->headers.push_back(image.header_address);
        next->slides.push_back(static_cast<std::intptr_t>(image.slide));
    }
    g_images.store(next, std::memory_order_release);

    auto* entries = new std::vector<ImageEntry>;  // never freed, as Images
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].header_address == 0) continue;
        entries->push_back({reinterpret_cast<const void*>(list[i].header_address), next->paths[i].c_str(), 0});
    }
    g_all_image_infos.entries = entries->data();
    std::atomic_ref(g_all_image_infos.count)
        .store(static_cast<std::uint32_t>(entries->size()), std::memory_order_release);
}

std::optional<DyldInfo> dyld_info(pid_t pid) {
    const auto own = reinterpret_cast<std::uintptr_t>(&g_all_image_infos);
    if (pid == getpid()) return DyldInfo{own, sizeof g_all_image_infos};
    const std::string proc = "/proc/" + std::to_string(pid);
    struct stat program{}, self{};
    if (stat((proc + "/exe").c_str(), &program) != 0 || stat("/proc/self/exe", &self) != 0) return std::nullopt;
    if (program.st_dev != self.st_dev || program.st_ino != self.st_ino) return std::nullopt;
    // Matched by inode alone: on btrfs, maps shows another device number than stat.
    std::ifstream maps(proc + "/maps");
    for (std::string line; std::getline(maps, line);) {
        unsigned long long start = 0, offset = 0, inode = 0;
        if (std::sscanf(line.c_str(), "%llx-%*x %*s %llx %*s %llu", &start, &offset, &inode) != 3) continue;
        if (offset != 0 || inode != program.st_ino) continue;
        return DyldInfo{start + (own - reinterpret_cast<std::uintptr_t>(&__ehdr_start)), sizeof g_all_image_infos};
    }
    return std::nullopt;
}

void register_dyld(loader::HostLibrary& library) {
    define(library, "__dyld_image_count", &darwin_dyld_image_count);
    define(library, "__dyld_get_image_name", &darwin_dyld_get_image_name);
    define(library, "__dyld_get_image_header", &darwin_dyld_get_image_header);
    define(library, "__dyld_get_image_vmaddr_slide", &darwin_dyld_get_image_vmaddr_slide);
    define(library, "__NSGetExecutablePath", &darwin_NSGetExecutablePath);
    define(library, "__dyld_find_unwind_sections", &darwin_dyld_find_unwind_sections);
    define(library, "__dyld_register_func_for_remove_image", &darwin_dyld_register_func_for_remove_image);
}

}
