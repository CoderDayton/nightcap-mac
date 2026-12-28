// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio_mcp.h"

#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/usr_libs.h"
#include "nightcap/loader/linker.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::run {
namespace {

constexpr std::string_view kLauncherStart = "#!/bin/sh\n# ";

std::string shell_quoted(std::string_view word) {
    std::string quoted = "'";
    for (const char c : word) {
        if (c == '\'')
            quoted += "'\\''";
        else
            quoted += c;
    }
    return quoted + "'";
}

}  // namespace

int RunStudioMcp(const std::filesystem::path& studio, const std::filesystem::path& system_root,
                 std::span<char* const> arguments) {
    const std::filesystem::path program = studio.parent_path() / "StudioMCP";
    loader::LoadOptions options;
    options.unresolved = loader::UnresolvedPolicy::kStub;
    options.unbound_calls_return_zero = true;
    options.system_root = system_root;
    options.unbound_data = [](std::string_view symbol) { return darwin::missing_class_address(symbol); };
    darwin::attach_thread();

    // Never destroyed: its threads still run its code after main returns.
    loader::Linker& linker = *new loader::Linker(options);
    linker.add_host_library(darwin::make_libsystem());
    linker.add_host_library(darwin::make_libobjc());
    linker.add_host_library(darwin::make_foundation());
    linker.add_host_library(darwin::make_corefoundation());
    linker.add_host_library(darwin::make_security());
    linker.add_host_library(darwin::make_systemconfiguration());
    linker.add_host_library(darwin::make_libiconv());
    darwin::attach_objc(linker);
    if (const Result<void> loaded = linker.load_executable(program); !loaded) {
        std::fprintf(stderr, "nightcap: %s\n", loaded.error().message.c_str());
        return 1;
    }
    darwin::set_loaded_images(linker.images());
    darwin::set_linker(&linker);

    std::string name = program.string();
    std::vector<char*> args{name.data()};
    args.insert(args.end(), arguments.begin(), arguments.end());
    args.push_back(nullptr);
    const int count = static_cast<int>(args.size()) - 1;
    darwin::set_program_arguments(count, args.data());
    if (const Result<void> ready = linker.run_initializers(count, args.data(), environ); !ready) {
        std::fprintf(stderr, "nightcap: %s\n", ready.error().message.c_str());
        return 1;
    }
    const auto entry = linker.entry_address();
    if (!entry) {
        std::fprintf(stderr, "nightcap: %s has no entry point\n", name.c_str());
        return 1;
    }
    std::string path = "executable_path=" + name;
    char* apple[] = {path.data(), nullptr};
    using Main = int (*)(int, char**, char**, char**);
    return reinterpret_cast<Main>(*entry)(count, args.data(), environ, apple);
}

Result<void> WriteStudioMcpLauncher(const std::filesystem::path& file, const std::vector<std::string>& nightcap) {
    if (file.string().find('\n') != std::string::npos) return fail("its path holds a line break");
    std::string text = std::string(kLauncherStart) + file.string() + "\nexec";
    for (const std::string& word : nightcap) text += " " + shell_quoted(word);
    text += " --studio-mcp \"$@\"\n";
    const runtime::TextRead current = runtime::ReadTextFile(file, true, 64 * 1024);
    if (current && current.text == text && ::access(file.c_str(), X_OK) == 0) return {};
    NIGHTCAP_TRY_VOID(runtime::EnsurePrivateDirectory(file.parent_path(), runtime::ExistingDirectory::kKeepMode));
    NIGHTCAP_TRY_VOID(runtime::AtomicWritePrivate(file, text));
    std::error_code error;
    std::filesystem::permissions(file, std::filesystem::perms::owner_all, error);
    if (error) return fail(error.message());
    return {};
}

std::optional<std::filesystem::path> StudioMcpLauncherPath(const std::filesystem::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true, 64 * 1024);
    if (!read || !read.text.starts_with(kLauncherStart)) return std::nullopt;
    const std::size_t end = read.text.find('\n', kLauncherStart.size());
    if (end == std::string::npos) return std::nullopt;
    return read.text.substr(kLauncherStart.size(), end - kLauncherStart.size());
}

}  // namespace nightcap::run
