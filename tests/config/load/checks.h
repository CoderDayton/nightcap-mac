// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/config/load.h"
#include "support/environment.h"

namespace nightcap::config::testing {

using test_support::MapEnvironment;

inline LoadResult Text(std::string_view yaml, const MapEnvironment& environment = MapEnvironment()) {
    return LoadText(environment, yaml);
}

inline bool Clean(const LoadResult& loaded) { return loaded && loaded.ignored.empty(); }

inline std::string Why(const LoadResult& loaded) {
    std::string why = loaded.error;
    for (const IgnoredKey& skipped : loaded.ignored) {
        if (!why.empty()) why += "; ";
        why += skipped.reason;
    }
    return why;
}

inline std::vector<std::string> IgnoredKeys(const LoadResult& loaded) {
    std::vector<std::string> keys(loaded.ignored.size());
    std::ranges::transform(loaded.ignored, keys.begin(), &IgnoredKey::key);
    std::ranges::sort(keys);
    return keys;
}

inline ::testing::AssertionResult Says(std::string_view text, std::string_view part) {
    if (text.contains(part)) return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << '"' << part << "\" is not in \"" << text << '"';
}

}
