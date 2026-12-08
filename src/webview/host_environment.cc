// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "host_environment.h"

#include "nightcap/runtime/env.h"

namespace nightcap::webview {
namespace {

std::optional<std::string_view> get(const EnvironmentMap& environment, std::string_view name) {
    const auto found = environment.find(name);
    if (found == environment.end()) return std::nullopt;
    return std::string_view(found->second);
}

bool has_item(std::string_view list, std::string_view item) {
    for (;;) {
        const std::size_t comma = list.find(',');
        if (list.substr(0, comma) == item) return true;
        if (comma == std::string_view::npos) return false;
        list.remove_prefix(comma + 1);
    }
}

}

bool is_freebsd_kernel(std::string_view kernel) {
    return kernel.find("FreeBSD") != std::string_view::npos || kernel.find("freebsd.org") != std::string_view::npos;
}

HostEnvironment decide_host_environment(std::optional<std::string_view> kernel, const EnvironmentMap& environment) {
    HostEnvironment out;
    if (kernel && is_freebsd_kernel(*kernel) && !get(environment, "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS")) {
        out.sandbox_disabled = true;
        out.changes.emplace_back("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS", "1");
    }
    out.software_compositing =
        get(environment, "WEBKIT_DISABLE_COMPOSITING_MODE") != std::optional<std::string_view>("0");
    if (out.software_compositing) {
        if (!get(environment, "GSK_RENDERER")) out.changes.emplace_back("GSK_RENDERER", "cairo");
        const auto disable = get(environment, "GDK_DISABLE");
        if (!disable || disable->empty()) {
            out.changes.emplace_back("GDK_DISABLE", "gl");
        } else if (!has_item(*disable, "gl")) {
            out.changes.emplace_back("GDK_DISABLE", std::string(*disable) + ",gl");
        }
    }
    const auto flatpak = get(environment, "FLATPAK_ID");
    out.app_id = flatpak && !flatpak->empty() ? std::string(*flatpak) : std::string(kDefaultAppId);
    const auto trace = get(environment, "NIGHTCAP_WEBVIEW_TRACE");
    out.trace = runtime::enabled(trace) || runtime::enabled(get(environment, "NIGHTCAP_TRACE_ALL"));
    out.trace_bodies = trace == std::optional<std::string_view>("bodies");
    return out;
}

}
