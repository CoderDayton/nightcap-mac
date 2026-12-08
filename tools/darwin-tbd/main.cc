// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// nightcap-darwin-tbd [libobjc|foundation|corefoundation|appkit|carbon|coreservices|coregraphics|iokit]: prints a TBD v4
// stub of Nightcap's libSystem or one of its frameworks, so Mach-O code built
// without an Apple SDK links against exactly what Nightcap provides.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/media.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"

// Making the libraries creates Foundation's constant strings, which live for the
// whole process; in a sanitizer build LeakSanitizer would fail the build step.
extern "C" const char* __lsan_default_options() { return "detect_leaks=0"; }

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "libsystem";
    const bool system = which == "libsystem";
    const nightcap::loader::HostLibrary library = which == "libobjc"          ? nightcap::darwin::make_libobjc()
                                                  : which == "foundation"     ? nightcap::darwin::make_foundation()
                                                  : which == "corefoundation" ? nightcap::darwin::make_corefoundation()
                                                  : which == "appkit"         ? nightcap::darwin::make_appkit()
                                                  : which == "quartzcore"     ? nightcap::darwin::make_quartzcore()
                                                  : which == "carbon"         ? nightcap::darwin::make_carbon()
                                                  : which == "coreservices"   ? nightcap::darwin::make_coreservices()
                                                  : which == "coregraphics"   ? nightcap::darwin::make_coregraphics()
                                                  : which == "iokit"          ? nightcap::darwin::make_iokit()
                                                  : which == "gamecontroller" ? nightcap::darwin::make_gamecontroller()
                                                  : which == "corehaptics"    ? nightcap::darwin::make_corehaptics()
                                                  : which == "security"       ? nightcap::darwin::make_security()
                                                  : which == "coretext"       ? nightcap::darwin::make_coretext()
                                                  : which == "coreaudio"      ? nightcap::darwin::make_coreaudio()
                                                  : which == "audiotoolbox"   ? nightcap::darwin::make_audiotoolbox()
                                                  : which == "corevideo"      ? nightcap::darwin::make_corevideo()
                                                  : which == "coremedia"      ? nightcap::darwin::make_coremedia()
                                                  : which == "videotoolbox"   ? nightcap::darwin::make_videotoolbox()
                                                  : which == "iosurface"      ? nightcap::darwin::make_iosurface()
                                                  : which == "forcefeedback"  ? nightcap::darwin::make_forcefeedback()
                                                  : which == "metal"          ? nightcap::darwin::make_metal()
                                                  : which == "contacts"       ? nightcap::darwin::make_contacts()
                                                  : which == "coreml"         ? nightcap::darwin::make_coreml()
                                                  : which == "usernotifications"
                                                      ? nightcap::darwin::make_usernotifications()
                                                  : which == "webkit" ? nightcap::darwin::make_webkit()
                                                                      : nightcap::darwin::make_libsystem();
    std::printf("--- !tapi-tbd\n");
    std::printf("tbd-version: 4\n");
    std::printf("targets: [ x86_64-macos ]\n");
    std::printf("install-name: '%s'\n", library.install_name().c_str());
    std::printf("current-version: %s\n", system ? "1311" : "228");
    std::printf("exports:\n");
    std::printf("  - targets: [ x86_64-macos ]\n");
    std::printf("    symbols: [");
    const char* separator = " ";
    std::vector<std::string> classes;
    for (const auto& [name, address] : library.symbols()) {
        if (name.starts_with("_OBJC_CLASS_$_")) {
            classes.push_back(name.substr(std::strlen("_OBJC_CLASS_$_")));
            continue;
        }
        if (name.starts_with("_OBJC_METACLASS_$_")) continue;
        std::printf("%s'%s'", separator, name.c_str());
        separator = ", ";
    }
    if (system) {
        // The loader answers these libSystem binds itself.
        for (const char* name : {"__tlv_bootstrap", "dyld_stub_binder"}) std::printf(", '%s'", name);
    }
    std::printf(" ]\n");
    if (!classes.empty()) {
        std::printf("    objc-classes: [");
        separator = " ";
        for (const std::string& name : classes) {
            std::printf("%s%s", separator, name.c_str());
            separator = ", ";
        }
        std::printf(" ]\n");
    }
    std::printf("...\n");
    return 0;
}
