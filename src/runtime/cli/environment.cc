// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <system_error>

#include "nightcap/runtime/cli/options.h"

namespace nightcap::runtime {
namespace {

bool Export(const char* name, const char* value, std::string* error) {
    if (::setenv(name, value, 1) == 0) return true;
    if (error != nullptr) *error = std::string("could not apply command-line option: ") + name;
    return false;
}

}

bool ApplyCommandLineEnvironment(const CommandLineOptions& options, std::string* error) {
    if (!options.graphics_backend.empty() &&
        !Export("NIGHTCAP_METAL", options.graphics_backend == "metal" ? "1" : "0", error)) {
        return false;
    }
    if (!options.profile_path.empty()) {
        std::error_code unresolved;
        const std::filesystem::path trace = std::filesystem::absolute(options.profile_path, unresolved);
        if (unresolved) {
            if (error != nullptr) *error = "could not resolve the --profile path";
            return false;
        }
        if (!Export("NIGHTCAP_PROFILE_TRACE", trace.c_str(), error)) return false;
    } else if (options.child) {
        // It would overwrite the trace of the session that started it.
        ::unsetenv("NIGHTCAP_PROFILE_TRACE");
    }
    if (options.vr != VrChoice::kUnspecified &&
        !Export("NIGHTCAP_VR", options.vr == VrChoice::kOn ? "on" : "off", error)) {
        return false;
    }
    switch (options.window_mode) {
    case WindowMode::kHeadless: return Export("NIGHTCAP_HEADLESS", "1", error);
    case WindowMode::kWindowed: return Export("NIGHTCAP_HEADLESS", "0", error);
    case WindowMode::kUnspecified: break;
    }
    return true;
}

}
