// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TOOLS_RUN_STUDIO_MCP_H_
#define NIGHTCAP_TOOLS_RUN_STUDIO_MCP_H_

#include <filesystem>
#include <span>

namespace nightcap::run {

// Runs StudioMCP, the program beside Studio that an AI tool starts and talks to over stdin and stdout. Nothing else may
// write to stdout. Returns its exit status.
int RunStudioMcp(const std::filesystem::path& studio, const std::filesystem::path& system_root,
                 std::span<char* const> arguments);

}  // namespace nightcap::run

#endif
