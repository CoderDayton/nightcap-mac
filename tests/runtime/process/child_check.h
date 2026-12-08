// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#define NIGHTCAP_EXPECT_IN_CHILD(check) EXPECT_EXIT(std::_Exit(check()), ::testing::ExitedWithCode(0), "")

namespace nightcap::runtime {

inline bool AnyLineHas(const std::vector<std::string>& lines, std::string_view text) {
    return std::ranges::any_of(lines, [text](const std::string& line) { return line.contains(text); });
}

}
