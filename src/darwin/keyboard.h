// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstddef>

namespace nightcap::darwin {

// Leads the layout blob Carbon hands out; UCKeyTranslate accepts only it.
inline constexpr char kKeyboardLayoutMagic[] = "NCUCHR01";
inline constexpr std::size_t kKeyboardLayoutMagicSize = sizeof kKeyboardLayoutMagic - 1;

}  // namespace nightcap::darwin
