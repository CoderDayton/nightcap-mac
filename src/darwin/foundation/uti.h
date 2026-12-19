// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace nightcap::darwin {

// Unknown extensions give a dynamic type ("dyn.<ext>") that conforms to nothing.
std::string uti_for_extension(std::string extension);
bool uti_conforms(const std::string& type, const std::string& parent);
// Empty when the type has no known extension.
std::string uti_preferred_extension(const std::string& type);

}  // namespace nightcap::darwin
