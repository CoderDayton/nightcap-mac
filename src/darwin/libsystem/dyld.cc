// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// What libSystem answers for dyld: the loaded images, main executable first.

#include <dlfcn.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "generated/abi.h"
#include "images.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

struct Images {
    std::vector<std::string> paths;
    std::vector<std::uintptr_t> headers;
};

// Never freed: callers keep the name pointers _dyld_get_image_name returns.
std::atomic<const Images*> g_images{nullptr};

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
int darwin_NSGetExecutablePath(char* buffer, std::uint32_t* size) {
    if (size == nullptr) return -1;
    const std::string path = executable_path();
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
    }
    g_images.store(next, std::memory_order_release);
}

void register_dyld(loader::HostLibrary& library) {
    define(library, "__dyld_image_count", &darwin_dyld_image_count);
    define(library, "__dyld_get_image_name", &darwin_dyld_get_image_name);
    define(library, "__dyld_get_image_header", &darwin_dyld_get_image_header);
    define(library, "__NSGetExecutablePath", &darwin_NSGetExecutablePath);
    define(library, "__dyld_find_unwind_sections", &darwin_dyld_find_unwind_sections);
    define(library, "__dyld_register_func_for_remove_image", &darwin_dyld_register_func_for_remove_image);
}

}
