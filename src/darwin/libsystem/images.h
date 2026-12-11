// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/loader/linker.h"

namespace nightcap::darwin {

// The main executable: the Mach-O file once set_loaded_images has run, the
// host program before that.
std::string executable_path();

// What set_linker's Linker knows about an address; nothing before it is set.
std::optional<loader::AddressInfo> describe_address(std::uintptr_t address);
std::optional<loader::UnwindSections> find_unwind_sections(std::uintptr_t address);

// Where dyld's image list (dyld_all_image_infos) is in pid, which must run this
// same program, and its size.
struct DyldInfo {
    std::uintptr_t address;
    std::uint64_t size;
};
std::optional<DyldInfo> dyld_info(pid_t pid);

// An exported symbol of the loaded images; sets *known false until set_linker has run.
std::optional<std::uintptr_t> find_loaded_symbol(std::string_view name, bool* known);

}
