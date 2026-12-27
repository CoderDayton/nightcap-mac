// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TOOLS_RUN_STUDIO_MCP_H_
#define NIGHTCAP_TOOLS_RUN_STUDIO_MCP_H_

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::run {

// Runs StudioMCP, the program beside Studio that an AI tool starts and talks to over stdin and stdout. Nothing else may
// write to stdout. Returns its exit status.
int RunStudioMcp(const std::filesystem::path& studio, const std::filesystem::path& system_root,
                 std::span<char* const> arguments);

// Writes `file`, a script an AI tool can run that starts `nightcap` with --studio-mcp. It also holds its own path, which
// a sandboxed Studio sees under another name.
Result<void> WriteStudioMcpLauncher(const std::filesystem::path& file, const std::vector<std::string>& nightcap);
std::optional<std::filesystem::path> StudioMcpLauncherPath(const std::filesystem::path& file);

}  // namespace nightcap::run

#endif
