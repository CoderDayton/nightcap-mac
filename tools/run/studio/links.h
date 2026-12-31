// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

namespace nightcap::run {

// The program that opens another place in a window of its own.
void set_studio_executable(std::string executable);

// Place files to open here; a published place opens in another Studio instead.
std::vector<std::string> take_studio_places();
std::vector<std::string> take_studio_sign_ins();

// A browser for Studio's links that notes the sign-ins it sends there. Only in a build with desktop support.
bool open_for_studio(const std::string& url);
void say_sign_in_ended();

}
