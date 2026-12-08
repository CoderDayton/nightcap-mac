// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>

#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/loader/linker.h"

namespace nightcap::darwin::testing {

// Loads a Darwin fixture against Nightcap's libSystem with the strict
// policy, so an import libSystem lacks fails the load. Never unloaded:
// loaded code may not be unmapped while it can run.
inline loader::Linker* load_probe(const char* name, loader::LoadOptions options = {}, bool objc = false) {
    attach_thread();
    auto* linker = new loader::Linker(std::move(options));
    linker->add_host_library(make_libsystem());
    if (objc) {
        linker->add_host_library(make_libobjc());
        attach_objc(*linker);
    }
    const Result<void> loaded = linker->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / name);
    EXPECT_TRUE(loaded) << loaded.error().message;
    if (!loaded) return nullptr;
    set_loaded_images(linker->images());
    set_linker(linker);
    char* argv[] = {const_cast<char*>(name), nullptr};
    char* envp[] = {nullptr};
    const Result<void> initialized = linker->run_initializers(1, argv, envp);
    EXPECT_TRUE(initialized) << initialized.error().message;
    return linker;
}

template <typename F>
F probe(loader::Linker* linker, const char* name) {
    const std::optional<std::uintptr_t> address = linker != nullptr ? linker->find_symbol(name) : std::nullopt;
    if (!address) ADD_FAILURE() << "missing " << name;
    return reinterpret_cast<F>(address.value_or(0));
}

}
