// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Inside the AppImage, programs run under its bundled linker, which never reads the host's ld.so.cache.
// A host Vulkan driver whose libraries sit outside the standard folders (Gentoo's RADV needs
// /usr/lib/llvm/<N>/lib64/libLLVM.so) then fails to load. These find those libraries the way the host's
// linker would and load them first, so the Vulkan loader's own dlopen finds them by name.
namespace nightcap::graphics {

std::vector<std::filesystem::path> HostLibraryDirectories(const std::filesystem::path& ld_so_conf);

std::vector<std::filesystem::path> VulkanDriverManifests();

std::string VulkanDriverLibrary(const std::filesystem::path& manifest);

struct DriverCheck {
    enum class Outcome { kLoads, kFails, kUnknown };
    Outcome outcome = Outcome::kUnknown;
    std::vector<std::string> preloads;  // Host libraries to load first, dependencies before what needs them.
    std::string error;
};

// Loads `library` in a short-lived child. A library this process's linker can't find is looked up by
// name in `directories`. kUnknown when the child crashed or ran past its deadline.
DriverCheck CheckVulkanDriver(const std::string& library, const std::vector<std::filesystem::path>& directories);

int PreloadVulkanDriverDependencies(const std::vector<std::filesystem::path>& manifests,
                                    const std::vector<std::filesystem::path>& directories);

// Once per process, and only inside the AppImage (SHARUN_DIR set): preloads what the loader's drivers need,
// searching /etc/ld.so.conf. Call it while the process has one thread; the check forks.
void PrepareHostVulkanDrivers();

}  // namespace nightcap::graphics
