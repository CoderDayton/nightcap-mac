// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_COMMAND_LINE_H_
#define NIGHTCAP_RUNTIME_COMMAND_LINE_H_

#include <string>
#include <string_view>

namespace nightcap::runtime {

enum class CommandMode { kRun, kHelp, kVersion, kSettings };

enum class WindowMode { kUnspecified, kHeadless, kWindowed };

struct CommandLineOptions {
  CommandMode mode = CommandMode::kRun;
  WindowMode window_mode = WindowMode::kUnspecified;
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

CommandLineParseResult ParseCommandLine(int argc, const char* const argv[]);
void ScrubCommandLineLaunchArguments(const CommandLineOptions& options, int argc, char* argv[]);
bool ApplyCommandLineEnvironment(const CommandLineOptions& options, std::string* error);
std::string CommandLineUsage();

}

#endif
