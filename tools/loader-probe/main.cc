// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// nightcap-loader-probe: loads a Mach-O executable and its dependencies with
// every unresolved import stubbed, without running any of its code, and
// reports what Nightcap's host libraries still miss.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/media.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/opengl.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/usr_libs.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/loader/linker.h"

namespace {

constexpr std::string_view kUsage =
    "usage: nightcap-loader-probe [--list] [--system-root DIR] [--dlopen DYLIB]... <executable>\n";

}

int main(int argc, char** argv) {
    bool list = false;
    nightcap::loader::LoadOptions options;
    options.unresolved = nightcap::loader::UnresolvedPolicy::kStub;
    const char* executable = nullptr;
    std::vector<const char*> plugins;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--list") {
            list = true;
        } else if (arg == "--system-root" && i + 1 < argc) {
            options.system_root = argv[++i];
        } else if (arg == "--dlopen" && i + 1 < argc) {
            plugins.push_back(argv[++i]);
        } else if (executable == nullptr && !arg.starts_with("--")) {
            executable = argv[i];
        } else {
            std::fputs(kUsage.data(), stderr);
            return 2;
        }
    }
    if (executable == nullptr) {
        std::fputs(kUsage.data(), stderr);
        return 2;
    }

    nightcap::loader::Linker linker(options);
    linker.add_host_library(nightcap::darwin::make_libsystem());
    linker.add_host_library(nightcap::darwin::make_libobjc());
    linker.add_host_library(nightcap::darwin::make_foundation());
    linker.add_host_library(nightcap::darwin::make_avfoundation());
    linker.add_host_library(nightcap::darwin::make_contacts());
    linker.add_host_library(nightcap::darwin::make_coreml());
    linker.add_host_library(nightcap::darwin::make_usernotifications());
    linker.add_host_library(nightcap::darwin::make_webkit());
    linker.add_host_library(nightcap::darwin::make_forcefeedback());
    linker.add_host_library(nightcap::darwin::make_metal());
    linker.add_host_library(nightcap::darwin::make_corehaptics());
    linker.add_host_library(nightcap::darwin::make_gamecontroller());
    linker.add_host_library(nightcap::darwin::make_cfnetwork());
    linker.add_host_library(nightcap::darwin::make_diskarbitration());
    linker.add_host_library(nightcap::darwin::make_gss());
    linker.add_host_library(nightcap::darwin::make_imageio());
    linker.add_host_library(nightcap::darwin::make_libxml2());
    linker.add_host_library(nightcap::darwin::make_corefoundation());
    linker.add_host_library(nightcap::darwin::make_appkit());
    linker.add_host_library(nightcap::darwin::make_quartzcore());
    linker.add_host_library(nightcap::darwin::make_carbon());
    linker.add_host_library(nightcap::darwin::make_applicationservices());
    linker.add_host_library(nightcap::darwin::make_coregraphics());
    linker.add_host_library(nightcap::darwin::make_colorsync());
    linker.add_host_library(nightcap::darwin::make_iokit());
    linker.add_host_library(nightcap::darwin::make_security());
    linker.add_host_library(nightcap::darwin::make_coretext());
    linker.add_host_library(nightcap::darwin::make_coreaudio());
    linker.add_host_library(nightcap::darwin::make_audiotoolbox());
    linker.add_host_library(nightcap::darwin::make_audiounit());
    linker.add_host_library(nightcap::darwin::make_corevideo());
    linker.add_host_library(nightcap::darwin::make_iosurface());
    linker.add_host_library(nightcap::darwin::make_coremedia());
    linker.add_host_library(nightcap::darwin::make_videotoolbox());
    linker.add_host_library(nightcap::darwin::make_opengl());
    linker.add_host_library(nightcap::darwin::make_systemconfiguration());
    linker.add_host_library(nightcap::darwin::make_network());
    linker.add_host_library(nightcap::darwin::make_uniformtypeidentifiers());
    linker.add_host_library(nightcap::darwin::make_coreservices());
    linker.add_host_library(nightcap::darwin::make_libbsm());
    linker.add_host_library(nightcap::darwin::make_libz());
    linker.add_host_library(nightcap::darwin::make_libresolv());
    linker.add_host_library(nightcap::darwin::make_libiconv());
    const auto started = std::chrono::steady_clock::now();
    const nightcap::Result<void> loaded = linker.load_executable(executable);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started);
    if (!loaded) {
        std::fprintf(stderr, "nightcap-loader-probe: %s\n", loaded.error().message.c_str());
        return 1;
    }

    std::printf("loaded in %.1f ms\n", elapsed.count());
    // Runs the plugin's initializers, as dlopen does.
    for (const char* plugin : plugins) {
        const nightcap::Result<std::string> opened = linker.load_library(plugin);
        if (!opened) std::fprintf(stderr, "nightcap-loader-probe: %s: %s\n", plugin, opened.error().message.c_str());
    }
    for (const nightcap::loader::ImageInfo& image : linker.images()) {
        std::printf("image\t0x%llx\t%s\n", static_cast<unsigned long long>(image.header_address), image.path.c_str());
    }

    const nightcap::darwin::ObjcMapReport objc = nightcap::darwin::map_objc_images(linker);
    std::printf("objc\t%zu classes\t%zu realized\t%zu categories\t%zu attached\t%zu protocols\n", objc.classes,
                objc.realized, objc.categories, objc.attached, objc.protocols);
    if (list) {
        for (const std::string& name : objc.unrealized) std::printf("unrealized\t%s\n", name.c_str());
    }

    const auto unbound = linker.unbound_imports();
    std::map<std::string, std::size_t> by_library;
    for (const auto& import : unbound) ++by_library[import.library];
    std::vector<std::pair<std::string, std::size_t>> rows(by_library.begin(), by_library.end());
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    std::printf("unbound\t%zu symbols\t%zu libraries\n", unbound.size(), rows.size());
    for (const auto& [library, count] : rows) std::printf("%zu\t%s\n", count, library.c_str());
    std::printf("weak-null\t%zu symbols\n", linker.weak_null_imports().size());
    if (list) {
        for (const auto& import : linker.weak_null_imports()) {
            std::printf("weak-null-symbol\t%s\t%s\n", import.library.c_str(), import.symbol.c_str());
        }
        for (const auto& import : unbound) {
            std::printf("symbol\t%s\t%s\n", import.library.c_str(), import.symbol.c_str());
        }
    }
    return 0;
}
