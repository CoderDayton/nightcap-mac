// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::loader {

enum class UnresolvedPolicy {
    kFail,  // a missing library or non-weak symbol fails the load, as on macOS
    kStub,  // bind it to a stub that reports the import and aborts when called
};

struct LoadOptions {
    // Stands in for the macOS root when an absolute dependency path is not a
    // host library. Without it, those dependencies are unresolved: Nightcap
    // never loads them from the Linux filesystem.
    std::optional<std::filesystem::path> system_root;
    UnresolvedPolicy unresolved = UnresolvedPolicy::kFail;
    // For kStub: a call to an unbound import logs once and returns 0 instead of
    // aborting. Process-wide.
    bool unbound_calls_return_zero = false;
    // For kStub: an address to bind an unresolved data symbol to instead of a
    // code stub, or nothing to stub it. Objective-C class symbols are the use.
    std::function<std::optional<std::uintptr_t>(std::string_view)> unbound_data;
    // What imports of a symbol bind to instead of its definition, as dyld's interposing does. Lookups by name still
    // find the definition.
    std::map<std::string, std::uintptr_t, std::less<>> replacements;
};

struct UnboundImport {
    std::string image;
    std::string library;
    std::string symbol;
};

struct ImageInfo {
    std::string path;
    std::string install_name;  // empty for the main executable
    std::uintptr_t header_address = 0;
    std::intptr_t slide = 0;
};

struct AddressInfo {
    std::string library;
    std::uintptr_t base = 0;  // 0 for a host library
    std::string symbol;
    std::uintptr_t symbol_address = 0;
};

// An image's unwind tables, as dyld hands them to libunwind; 0 when absent.
struct UnwindSections {
    std::uintptr_t header_address = 0;
    std::uintptr_t eh_frame = 0;
    std::size_t eh_frame_size = 0;
    std::uintptr_t unwind_info = 0;
    std::size_t unwind_info_size = 0;
};

struct SectionRange {
    std::uintptr_t address = 0;
    std::size_t size = 0;
};

struct ImageObserver {
    // Every image is bound and no initializer has run; main first. After load_library, the new images only.
    std::function<void(std::span<const ImageInfo>)> mapped;
    // Just before the image's own initializers, after its dependencies'.
    std::function<void(const ImageInfo&)> initializing;
};

// Unloading is not supported while loaded code may still run: destroy a
// Linker only after its code has finished.
class Linker {
public:
    explicit Linker(LoadOptions options = {});
    ~Linker();
    Linker(const Linker&) = delete;
    Linker& operator=(const Linker&) = delete;

    void add_host_library(HostLibrary library);
    // Set before run_initializers; replaces any earlier observer.
    void set_image_observer(ImageObserver observer);

    Result<void> load_executable(const std::filesystem::path& path);

    Result<void> run_initializers(int argc, char** argv, char** envp);

    // dlopen: maps a dylib or bundle and whatever it needs that isn't loaded yet, binds it, and runs
    // its initializers. Returns the name find_symbol_in takes. Safe while other threads look up
    // symbols; one load runs at a time. A load that fails to link leaves nothing loaded; one whose
    // initializers fail stays loaded. `global` false is RTLD_LOCAL: find_symbol and later flat-namespace
    // binds skip what this call loads; find_symbol_in still finds it.
    Result<std::string> load_library(const std::filesystem::path& path, bool global = true);

    std::optional<std::uintptr_t> entry_address() const;

    std::optional<std::uintptr_t> find_symbol(std::string_view name) const;

    // `library` is a host install name, an image's install name or path, or
    // empty for the main executable. Never loads anything.
    std::optional<std::uintptr_t> find_symbol_in(std::string_view library, std::string_view name) const;
    bool has_library(std::string_view library) const;
    // RTLD_GLOBAL on a library already loaded RTLD_LOCAL.
    void make_global(std::string_view library);
    // dyld's RTLD_NEXT: the libraries after the one holding `caller`, in load order.
    std::optional<std::uintptr_t> find_symbol_after(std::uintptr_t caller, std::string_view name) const;

    // Host libraries match exact symbol addresses; images the nearest export below.
    std::optional<AddressInfo> describe_address(std::uintptr_t address) const;
    // The tables of the Mach-O image that maps address.
    std::optional<UnwindSections> find_unwind_sections(std::uintptr_t address) const;
    std::optional<SectionRange> find_section(std::uintptr_t header_address, std::string_view segment,
                                             std::string_view section) const;

    std::vector<ImageInfo> images() const;
    std::span<const UnboundImport> unbound_imports() const;
    // Weak imports nothing defines: bound to 0, so a call through one crashes.
    std::span<const UnboundImport> weak_null_imports() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
