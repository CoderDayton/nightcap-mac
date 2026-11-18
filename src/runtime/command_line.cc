// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/command_line.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "nightcap/instance/launch_link.h"

namespace nightcap::runtime {
namespace {

bool ReadOptionValue(int argc, const char* const argv[], int* index, std::string_view option, std::string* value,
                     std::string* error) {
  if (*index + 1 >= argc || argv[*index + 1] == nullptr || argv[*index + 1][0] == '\0' ||
      std::strncmp(argv[*index + 1], "--", 2) == 0) {
    *error = "missing value for " + std::string(option);
    return false;
  }
  *value = argv[++(*index)];
  return true;
}

bool SetEnvironment(const char* name, const char* value, std::string* error) {
  if (setenv(name, value, 1) == 0) return true;
  if (error != nullptr) *error = std::string("could not apply command-line option: ") + name;
  return false;
}

bool TakeLink(const char* argument, int index, CommandLineParseResult* result) {
  if (!result->options.link.empty()) {
    result->error = "only one Roblox link can be opened at a time";
    return false;
  }
  if (!instance::is_roblox_launch_link(argument)) {
    result->error = "not a roblox-player: or roblox: link";
    return false;
  }
  result->options.link = argument;
  result->options.link_index = index;
  return true;
}

}

CommandLineParseResult ParseCommandLine(int argc, const char* const argv[]) {
  CommandLineParseResult result;
  CommandLineOptions& options = result.options;
  int index = 1;
  for (; index < argc; ++index) {
    if (argv == nullptr || argv[index] == nullptr) {
      result.error = "invalid null command-line argument";
      return result;
    }
    const std::string_view argument = argv[index];
    if (argument.substr(0, 2) != "--" && argument != "-h") break;
    if (argument == "--help" || argument == "-h") {
      options.mode = CommandMode::kHelp;
      return result;
    }
    if (argument == "--version") {
      options.mode = CommandMode::kVersion;
      return result;
    }
    if (argument == "--settings") {
      options.mode = CommandMode::kSettings;
    } else if (argument == "--headless" || argument == "--windowed") {
      const WindowMode mode = argument == "--headless" ? WindowMode::kHeadless : WindowMode::kWindowed;
      if (options.window_mode != WindowMode::kUnspecified && options.window_mode != mode) {
        result.error = "--headless and --windowed cannot be combined";
        return result;
      }
      options.window_mode = mode;
    } else if (argument == "--graphics") {
      if (!ReadOptionValue(argc, argv, &index, argument, &options.graphics_backend, &result.error)) return result;
      if (options.graphics_backend != "metal" && options.graphics_backend != "opengl") {
        result.error = "--graphics takes metal or opengl";
        return result;
      }
    } else if (argument == "--continue") {
      options.continue_unbound = true;
    } else if (argument == "--child") {
      options.child = true;
    } else if (argument == "--profile") {
      if (!ReadOptionValue(argc, argv, &index, argument, &options.profile_path, &result.error)) return result;
    } else if (argument == "--system-root") {
      if (!ReadOptionValue(argc, argv, &index, argument, &options.system_root, &result.error)) return result;
    } else if (argument == "--launch-uri") {
      std::string value;
      if (!ReadOptionValue(argc, argv, &index, argument, &value, &result.error)) return result;
      if (!TakeLink(value.c_str(), index, &result)) return result;
    } else {
      result.error = "unknown option: " + std::string(argument);
      return result;
    }
  }
  if (index < argc && instance::is_roblox_launch_link(argv[index])) {
    if (!TakeLink(argv[index], index, &result)) return result;
    ++index;
  }
  if (index < argc) {
    if (!options.link.empty()) {
      result.error = "a Roblox link opens in the installed client, not with an executable";
      return result;
    }
    options.executable_index = index;
  }
  if (options.mode == CommandMode::kSettings && argc != 2) {
    result.error = "--settings must be used on its own";
  } else if (options.child && (options.executable_index < 0 || !options.link.empty())) {
    result.error = "--child needs an executable";
  }
  return result;
}

void ScrubCommandLineLaunchArguments(const CommandLineOptions& options, int argc, char* argv[]) {
  if (argv == nullptr || options.link_index <= 0 || options.link_index >= argc) return;
  char* argument = argv[options.link_index];
  if (argument == nullptr) return;
  volatile char* bytes = argument;
  for (std::size_t at = 0, size = std::strlen(argument); at < size; ++at) bytes[at] = '\0';
}

bool ApplyCommandLineEnvironment(const CommandLineOptions& options, std::string* error) {
  if (!options.graphics_backend.empty() &&
      !SetEnvironment("NIGHTCAP_METAL", options.graphics_backend == "metal" ? "1" : "0", error)) {
    return false;
  }
  if (!options.profile_path.empty()) {
    std::error_code failed;
    const std::filesystem::path trace = std::filesystem::absolute(options.profile_path, failed);
    if (failed) {
      if (error != nullptr) *error = "could not resolve the --profile path";
      return false;
    }
    if (!SetEnvironment("NIGHTCAP_PROFILE_TRACE", trace.c_str(), error)) return false;
  }
  if (options.window_mode == WindowMode::kHeadless) return SetEnvironment("NIGHTCAP_HEADLESS", "1", error);
  if (options.window_mode == WindowMode::kWindowed) return SetEnvironment("NIGHTCAP_HEADLESS", "0", error);
  return true;
}

std::string CommandLineUsage() {
  return "usage: nightcap [options] [<roblox-player: or roblox: link>]\n"
         "       nightcap [options] <executable> [args...]\n"
         "       nightcap --settings\n"
         "  With no executable, updates and runs the installed Roblox client. A link opens\n"
         "  in it, or in the Nightcap already running.\n\n"
         "options:\n"
         "  --headless             run without a window\n"
         "  --windowed             open a window even if config.yaml says headless\n"
         "  --graphics <backend>   metal (default) or opengl\n"
         "  --launch-uri <link>    open a roblox-player: or roblox: link\n"
         "  --profile <file>       write a frame timing trace for ui.perfetto.dev\n"
         "  --continue             let calls to unbound imports return 0\n"
         "  --system-root <dir>    the Darwin system root the client loads from\n"
         "  --child                run a program the client spawned, under the session that started it\n"
         "  --settings             open Nightcap Settings\n"
         "  --version              print the version\n"
         "  --help, -h             print this help\n";
}

}
