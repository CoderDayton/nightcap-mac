// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/trust.h"

#include <cstdio>
#include <string>

#include "nightcap/config/load.h"
#include "nightcap/desktop/dialog.h"
#include "nightcap/network/ca_bundle.h"

namespace nightcap::run {
namespace {

std::filesystem::path client_bundle(const nightcap::runtime::Paths& paths) {
    return paths.cache_root() / "ca-bundle/cacert.pem";
}

}

std::optional<std::filesystem::path> roblox_ca_bundle(const nightcap::config::Settings& settings,
                                                      const nightcap::runtime::Paths& paths) {
    if (settings.network.ca_bundle) return client_bundle(paths);
    return std::nullopt;
}

nightcap::network::HttpOptions http_options(const nightcap::config::Settings& settings,
                                            const nightcap::runtime::Paths& paths) {
    nightcap::network::HttpOptions options;
    options.proxy = nightcap::config::EffectiveProxy(settings);
    options.ca_bundle = roblox_ca_bundle(settings, paths);
    return options;
}

bool prepare_trust(const nightcap::runtime::Environment& environment, const nightcap::runtime::Paths& paths,
                   nightcap::config::Settings& settings) {
    const std::filesystem::path system = nightcap::network::system_ca_bundle(environment);
    // Roblox reads only the bundle in its app; a bad file there fails every request.
    if (settings.network.ca_bundle) {
        const auto trust =
            nightcap::network::build_client_bundle(*settings.network.ca_bundle, system, client_bundle(paths));
        if (!trust) {
            const std::string error = trust.error().message + "; fix or clear Network > Certificates in Settings";
            std::fprintf(stderr, "nightcap: %s\n", error.c_str());
            (void)nightcap::desktop::ShowFailureDialog(environment, error);
            return false;
        }
        if (system.empty()) {
            std::fprintf(stderr, "[network] no system CA bundle found; Roblox trusts only %s\n",
                         settings.network.ca_bundle->c_str());
        } else {
            std::fprintf(stderr, "[network] Roblox trusts %s and %d more from %s\n", system.c_str(), *trust,
                         settings.network.ca_bundle->c_str());
        }
    }
    return true;
}

}
