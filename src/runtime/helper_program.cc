// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/helper_program.h"

#include <sys/stat.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "nightcap/instance/spawn.h"

#ifndef NIGHTCAP_INSTALL_LIBDIR
#define NIGHTCAP_INSTALL_LIBDIR "lib"
#endif

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

bool executable_file(const fs::path& path, bool follow_links) {
    struct stat info{};
    const int result = follow_links ? ::stat(path.c_str(), &info) : ::lstat(path.c_str(), &info);
    return result == 0 && S_ISREG(info.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

std::optional<fs::path> self_executable() {
    std::error_code error;
    fs::path exe = fs::read_symlink("/proc/self/exe", error);
    if (error || exe.empty()) return std::nullopt;
    return exe;
}

}

fs::path FindHelperProgram(const Environment& environment, std::string_view override_variable, std::string_view name) {
    if (const std::optional<std::string> chosen = environment.Get(override_variable)) {
        const fs::path path(*chosen);
        return path.is_absolute() && executable_file(path, false) ? path : fs::path();
    }
    if (const std::optional<std::string> root = environment.Get("NIGHTCAP_PROJECT_ROOT");
        root && fs::path(*root).is_absolute()) {
        const fs::path candidate = fs::path(*root) / "bin" / name;
        if (executable_file(candidate, true)) return candidate;
    }
    const std::optional<fs::path> exe = self_executable();
    if (!exe) return {};
    const fs::path prefix = exe->parent_path().parent_path();
    for (const fs::path& candidate :
         {exe->parent_path() / name, prefix / NIGHTCAP_INSTALL_LIBDIR / "nightcap" / name,
          prefix / "libexec" / "nightcap" / name}) {
        if (executable_file(candidate, true)) return candidate;
    }
    return {};
}

fs::path FindGameProgram(const Environment& environment) {
    constexpr std::string_view kName = "nightcap";
    if (fs::path found = FindHelperProgram(environment, "NIGHTCAP_GAME_PROGRAM", kName); !found.empty()) return found;
    if (environment.Get("NIGHTCAP_GAME_PROGRAM")) return {};
    // Helpers live in <prefix>/<libdir>/nightcap, the game in <prefix>/bin.
    const std::optional<fs::path> exe = self_executable();
    if (!exe) return {};
    fs::path folder = exe->parent_path();
    for (int depth = 0; depth < 4 && folder.has_relative_path(); ++depth, folder = folder.parent_path()) {
        const fs::path candidate = folder / "bin" / kName;
        if (executable_file(candidate, true)) return candidate;
    }
    return {};
}

fs::path InstalledSystemRoot() {
    const std::optional<fs::path> exe = self_executable();
    if (!exe) return {};
    const fs::path prefix = exe->parent_path().parent_path();
    for (const fs::path& root :
         {prefix / NIGHTCAP_INSTALL_LIBDIR / "nightcap" / "darwin-root", exe->parent_path() / "darwin-root"}) {
        std::error_code error;
        if (fs::is_regular_file(root / "usr/lib/libc++.1.dylib", error)) return root;
    }
    return {};
}

Result<void> ExecLauncher(const Environment& environment, LauncherPage page) {
    const fs::path program = FindHelperProgram(environment, "NIGHTCAP_LAUNCHER_HELPER", "nightcap_launcher");
    if (program.empty()) return fail("the launcher program (nightcap_launcher) is not installed");
    std::vector<std::string> arguments{program.string()};
    if (page == LauncherPage::kSettings) arguments.insert(arguments.end(), {"--page", "settings"});
    return instance::replace_process({program, std::move(arguments), {}, {}});
}

namespace {
constexpr std::size_t kPendingJoinLimit = 64 * 1024;
}

std::string EncodePendingJoin(const std::vector<std::string>& arguments) {
    std::string text;
    for (const std::string& argument : arguments) {
        if (argument.empty() || argument.find('\n') != std::string::npos) return {};
        if (!text.empty()) text += '\n';
        text += argument;
    }
    return text.size() <= kPendingJoinLimit ? text : std::string();
}

std::vector<std::string> DecodePendingJoin(std::string_view text) {
    std::vector<std::string> arguments;
    if (text.empty() || text.size() > kPendingJoinLimit) return arguments;
    for (std::size_t start = 0;;) {
        const std::size_t end = text.find('\n', start);
        const std::string_view argument = text.substr(start, end == std::string_view::npos ? end : end - start);
        if (argument.empty()) return {};
        arguments.emplace_back(argument);
        if (end == std::string_view::npos) return arguments;
        start = end + 1;
    }
}

}
