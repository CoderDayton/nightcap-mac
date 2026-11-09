// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string>

namespace nightcap::darwin {

// The main executable: the Mach-O file once set_loaded_images has run, the
// host program before that.
std::string executable_path();

}
