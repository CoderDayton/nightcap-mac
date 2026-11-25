// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace nightcap::runtime {

enum class CommandMode { kRun, kHelp, kVersion, kSettings };
enum class WindowMode { kUnspecified, kHeadless, kWindowed };
enum class VrChoice { kUnspecified, kOn, kOff };

struct CommandLineOptions {
  CommandMode mode = CommandMode::kRun;
  WindowMode window_mode = WindowMode::kUnspecified;
  VrChoice vr = VrChoice::kUnspecified;
  std::string graphics_backend;
  std::string system_root;
  std::string profile_path;
  bool continue_unbound = false;
  bool child = false;
  std::string link;
  int link_index = -1;
  int executable_index = -1;
};

struct CommandLineParseResult {
  CommandLineOptions options;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

std::string CommandLineUsage();
CommandLineParseResult ParseCommandLine(int argc, const char* const argv[]);
bool ApplyCommandLineEnvironment(const CommandLineOptions& options, std::string* error);
void ScrubCommandLineLaunchArguments(const CommandLineOptions& options, int argc, char* argv[]);

}
