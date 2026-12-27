// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio_mcp.h"

#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/usr_libs.h"
#include "nightcap/loader/linker.h"

namespace nightcap::run {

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

}  // namespace nightcap::run
