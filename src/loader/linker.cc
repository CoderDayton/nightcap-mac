// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/loader/linker.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "mapped_file.h"
#include "nightcap/macho/exports.h"
#include "nightcap/macho/fixups.h"
#include "nightcap/macho/image.h"
#include "path_resolution.h"
#include "segment_mapping.h"
#include "thread_locals.h"
#include "unbound_stubs.h"

namespace nightcap::loader {
namespace {

namespace fs = std::filesystem;
using detail::MappedFile;
using detail::SegmentMapping;

constexpr std::string_view kLibSystem = "/usr/lib/libSystem.B.dylib";
// libSystem re-exports libunwind, which Nightcap builds into its Mach-O libc++.
constexpr std::string_view kUnwinder = "/usr/lib/libc++.1.dylib";

bool is_unwinder_symbol(std::string_view name) {
    return name.starts_with("__Unwind_") || name.starts_with("___unw_") || name.starts_with("___register_frame") ||
           name.starts_with("___deregister_frame");
}
constexpr int kMaxReexportDepth = 32;

struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
};
using ExportTable = std::unordered_map<std::string, macho::Export, StringHash, std::equal_to<>>;

struct LoadedImage;

// A loaded Mach-O image or a host library; neither means a missing one.
struct Library {
    LoadedImage* image = nullptr;
    const HostLibrary* host = nullptr;

    bool missing() const { return image == nullptr && host == nullptr; }
};

struct Dependency {
    std::string install_name;
    macho::DylibKind kind = macho::DylibKind::kLoad;
    Library library;
};

struct LoadedImage {
    fs::path path;
    std::string install_name;
    MappedFile file;
    macho::Image image;
    SegmentMapping mapping;
    ExportTable exports;
    std::vector<detail::SearchPath> rpaths;
    std::vector<Dependency> dependencies;
    LoadedImage* parent = nullptr;
    std::uintptr_t header_address = 0;
    UnwindSections unwind;  // found once at load; libunwind asks on every frame
    bool initialized = false;
    // dlopen'd RTLD_LOCAL: program-wide lookups skip it. A later RTLD_GLOBAL open clears it.
    mutable std::atomic<bool> local{false};
};

struct Definition {
    std::uintptr_t address = 0;
    bool weak = false;
};

// Readers walk these without a lock while one loader appends: the storage never moves, the loader stages
// entries, then publishes them with one release store. A reader never sees a staged entry.
template <typename T>
class AppendOnly {
public:
    explicit AppendOnly(std::size_t capacity) : items_(std::make_unique<T[]>(capacity)), capacity_(capacity) {}

    bool push(T value) {
        if (staged_ == capacity_) return false;
        items_[staged_++] = std::move(value);
        return true;
    }
    void publish() { published_.store(staged_, std::memory_order_release); }
    void rollback() {
        const std::size_t keep = published_.load(std::memory_order_relaxed);
        while (staged_ > keep) items_[--staged_] = T{};
    }

    std::span<const T> visible() const { return {items_.get(), published_.load(std::memory_order_acquire)}; }
    std::span<const T> staged() const { return {items_.get(), staged_}; }
    std::size_t staged_size() const { return staged_; }
    const T& operator[](std::size_t index) const { return items_[index]; }

private:
    std::unique_ptr<T[]> items_;
    std::size_t capacity_;
    std::size_t staged_ = 0;
    std::atomic<std::size_t> published_{0};
};

constexpr std::size_t kMaxImages = 2048;
constexpr std::size_t kMaxLoadOrder = 4096;

// Mach-O initializers get the classic dyld arguments.
struct ProgramVars {
    const void* mh;
    int* argc;
    char*** argv;
    char*** environ;
    char** progname;
};
using Initializer = void (*)(int, char**, char**, char**, const ProgramVars*);

struct CandidateSearch {
    LoadedImage* image = nullptr;
    std::string rejected;  // why the last candidate file could not be loaded
};

[[noreturn]] void tlv_bootstrap_called() {
    std::fputs("nightcap: thread-local variable used before the loader set it up\n", stderr);
    std::abort();
}

[[noreturn]] void stub_binder_called() {
    std::fputs("nightcap: dyld_stub_binder called; Nightcap binds every import at load\n", stderr);
    std::abort();
}

std::optional<Definition> host_definition(const HostLibrary& host, std::string_view name) {
    if (auto address = host.find(name)) return Definition{*address, false};
    return std::nullopt;
}

// The definition a non-re-export export names.
Definition definition_of(const LoadedImage& image, const macho::Export& e) {
    if (e.kind == macho::ExportKind::kAbsolute) {
        return Definition{static_cast<std::uintptr_t>(e.address), e.weak_definition};
    }
    return Definition{image.header_address + static_cast<std::uintptr_t>(e.address), e.weak_definition};
}

}  // namespace

struct Linker::State {
    LoadOptions options;
    std::deque<HostLibrary> hosts;
    // libdyld symbols that libSystem re-exports on macOS.
    HostLibrary builtins{"/usr/lib/system/libdyld.dylib"};
    AppendOnly<std::unique_ptr<LoadedImage>> images{kMaxImages};
    // The order flat and weak lookups search.
    AppendOnly<Library> load_order{kMaxLoadOrder};
    std::set<const HostLibrary*> hosts_in_order;
    std::vector<const HostLibrary*> hosts_staged;  // a failed load takes these back out of hosts_in_order
    // Held for a whole load_library, initializers included; they may load more.
    std::recursive_mutex load_lock;
    // Readers see libunwind once it is published; the loading thread sees it as soon as it is staged.
    std::atomic<const LoadedImage*> unwinder{nullptr};
    const LoadedImage* staged_unwinder = nullptr;
    std::atomic<std::thread::id> loading_thread;
    bool staging_local = false;

    // Marks the calling thread as the loader for one load; a nested load (from an initializer) keeps it.
    struct Loading {
        State& s;
        std::thread::id saved;
        bool saved_local;
        Loading(State& state, bool local)
            : s(state), saved(state.loading_thread.load(std::memory_order_relaxed)), saved_local(state.staging_local) {
            s.loading_thread.store(std::this_thread::get_id(), std::memory_order_relaxed);
            s.staging_local = local;
        }
        ~Loading() {
            s.loading_thread.store(saved, std::memory_order_relaxed);
            s.staging_local = saved_local;
        }
        Loading(const Loading&) = delete;
        Loading& operator=(const Loading&) = delete;
    };
    std::vector<UnboundImport> unbound;
    std::vector<UnboundImport> weak_unresolved;
    std::unordered_set<std::string> weak_seen;
    std::map<std::string, std::uintptr_t> stub_by_key;
    detail::UnboundStubs stubs;
    detail::ThreadLocals thread_locals;
    fs::path executable_dir;
    std::optional<fs::path> canonical_root;
    bool loaded = false;
    bool initialized = false;
    ImageObserver observer;

    ImageInfo info_of(const LoadedImage& image) const {
        return ImageInfo{image.path.string(), image.install_name, image.header_address, image.mapping.slide()};
    }

    // Kept alive for ProgramVars, which images may read after initializers.
    int argc = 0;
    char** argv = nullptr;
    char** envp = nullptr;
    char* progname = nullptr;
    std::string apple_executable_path;
    std::vector<char*> apple;
    ProgramVars vars{};

    // describe_address indexes, built on first use. Names point into exports
    // and host symbol tables, which don't change once loaded.
    using AddressIndex = std::vector<std::pair<std::uintptr_t, std::string_view>>;
    mutable std::mutex address_mutex;
    mutable std::unordered_map<const LoadedImage*, AddressIndex> image_addresses;
    mutable std::unordered_map<std::uintptr_t, std::pair<const HostLibrary*, std::string_view>> host_addresses;
    mutable std::size_t indexed_hosts = 0;

    Result<LoadedImage*> open_image(const fs::path& path, LoadedImage* parent);
    Result<void> resolve_dependencies(LoadedImage& image);
    Result<CandidateSearch> load_from_candidates(LoadedImage& image, std::string_view install_name,
                                                 const detail::PathRoots& roots,
                                                 const std::vector<detail::SearchPath>& rpaths);
    Result<void> apply_rebases(LoadedImage& image);
    Result<void> bind_image(LoadedImage& image);
    Result<std::uint64_t> resolve_bind(const LoadedImage& image, const macho::Bind& bind);
    Result<void> coalesce_weak_definitions(std::size_t first);
    Result<void> run_initializers_of(LoadedImage& image);
    // A program without C++ unwinds through libSystem alone, so nothing it links brings the unwinder in.
    Result<void> load_unwinder_for(LoadedImage& main);
    Result<void> link_staged(std::size_t first);
    // Where the import reports stood before this load; a failed load drops what it added.
    std::size_t unbound_mark = 0;
    std::size_t weak_mark = 0;
    std::size_t thread_locals_mark = 0;
    void publish() {
        for (const auto& image : images.staged().subspan(images.visible().size())) {
            if (staging_local) image->local.store(true, std::memory_order_relaxed);
        }
        unwinder.store(staged_unwinder, std::memory_order_release);
        images.publish();
        load_order.publish();
        hosts_staged.clear();
        unbound_mark = unbound.size();
        weak_mark = weak_unresolved.size();
        thread_locals_mark = thread_locals.count();
    }
    void rollback() {
        staged_unwinder = unwinder.load(std::memory_order_relaxed);
        thread_locals.truncate(thread_locals_mark);
        load_order.rollback();
        images.rollback();
        for (const HostLibrary* host : hosts_staged) hosts_in_order.erase(host);
        hosts_staged.clear();
        for (std::size_t i = unbound_mark; i < unbound.size(); ++i) {
            stub_by_key.erase(unbound[i].library + '\n' + unbound[i].symbol);
        }
        unbound.resize(unbound_mark);
        for (std::size_t i = weak_mark; i < weak_unresolved.size(); ++i) {
            weak_seen.erase(weak_unresolved[i].library + '\n' + weak_unresolved[i].symbol);
        }
        weak_unresolved.resize(weak_mark);
    }

    std::optional<Definition> lookup_in_image(const LoadedImage& image, std::string_view name, int depth) const;
    std::optional<Definition> lookup_in(const Library& library, std::string_view name, int depth) const;
    std::optional<Definition> lookup_in_dependency(const Dependency& dependency, std::string_view name,
                                                   int depth) const;
    // `order` is load_order.visible() for readers, load_order.staged() for the loader.
    std::optional<Definition> flat_lookup(std::span<const Library> order, std::string_view name) const;
    // What libSystem holds beyond its host library: the loader's builtins and libunwind.
    std::optional<Definition> libsystem_extra(std::string_view name) const;
    // `globals_only` leaves out RTLD_LOCAL images, as dlsym(RTLD_DEFAULT) does; weak coalescing sees them.
    std::optional<Definition> coalesced_lookup(std::span<const Library> order, std::string_view name,
                                               bool globals_only = false) const;

    Result<std::uintptr_t> unbound_stub(const LoadedImage& image, std::string library, std::string symbol);
    Result<std::byte*> pointer_at(const LoadedImage& image, std::uint64_t vm_address) const;
    Result<void> write_pointer(const LoadedImage& image, std::uint64_t vm_address, std::uint64_t value);

    const HostLibrary* find_host(std::string_view install_name) const {
        for (const HostLibrary& host : hosts) {
            if (host.install_name() == install_name) return &host;
        }
        return nullptr;
    }

    // The loader's lookups; readers go through visible().
    LoadedImage* find_by_install_name(std::string_view install_name) const {
        for (const auto& image : images.staged()) {
            if (!image->install_name.empty() && image->install_name == install_name) return image.get();
        }
        return nullptr;
    }

    LoadedImage* find_by_path(const fs::path& path) const {
        for (const auto& image : images.staged()) {
            if (image->path == path) return image.get();
        }
        return nullptr;
    }
};

Result<LoadedImage*> Linker::State::open_image(const fs::path& path, LoadedImage* parent) {
    const std::string where = path.string();
    auto entry = std::make_unique<LoadedImage>();
    entry->path = path;
    entry->parent = parent;
    NIGHTCAP_TRY(file, MappedFile::open(path));
    entry->file = std::move(file);

    const std::span<const std::byte> bytes = entry->file.bytes();
    NIGHTCAP_TRY_IN(slice, macho::select_slice(bytes, macho::CpuType::kX86_64), where);
    NIGHTCAP_TRY_IN(parsed, macho::parse_image(slice), where);
    entry->image = std::move(parsed);
    const macho::Image& image = entry->image;
    if (!image.chained_fixups.empty()) return fail(where + ": chained fixups are not supported");
    for (const macho::Segment& segment : image.segments) {
        for (const macho::Section& section : segment.sections) {
            if (section.type() == macho::section_type::kInitFuncOffsets) {
                return fail(where + ": __init_offsets initializers are not supported");
            }
        }
    }
    entry->install_name = image.install_name.value_or("");

    const auto slice_offset = static_cast<std::uint64_t>(slice.data() - bytes.data());
    NIGHTCAP_TRY_IN(mapping, SegmentMapping::map(image, entry->file.fd(), slice_offset), where);
    entry->mapping = std::move(mapping);
    for (const macho::Segment& segment : image.segments) {
        if (segment.file_offset == 0 && segment.file_size > 0) {
            entry->header_address = entry->mapping.live(segment.vm_address);
        }
    }
    if (entry->header_address == 0) return fail(where + ": no segment maps the Mach-O header");
    entry->unwind.header_address = entry->header_address;
    for (const macho::Segment& segment : image.segments) {
        for (const macho::Section& section : segment.sections) {
            if (section.segment_name != "__TEXT") continue;
            if (section.name == "__eh_frame") {
                entry->unwind.eh_frame = entry->mapping.live(section.address);
                entry->unwind.eh_frame_size = static_cast<std::size_t>(section.size);
            } else if (section.name == "__unwind_info") {
                entry->unwind.unwind_info = entry->mapping.live(section.address);
                entry->unwind.unwind_info_size = static_cast<std::size_t>(section.size);
            }
        }
    }

    NIGHTCAP_TRY_IN(exports, macho::decode_exports(image), where);
    for (macho::Export& e : exports) {
        std::string name = e.name;
        entry->exports.emplace(std::move(name), std::move(e));
    }

    const detail::PathRoots roots{executable_dir, path.parent_path(), options.system_root};
    for (const std::string& rpath : image.rpaths) {
        if (auto resolved = detail::resolve_path(rpath, roots)) entry->rpaths.push_back(std::move(*resolved));
    }

    LoadedImage* result = entry.get();
    if (!images.push(std::move(entry)) || !load_order.push(Library{result, nullptr})) {
        return fail(where + ": more images than the loader holds");
    }
    if (result->install_name == kUnwinder) staged_unwinder = result;
    return result;
}

Result<CandidateSearch> Linker::State::load_from_candidates(LoadedImage& image, std::string_view install_name,
                                                            const detail::PathRoots& roots,
                                                            const std::vector<detail::SearchPath>& rpaths) {
    CandidateSearch search;
    for (const detail::SearchPath& candidate : detail::candidate_paths(install_name, roots, rpaths)) {
        std::error_code error;
        if (!fs::is_regular_file(candidate.path, error)) continue;
        const fs::path canonical = fs::canonical(candidate.path, error);
        if (error) continue;
        if (candidate.in_system_root && !detail::is_within(canonical, *canonical_root)) {
            search.rejected = candidate.path.string() + " resolves outside the system root";
            continue;
        }
        if (LoadedImage* existing = find_by_path(canonical)) {
            search.image = existing;
            return search;
        }
        auto opened = open_image(canonical, &image);
        if (!opened) {
            search.rejected = opened.error().message;
            continue;
        }
        if ((*opened)->image.file_type != macho::FileType::kDylib) {
            return fail(canonical.string() + ": dependency is not a dylib");
        }
        search.image = *opened;
        return search;
    }
    return search;
}

Result<void> Linker::State::resolve_dependencies(LoadedImage& image) {
    std::vector<detail::SearchPath> rpaths;
    for (const LoadedImage* chain = &image; chain != nullptr; chain = chain->parent) {
        rpaths.insert(rpaths.end(), chain->rpaths.begin(), chain->rpaths.end());
    }
    const detail::PathRoots roots{executable_dir, image.path.parent_path(), options.system_root};

    for (const macho::DylibReference& reference : image.image.dylibs) {
        Dependency dependency{reference.path, reference.kind, {}};
        std::string rejected;
        if (const HostLibrary* host = find_host(reference.path)) {
            dependency.library.host = host;
            if (hosts_in_order.insert(host).second) {
                hosts_staged.push_back(host);
                if (!load_order.push(Library{nullptr, host})) return fail("more libraries than the loader holds");
            }
        } else if (LoadedImage* existing = find_by_install_name(reference.path)) {
            dependency.library.image = existing;
        } else {
            NIGHTCAP_TRY(search, load_from_candidates(image, reference.path, roots, rpaths));
            dependency.library.image = search.image;
            rejected = std::move(search.rejected);
        }
        if (dependency.library.missing() && reference.kind != macho::DylibKind::kWeak &&
            options.unresolved == UnresolvedPolicy::kFail) {
            return fail(image.path.string() + ": cannot find dependency " + reference.path +
                        (rejected.empty() ? "" : " (" + rejected + ")"));
        }
        image.dependencies.push_back(std::move(dependency));
    }
    return {};
}

std::optional<Definition> Linker::State::lookup_in_image(const LoadedImage& image, std::string_view name,
                                                         int depth) const {
    if (depth > kMaxReexportDepth) return std::nullopt;
    const auto it = image.exports.find(name);
    if (it != image.exports.end()) {
        const macho::Export& e = it->second;
        if (!e.reexport) return definition_of(image, e);
        const int ordinal = e.reexport->library_ordinal;
        if (ordinal < 1 || static_cast<std::size_t>(ordinal) > image.dependencies.size()) return std::nullopt;
        const std::string_view target =
            e.reexport->imported_name.empty() ? name : std::string_view(e.reexport->imported_name);
        return lookup_in_dependency(image.dependencies[static_cast<std::size_t>(ordinal - 1)], target, depth + 1);
    }
    for (const Dependency& dependency : image.dependencies) {
        if (dependency.kind != macho::DylibKind::kReexport) continue;
        if (auto found = lookup_in_dependency(dependency, name, depth + 1)) return found;
    }
    return std::nullopt;
}

std::optional<Definition> Linker::State::lookup_in(const Library& library, std::string_view name, int depth) const {
    if (library.host != nullptr) return host_definition(*library.host, name);
    if (library.image != nullptr) return lookup_in_image(*library.image, name, depth);
    return std::nullopt;
}

std::optional<Definition> Linker::State::lookup_in_dependency(const Dependency& dependency, std::string_view name,
                                                              int depth) const {
    if (auto found = lookup_in(dependency.library, name, depth)) return found;
    if (dependency.install_name == kLibSystem) return libsystem_extra(name);
    return std::nullopt;
}

std::optional<Definition> Linker::State::libsystem_extra(std::string_view name) const {
    if (auto found = host_definition(builtins, name)) return found;
    if (!is_unwinder_symbol(name)) return std::nullopt;
    const LoadedImage* found = std::this_thread::get_id() == loading_thread.load(std::memory_order_relaxed)
                                   ? staged_unwinder
                                   : unwinder.load(std::memory_order_acquire);
    return found == nullptr ? std::nullopt : lookup_in_image(*found, name, 0);
}

std::optional<Definition> Linker::State::flat_lookup(std::span<const Library> order, std::string_view name) const {
    for (const Library& library : order) {
        if (library.image != nullptr && library.image->local.load(std::memory_order_relaxed)) continue;
        if (auto found = lookup_in(library, name, 0)) return found;
    }
    return host_definition(builtins, name);
}

// dyld's rule: the first non-weak definition in load order, else the first weak one.
std::optional<Definition> Linker::State::coalesced_lookup(std::span<const Library> order, std::string_view name,
                                                          bool globals_only) const {
    std::optional<Definition> first_weak;
    for (const Library& library : order) {
        if (library.host != nullptr) {
            if (auto found = host_definition(*library.host, name)) return found;
            continue;
        }
        if (globals_only && library.image->local.load(std::memory_order_relaxed)) continue;
        const auto it = library.image->exports.find(name);
        if (it == library.image->exports.end() || it->second.reexport) continue;
        const Definition found = definition_of(*library.image, it->second);
        if (!found.weak) return found;
        if (!first_weak) first_weak = found;
    }
    return first_weak;
}

Result<std::uintptr_t> Linker::State::unbound_stub(const LoadedImage& image, std::string library, std::string symbol) {
    std::string key = library + '\n' + symbol;
    if (const auto it = stub_by_key.find(key); it != stub_by_key.end()) return it->second;
    NIGHTCAP_TRY(address, stubs.create("unbound import " + symbol + " from " + library + " (imported by " +
                                       image.path.string() + ")"));
    unbound.push_back(UnboundImport{image.path.string(), std::move(library), std::move(symbol)});
    stub_by_key.emplace(std::move(key), address);
    return address;
}

Result<std::byte*> Linker::State::pointer_at(const LoadedImage& image, std::uint64_t vm_address) const {
    const std::uintptr_t at = image.mapping.live(vm_address);
    if (!image.mapping.contains(at, sizeof(std::uint64_t))) {
        return fail(image.path.string() + ": fixup at " + std::to_string(vm_address) + " is not mapped");
    }
    return reinterpret_cast<std::byte*>(at);
}

Result<void> Linker::State::write_pointer(const LoadedImage& image, std::uint64_t vm_address, std::uint64_t value) {
    NIGHTCAP_TRY(slot, pointer_at(image, vm_address));
    std::memcpy(slot, &value, sizeof value);
    return {};
}

Result<void> Linker::State::apply_rebases(LoadedImage& image) {
    const auto slide = static_cast<std::uint64_t>(image.mapping.slide());
    NIGHTCAP_TRY(rebases, macho::decode_rebases(image.image));
    for (const macho::Rebase& rebase : rebases) {
        if (rebase.type != macho::FixupType::kPointer) {
            return fail(image.path.string() + ": only pointer rebases are supported");
        }
        NIGHTCAP_TRY(slot, pointer_at(image, rebase.address));
        std::uint64_t value = 0;
        std::memcpy(&value, slot, sizeof value);
        value += slide;
        std::memcpy(slot, &value, sizeof value);
    }
    return {};
}

Result<std::uint64_t> Linker::State::resolve_bind(const LoadedImage& image, const macho::Bind& bind) {
    std::optional<Definition> found;
    std::string library;
    bool missing_weak_library = false;
    if (bind.library_ordinal > 0) {
        const auto index = static_cast<std::size_t>(bind.library_ordinal - 1);
        if (index >= image.dependencies.size()) {
            return fail(image.path.string() + ": bind to " + bind.symbol + " uses ordinal " +
                        std::to_string(bind.library_ordinal) + " past its dylib list");
        }
        const Dependency& dependency = image.dependencies[index];
        library = dependency.install_name;
        found = lookup_in_dependency(dependency, bind.symbol, 0);
        missing_weak_library = dependency.library.missing() && dependency.kind == macho::DylibKind::kWeak;
    } else if (bind.library_ordinal == macho::kOrdinalSelf) {
        library = "self";
        found = lookup_in_image(image, bind.symbol, 0);
    } else if (bind.library_ordinal == macho::kOrdinalMainExecutable) {
        library = "main-executable";
        found = lookup_in_image(*images[0], bind.symbol, 0);
    } else {
        library = "flat-namespace";
        found = flat_lookup(load_order.staged(), bind.symbol);
    }
    // dyld coalesces a weak definition, wherever the bind found it.
    if (found && found->weak) {
        if (auto coalesced = coalesced_lookup(load_order.staged(), bind.symbol)) found = coalesced;
    }

    if (found) {
        const auto replacement = options.replacements.find(bind.symbol);
        const std::uintptr_t address = replacement != options.replacements.end() ? replacement->second : found->address;
        return address + static_cast<std::uint64_t>(bind.addend);
    }
    if (bind.weak_import || missing_weak_library) {
        if (weak_seen.insert(library + '\n' + bind.symbol).second)
            weak_unresolved.push_back(UnboundImport{image.path.string(), library, bind.symbol});
        return std::uint64_t{0};
    }
    if (options.unresolved == UnresolvedPolicy::kStub) {
        if (options.unbound_data) {
            if (const auto address = options.unbound_data(bind.symbol))
                return *address + static_cast<std::uint64_t>(bind.addend);
        }
        NIGHTCAP_TRY(stub, unbound_stub(image, library, bind.symbol));
        return std::uint64_t{stub};
    }
    return fail(image.path.string() + ": symbol " + bind.symbol + " not found in " + library);
}

Result<void> Linker::State::bind_image(LoadedImage& image) {
    NIGHTCAP_TRY_VOID(apply_rebases(image));
    for (macho::BindKind kind : {macho::BindKind::kRegular, macho::BindKind::kLazy}) {
        NIGHTCAP_TRY_IN(table, macho::decode_binds(image.image, kind), image.path.string());
        for (const macho::Bind& bind : table.binds) {
            if (bind.type != macho::FixupType::kPointer) {
                return fail(image.path.string() + ": only pointer binds are supported");
            }
            NIGHTCAP_TRY(value, resolve_bind(image, bind));
            NIGHTCAP_TRY_VOID(write_pointer(image, bind.address, value));
        }
    }
    return {};
}

// Earlier images keep what they were bound to, as under dyld: only images[first..] are coalesced.
Result<void> Linker::State::coalesce_weak_definitions(std::size_t first) {
    for (const auto& image : images.staged().subspan(first)) {
        NIGHTCAP_TRY_IN(table, macho::decode_binds(image->image, macho::BindKind::kWeak), image->path.string());
        for (const macho::Bind& bind : table.binds) {
            if (bind.type != macho::FixupType::kPointer) {
                return fail(image->path.string() + ": only pointer weak binds are supported");
            }
            // No definition anywhere leaves the image's own value in place.
            const std::optional<Definition> found = coalesced_lookup(load_order.staged(), bind.symbol);
            if (!found) continue;
            NIGHTCAP_TRY_VOID(
                write_pointer(*image, bind.address, found->address + static_cast<std::uint64_t>(bind.addend)));
        }
    }
    return {};
}

Result<void> Linker::State::run_initializers_of(LoadedImage& image) {
    if (image.initialized) return {};
    image.initialized = true;  // set first: dependency cycles end here
    for (const Dependency& dependency : image.dependencies) {
        if (dependency.library.image != nullptr && dependency.kind != macho::DylibKind::kUpward) {
            NIGHTCAP_TRY_VOID(run_initializers_of(*dependency.library.image));
        }
    }
    if (observer.initializing) observer.initializing(info_of(image));
    for (const macho::Segment& segment : image.image.segments) {
        for (const macho::Section& section : segment.sections) {
            if (section.type() != macho::section_type::kModInitFuncPointers) continue;
            const std::uintptr_t first = image.mapping.live(section.address);
            if (section.size % 8 != 0 || !image.mapping.contains(first, static_cast<std::size_t>(section.size))) {
                return fail(image.path.string() + ": bad __mod_init_func section");
            }
            for (std::uint64_t offset = 0; offset < section.size; offset += 8) {
                Initializer initializer = nullptr;
                std::memcpy(&initializer, reinterpret_cast<const void*>(first + offset), 8);
                initializer(argc, argv, envp, apple.data(), &vars);
            }
        }
    }
    return {};
}

Linker::Linker(LoadOptions options) : state_(std::make_unique<State>()) {
    state_->options = std::move(options);
    detail::UnboundStubs::set_continue_after_call(state_->options.unbound_calls_return_zero);
    state_->builtins.define("__tlv_bootstrap", reinterpret_cast<const void*>(&tlv_bootstrap_called))
        .define("dyld_stub_binder", reinterpret_cast<const void*>(&stub_binder_called));
}

Linker::~Linker() = default;

void Linker::add_host_library(HostLibrary library) { state_->hosts.push_back(std::move(library)); }

void Linker::set_image_observer(ImageObserver observer) { state_->observer = std::move(observer); }

Result<void> Linker::load_executable(const fs::path& path) {
    State& s = *state_;
    const std::lock_guard guard(s.load_lock);
    const State::Loading loading(s, false);
    if (s.loaded || s.images.staged_size() != 0) return fail("load_executable called twice");
    std::error_code error;
    const fs::path canonical = fs::canonical(path, error);
    if (error) return fail(path.string() + ": " + error.message());
    s.executable_dir = canonical.parent_path();
    if (s.options.system_root) {
        s.canonical_root = fs::canonical(*s.options.system_root, error);
        if (error) return fail("system root " + s.options.system_root->string() + ": " + error.message());
    }

    const Result<void> linked = [&]() -> Result<void> {
        NIGHTCAP_TRY(main, s.open_image(canonical, nullptr));
        if (main->image.file_type != macho::FileType::kExecute) {
            return fail(canonical.string() + ": not an executable");
        }
        NIGHTCAP_TRY_VOID(s.load_unwinder_for(*main));
        return s.link_staged(0);
    }();
    if (!linked) {
        s.rollback();
        return linked;
    }
    s.publish();
    s.loaded = true;
    return {};
}

Result<void> Linker::State::load_unwinder_for(LoadedImage& main) {
    if (std::ranges::contains(main.image.dylibs, kUnwinder, &macho::DylibReference::path)) return {};
    NIGHTCAP_TRY(symbols, macho::read_symbols(main.image));
    const auto unwinds = [](const macho::Symbol& s) { return s.is_undefined() && is_unwinder_symbol(s.name); };
    if (std::ranges::none_of(symbols, unwinds)) return {};
    const detail::PathRoots roots{executable_dir, main.path.parent_path(), options.system_root};
    NIGHTCAP_TRY_VOID(load_from_candidates(main, kUnwinder, roots, {}));
    return {};
}

Result<void> Linker::State::link_staged(std::size_t first) {
    // images grows as dependencies load, giving breadth-first load order.
    for (std::size_t i = first; i < images.staged_size(); ++i) NIGHTCAP_TRY_VOID(resolve_dependencies(*images[i]));
    const auto added = images.staged().subspan(first);
    for (const auto& image : added) NIGHTCAP_TRY_VOID(bind_image(*image));
    NIGHTCAP_TRY_VOID(coalesce_weak_definitions(first));
    for (const auto& image : added) {
        NIGHTCAP_TRY_VOID_IN(thread_locals.register_image(image->image, image->mapping), image->path.string());
        NIGHTCAP_TRY_VOID_IN(image->mapping.protect(image->image), image->path.string());
    }
    return stubs.seal();
}

Result<std::string> Linker::load_library(const fs::path& path, bool global) {
    State& s = *state_;
    const std::lock_guard guard(s.load_lock);
    const State::Loading loading(s, !global);
    if (!s.loaded) return fail(path.string() + ": load_library before load_executable");
    LoadedImage& main = *s.images[0];
    // A full path loads that file, as dlopen does on a Mac, except macOS system locations: those only
    // ever come from the system root. Then the names a dependency could use.
    const std::string text = path.string();
    const bool system = text.starts_with("/System/") || text.starts_with("/usr/lib/") || text.starts_with("/Library/");
    std::vector<detail::SearchPath> tries;
    if (path.is_absolute() && !system) tries.push_back(detail::SearchPath{path, false});
    const detail::PathRoots roots{s.executable_dir, s.executable_dir, s.options.system_root};
    for (detail::SearchPath& candidate : detail::candidate_paths(path.string(), roots, main.rpaths)) {
        tries.push_back(std::move(candidate));
    }
    std::string rejected = "no such file";
    for (const detail::SearchPath& candidate : tries) {
        std::error_code error;
        if (!fs::is_regular_file(candidate.path, error)) continue;
        const fs::path canonical = fs::canonical(candidate.path, error);
        if (error) continue;
        if (candidate.in_system_root && !detail::is_within(canonical, *s.canonical_root)) {
            rejected = candidate.path.string() + " resolves outside the system root";
            continue;
        }
        if (LoadedImage* existing = s.find_by_path(canonical)) {
            if (global) existing->local.store(false, std::memory_order_relaxed);
            return existing->path.string();
        }

        const std::size_t first = s.images.staged_size();
        // A file that isn't a loadable Mach-O is passed over, as for a dependency.
        const Result<LoadedImage*> opened = s.open_image(canonical, &main);
        if (!opened) {
            s.rollback();
            rejected = opened.error().message;
            continue;
        }
        const Result<void> linked = [&]() -> Result<void> {
            LoadedImage* image = *opened;
            const macho::FileType type = image->image.file_type;
            if (type != macho::FileType::kDylib && type != macho::FileType::kBundle) {
                return fail(canonical.string() + ": not a dylib or bundle");
            }
            return s.link_staged(first);
        }();
        if (!linked) {
            s.rollback();
            return fail(linked.error().message);
        }
        s.publish();
        if (s.initialized) {
            const auto added = s.images.visible().subspan(first);
            if (s.observer.mapped) {
                std::vector<ImageInfo> infos;
                for (const auto& image : added) infos.push_back(s.info_of(*image));
                s.observer.mapped(infos);
            }
            for (const auto& image : added) {
                const Result<void> ran = s.run_initializers_of(*image);
                if (!ran) return fail(ran.error().message);
            }
        }
        return canonical.string();
    }
    return fail(path.string() + ": " + rejected);
}

Result<void> Linker::run_initializers(int argc, char** argv, char** envp) {
    State& s = *state_;
    // Another thread's dlopen waits until startup's initializers are done.
    const std::lock_guard guard(s.load_lock);
    if (!s.loaded) return fail("run_initializers before load_executable");
    if (s.initialized) return fail("run_initializers called twice");
    s.initialized = true;
    s.argc = argc;
    s.argv = argv;
    s.envp = envp;
    s.progname = argc > 0 ? argv[0] : nullptr;
    s.apple_executable_path = "executable_path=" + s.images[0]->path.string();
    s.apple = {s.apple_executable_path.data(), nullptr};
    // ProgramVars describes the program: mh is always the main executable.
    s.vars =
        ProgramVars{reinterpret_cast<const void*>(s.images[0]->header_address), &s.argc, &s.argv, &s.envp, &s.progname};
    if (s.observer.mapped) {
        const std::vector<ImageInfo> all = images();
        s.observer.mapped(all);
    }
    // Images reached only through upward links are initialized too; main runs last.
    for (std::size_t i = 1; i < s.images.staged_size(); ++i) {
        NIGHTCAP_TRY_VOID(s.run_initializers_of(*s.images[i]));
    }
    return s.run_initializers_of(*s.images[0]);
}

std::optional<std::uintptr_t> Linker::entry_address() const {
    const auto images = state_->images.visible();
    if (images.empty()) return std::nullopt;
    const LoadedImage& main = *images.front();
    if (!main.image.entry_point) return std::nullopt;
    return main.header_address + static_cast<std::uintptr_t>(main.image.entry_point->file_offset);
}

std::optional<std::uintptr_t> Linker::find_symbol(std::string_view name) const {
    const auto order = state_->load_order.visible();
    auto found = state_->coalesced_lookup(order, name, true);
    if (!found) found = state_->flat_lookup(order, name);
    if (!found) return std::nullopt;
    return found->address;
}

namespace {

const LoadedImage* image_named(std::span<const std::unique_ptr<LoadedImage>> images, std::string_view library) {
    if (images.empty()) return nullptr;
    if (library.empty()) return images.front().get();
    for (const auto& image : images) {
        if (image->install_name == library || image->path.string() == library) return image.get();
    }
    return nullptr;
}

}  // namespace

std::optional<std::uintptr_t> Linker::find_symbol_in(std::string_view library, std::string_view name) const {
    const State& s = *state_;
    if (const HostLibrary* host = s.find_host(library)) {
        auto found = host_definition(*host, name);
        if (!found && library == kLibSystem) found = s.libsystem_extra(name);
        if (!found) return std::nullopt;
        return found->address;
    }
    const LoadedImage* image = image_named(s.images.visible(), library);
    if (image == nullptr) return std::nullopt;
    const auto found = s.lookup_in_image(*image, name, 0);
    if (!found) return std::nullopt;
    return found->address;
}

std::optional<std::uintptr_t> Linker::find_symbol_after(std::uintptr_t caller, std::string_view name) const {
    const State& s = *state_;
    std::size_t start = 0;
    const auto order = s.load_order.visible();
    for (std::size_t i = 0; i < order.size(); ++i) {
        const LoadedImage* image = order[i].image;
        if (image != nullptr && image->mapping.contains(caller, 1)) {
            start = i + 1;
            break;
        }
    }
    for (std::size_t i = start; i < order.size(); ++i) {
        if (auto found = s.lookup_in(order[i], name, 0)) return found->address;
    }
    if (auto found = host_definition(s.builtins, name)) return found->address;
    return std::nullopt;
}

bool Linker::has_library(std::string_view library) const {
    const State& s = *state_;
    return (!library.empty() && s.find_host(library) != nullptr) || image_named(s.images.visible(), library) != nullptr;
}

void Linker::make_global(std::string_view library) {
    if (const LoadedImage* image = image_named(state_->images.visible(), library)) {
        image->local.store(false, std::memory_order_relaxed);
    }
}

std::optional<AddressInfo> Linker::describe_address(std::uintptr_t address) const {
    const State& s = *state_;
    const std::lock_guard guard(s.address_mutex);
    for (const auto& image : s.images.visible()) {
        if (!image->mapping.contains(address, 1)) continue;
        auto [slot, fresh] = s.image_addresses.try_emplace(image.get());
        State::AddressIndex& index = slot->second;
        if (fresh) {
            for (const auto& [name, e] : image->exports) {
                if (!e.reexport) index.emplace_back(definition_of(*image, e).address, name);
            }
            std::sort(index.begin(), index.end());
        }
        AddressInfo info{image->path.string(), image->header_address, {}, 0};
        const auto above = std::upper_bound(index.begin(), index.end(), address,
                                            [](std::uintptr_t a, const auto& entry) { return a < entry.first; });
        if (above != index.begin()) {
            info.symbol = std::prev(above)->second;
            info.symbol_address = std::prev(above)->first;
        }
        return info;
    }
    if (s.indexed_hosts != s.hosts.size()) {
        s.host_addresses.clear();
        for (const HostLibrary& host : s.hosts) {
            for (const auto& [name, at] : host.symbols()) s.host_addresses.try_emplace(at, &host, name);
        }
        s.indexed_hosts = s.hosts.size();
    }
    if (const auto it = s.host_addresses.find(address); it != s.host_addresses.end()) {
        return AddressInfo{it->second.first->install_name(), 0, std::string(it->second.second), address};
    }
    return std::nullopt;
}

// Unlocked: libunwind asks on every frame, and a published image never moves or goes away.
std::optional<UnwindSections> Linker::find_unwind_sections(std::uintptr_t address) const {
    for (const auto& image : state_->images.visible()) {
        if (image->mapping.contains(address, 1)) return image->unwind;
    }
    return std::nullopt;
}

std::optional<SectionRange> Linker::find_section(std::uintptr_t header_address, std::string_view segment,
                                                 std::string_view section) const {
    for (const auto& image : state_->images.visible()) {
        if (image->header_address != header_address) continue;
        for (const macho::Segment& seg : image->image.segments) {
            for (const macho::Section& s : seg.sections) {
                if (s.segment_name != segment || s.name != section) continue;
                return SectionRange{image->mapping.live(s.address), static_cast<std::size_t>(s.size)};
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::vector<ImageInfo> Linker::images() const {
    std::vector<ImageInfo> out;
    for (const auto& image : state_->images.visible()) out.push_back(state_->info_of(*image));
    return out;
}

std::span<const UnboundImport> Linker::unbound_imports() const { return state_->unbound; }

std::span<const UnboundImport> Linker::weak_null_imports() const { return state_->weak_unresolved; }

}  // namespace nightcap::loader
