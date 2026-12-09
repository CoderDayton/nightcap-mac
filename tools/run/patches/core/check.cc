// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Not a patch: checks that every patch still finds its code in a new Roblox build, without
// changing anything, so a client update that breaks one shows up before players hit it.

#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {

std::vector<std::string_view> missing_client_patterns(std::uintptr_t header_address) {
    const std::span<unsigned char> text = text_section(header_address);
    const std::span<unsigned char> strings = text_section(header_address, "__cstring");
    const unsigned char* vr_app_name = unique_string(strings, "IsVRAppBuild");
    // Named as each patch's log line names it.
    const std::pair<std::string_view, bool> checks[] = {
        {"inert crash reporter", locate_crash_init(text) != nullptr},
        {"desktop title bar", locate_title_bar(text, strings) != nullptr},
        {"back button", locate_back_button(text, strings).has_value()},
        {"quic ping", locate_rtt_update(text) != nullptr},
        {"render scale", locate_render_scale(text) != nullptr},
        {"custom sky", locate_sky_load(text, strings) != nullptr},
        {"overlaid legacy textures", locate_legacy_content_table(text, strings).has_value()},
        {"client settings",
         locate_client_settings(text, strings, image_section(header_address, "__DATA", "__const")).has_value()},
        {"VR", locate_vr(text).has_value()},
        {"VR app build", vr_app_name != nullptr && locate_vr_app_build(text, vr_app_name) != nullptr},
    };
    std::vector<std::string_view> missing;
    for (const auto& [name, found] : checks) {
        if (!found) missing.push_back(name);
    }
    return missing;
}

void report_client_patterns(std::uintptr_t header_address) {
    const std::vector<std::string_view> missing = missing_client_patterns(header_address);
    if (missing.empty()) {
        std::fputs("[nightcap] every client pattern found\n", stderr);
        return;
    }
    std::string names;
    for (const std::string_view name : missing) {
        if (!names.empty()) names += ", ";
        names += name;
    }
    std::fprintf(stderr, "[nightcap] client patterns missing: %s\n", names.c_str());
}

}
