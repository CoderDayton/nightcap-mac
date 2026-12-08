// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// MTLLibrary and MTLFunction over the client's compiled shaders.

#include <cstdio>
#include <string>
#include <vector>

#include "metal.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/perf/trace.h"
#include "nightcap/metal/shader.h"

namespace nightcap::darwin::mtl {
namespace {

using namespace fnd;

Class g_library_class, g_function_class;

struct LibraryState {
    Retained device;
    std::shared_ptr<metal::Library> library;
};
struct FunctionState {
    Retained device;
    std::shared_ptr<metal::Function> function;
};

// `data` is a dispatch_data_t.
Id device_new_library_data(Id self, Sel, Id data, Id* error) {
    const perf::TraceScope zone(perf::ActiveProfileTrace(), "newLibraryWithData", "metal");
    if (error != nullptr) *error = nullptr;
    if (data == nullptr) return nullptr;
    auto library = metal::Library::Create(device_of(self), data_bytes(data));
    if (!library) {
        report_error(error, "newLibraryWithData: " + library.error().message);
        return nullptr;
    }
    return make(g_library_class, new LibraryState{{objc::retain(self)}, std::move(*library)});
}

// Metal source is not compiled here: the client ships one such file, for
// three blit functions, and runs without them.
Id device_new_library_source(Id, Sel, Id, Id, Id* error) {
    static bool said = false;
    report_error(error, "newLibraryWithSource: Nightcap does not compile Metal source", !std::exchange(said, true));
    return nullptr;
}

Id library_function_names(Id self, Sel) {
    std::vector<Id> names;
    for (const auto& function : state<LibraryState>(self)->library->functions()) {
        names.push_back(string_utf8(function->name()));
    }
    return array_from(names);
}

Id library_new_function(Id self, Sel, Id name) {
    const LibraryState* held = state<LibraryState>(self);
    auto function = name == nullptr ? nullptr : held->library->Find(utf8_of(name));
    if (function == nullptr) return nullptr;
    return make(g_function_class, new FunctionState{{objc::retain(held->device.object)}, std::move(function)});
}

Id function_name(Id self, Sel) { return string_utf8(state<FunctionState>(self)->function->name()); }
// MTLFunctionType: vertex 1, fragment 2, kernel 3.
std::uint64_t function_type(Id self, Sel) {
    return static_cast<std::uint64_t>(state<FunctionState>(self)->function->stage()) + 1;
}

}  // namespace

void report_error(Id* error, const std::string& text, bool log) {
    if (log) std::fprintf(stderr, "  [metal] %s\n", text.c_str());
    if (error == nullptr) return;
    Id info = dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(text)}});
    *error = msg(as_id(objc::class_named("NSError")),
                 "errorWithDomain:code:userInfo:", constant_string("MTLLibraryErrorDomain"), std::int64_t{3}, info);
}

std::shared_ptr<metal::Function> function_of(Id function) {
    return is_kind(function, g_function_class) ? state<FunctionState>(function)->function : nullptr;
}

void add_library_methods(Builder& device) {
    device.method("newLibraryWithData:error:", device_new_library_data)
        .method("newLibraryWithSource:options:error:", device_new_library_source);
}

void define_shader_classes() {
    Builder library = object_class("NightcapMTLLibrary", &dealloc<LibraryState>);
    library.method("device", device_getter<LibraryState>)
        .method("functionNames", library_function_names)
        .method("newFunctionWithName:", library_new_function);
    g_library_class = library.finish();

    Builder function = object_class("NightcapMTLFunction", &dealloc<FunctionState>);
    function.method("device", device_getter<FunctionState>)
        .method("name", function_name)
        .method("functionType", function_type);
    g_function_class = function.finish();
}

}
