// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_MODULE_H_
#define NIGHTCAP_SRC_AIR_MODULE_H_

#include <llvm-c/Core.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "nightcap/air/reflection.h"
#include "nightcap/base/result.h"

namespace nightcap::air {

class Module {
public:
    static Result<Module> Parse(std::span<const std::byte> bitcode);
    Module(Module&& other) noexcept;
    Module& operator=(Module&&) = delete;
    ~Module();

    LLVMModuleRef get() const { return module_; }

    struct Entry {
        LLVMValueRef function = nullptr;
        EntryPoint reflection;
    };
    // The module's entry point named `name`: its function and what its
    // metadata says of the parameters and the returned members.
    Result<Entry> FindEntry(std::string_view name) const;

private:
    Module() = default;

    LLVMContextRef context_ = nullptr;
    LLVMModuleRef module_ = nullptr;
    // Where LLVM's diagnostics go: without a handler an error exits the process.
    std::string* diagnostics_ = nullptr;
};

}

#endif
