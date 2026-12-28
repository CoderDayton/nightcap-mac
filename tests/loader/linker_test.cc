// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads the Mach-O fixtures from tests/macho/fixtures into this process and
// runs them. macOS and Linux share the x86-64 SysV ABI, so they run natively.

#include "nightcap/loader/linker.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <latch>
#include <thread>

namespace nightcap::loader {
namespace {

namespace fs = std::filesystem;

#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
const fs::path kFixtureDir = NIGHTCAP_MACHO_FIXTURE_DIR;
#define NIGHTCAP_REQUIRE_FIXTURES() (void)0
#else
const fs::path kFixtureDir;
#define NIGHTCAP_REQUIRE_FIXTURES() GTEST_SKIP() << "Mach-O fixtures need clang and ld64.lld"
#endif

using MainFunction = int (*)(int, char**, char**, char**);
using AddFunction = int (*)(int, int);
using BumpFunction = int (*)();

int run_main(const Linker& linker) {
    const std::optional<std::uintptr_t> entry = linker.entry_address();
    EXPECT_TRUE(entry);
    if (!entry) return -1;
    char* argv[] = {const_cast<char*>("fixture"), nullptr};
    char* envp[] = {nullptr};
    char* apple[] = {nullptr};
    return reinterpret_cast<MainFunction>(*entry)(1, argv, envp, apple);
}

Result<void> load_and_init(Linker& linker, const fs::path& executable) {
    NIGHTCAP_TRY_VOID(linker.load_executable(executable));
    char* argv[] = {const_cast<char*>("fixture"), nullptr};
    char* envp[] = {nullptr};
    return linker.run_initializers(1, argv, envp);
}

// Per process: ctest runs these in parallel, and overwriting a file another
// test has mapped is a bus error there.
const fs::path& process_dir() {
    struct Owner {
        fs::path path = fs::path(::testing::TempDir()) / ("nightcap-linker-test-" + std::to_string(getpid()));
        ~Owner() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    };
    static const Owner owner;
    return owner.path;
}

// A copy of the fixture executable in a directory without its dylib.
fs::path lone_executable() {
    const fs::path dir = process_dir() / "nightcap-lone-fixture";
    fs::create_directories(dir);
    fs::copy_file(kFixtureDir / "fixture", dir / "fixture", fs::copy_options::overwrite_existing);
    return dir / "fixture";
}

LoadOptions stub_options() {
    LoadOptions options;
    options.unresolved = UnresolvedPolicy::kStub;
    return options;
}

bool has_unbound(const Linker& linker, std::string_view symbol) {
    const auto imports = linker.unbound_imports();
    return std::any_of(imports.begin(), imports.end(), [&](const UnboundImport& i) { return i.symbol == symbol; });
}

TEST(Linker, RunsFixtureExecutable) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
    ASSERT_TRUE(loaded) << loaded.error().message;
    EXPECT_TRUE(linker.unbound_imports().empty());

    // fixture_add(1, 2) = 1 + 2 + 42 + fixture_weak() = 47; the initializer
    // stored fixture_add(4, 4) = 52; weak_ptr() = 2. Both fixture_weak calls
    // must reach the executable's copy, which wins weak coalescing.
    EXPECT_EQ(run_main(linker), 47 + 0 + 52 + 2);
}

TEST(Linker, ReplacementsTakeImportsButNotLookups) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const AddFunction hundred = [](int, int) { return 100; };
    LoadOptions options;
    options.replacements["_fixture_add"] = reinterpret_cast<std::uintptr_t>(hundred);
    Linker linker(options);
    const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
    ASSERT_TRUE(loaded) << loaded.error().message;
    // main's own call, the initializer's, and weak_ptr().
    EXPECT_EQ(run_main(linker), 100 + 0 + 100 + 2);

    const std::optional<std::uintptr_t> add = linker.find_symbol("_fixture_add");
    ASSERT_TRUE(add);
    EXPECT_EQ(reinterpret_cast<AddFunction>(*add)(1, 1), 1 + 1 + 42 + 2);
}

TEST(Linker, LoadsDependencyThroughRpath) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> loaded = linker.load_executable(kFixtureDir / "fixture");
    ASSERT_TRUE(loaded) << loaded.error().message;

    const std::vector<ImageInfo> images = linker.images();
    ASSERT_EQ(images.size(), 2u);
    EXPECT_EQ(fs::path(images[0].path).filename(), "fixture");
    EXPECT_EQ(images[0].install_name, "");
    EXPECT_EQ(images[0].header_address, static_cast<std::uintptr_t>(0x100000000 + images[0].slide));
    EXPECT_EQ(fs::path(images[1].path).filename(), "libfixture.dylib");
    EXPECT_EQ(images[1].install_name, "@rpath/libfixture.dylib");
    EXPECT_EQ(images[1].header_address % 4096, 0u);
}

TEST(Linker, CoalescesWeakDefinitionsAcrossImages) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
    ASSERT_TRUE(loaded) << loaded.error().message;

    const std::optional<std::uintptr_t> add = linker.find_symbol("_fixture_add");
    ASSERT_TRUE(add);
    EXPECT_EQ(reinterpret_cast<AddFunction>(*add)(1, 1), 1 + 1 + 42 + 2);

    const std::optional<std::uintptr_t> weak = linker.find_symbol("_fixture_weak");
    ASSERT_TRUE(weak);
    EXPECT_EQ(reinterpret_cast<BumpFunction>(*weak)(), 2);
}

TEST(Linker, ThreadLocalsArePerThread) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
    ASSERT_TRUE(loaded) << loaded.error().message;
    const std::optional<std::uintptr_t> bump = linker.find_symbol("_fixture_tls_bump");
    ASSERT_TRUE(bump);
    const auto call = reinterpret_cast<BumpFunction>(*bump);

    EXPECT_EQ(call(), 6);
    EXPECT_EQ(call(), 7);
    int other = 0;
    std::thread([&] { other = call(); }).join();
    EXPECT_EQ(other, 6);
    EXPECT_EQ(call(), 8);
}

TEST(Linker, ThreadLocalsStartFreshInEachLinker) {
    NIGHTCAP_REQUIRE_FIXTURES();
    for (int round = 0; round < 80; ++round) {
        Linker linker;
        const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
        ASSERT_TRUE(loaded) << loaded.error().message;
        const auto call = reinterpret_cast<BumpFunction>(linker.find_symbol("_fixture_tls_bump").value());
        EXPECT_EQ(call(), 6) << "round " << round;
        EXPECT_EQ(call(), 7) << "round " << round;
    }
}

TEST(Linker, MissingLibraryFailsByDefault) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> loaded = linker.load_executable(lone_executable());
    ASSERT_FALSE(loaded);
    EXPECT_NE(loaded.error().message.find("@rpath/libfixture.dylib"), std::string::npos) << loaded.error().message;
}

TEST(Linker, StubsMissingImportsWhenAllowed) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker(stub_options());
    const Result<void> loaded = linker.load_executable(lone_executable());
    ASSERT_TRUE(loaded) << loaded.error().message;
    EXPECT_TRUE(has_unbound(linker, "_fixture_add"));
    EXPECT_TRUE(has_unbound(linker, "_fixture_value"));
    EXPECT_FALSE(has_unbound(linker, "_missing_weak"));
    for (const UnboundImport& i : linker.unbound_imports()) {
        EXPECT_EQ(i.library, "@rpath/libfixture.dylib") << i.symbol;
    }
}

TEST(LinkerDeathTest, StubReportsTheImportWhenCalled) {
    NIGHTCAP_REQUIRE_FIXTURES();
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const fs::path executable = lone_executable();
    EXPECT_DEATH(
        {
            Linker linker(stub_options());
            (void)load_and_init(linker, executable);
        },
        "unbound import _fixture_add from @rpath/libfixture.dylib");
}

// LeakSanitizer (the ASan build) catches a block left behind by a thread
// still alive when its Linker is destroyed.
TEST(Linker, FreesOtherThreadsThreadLocalsWithLinker) {
    NIGHTCAP_REQUIRE_FIXTURES();
    std::latch touched(1);
    std::latch release(1);
    std::thread worker;
    {
        Linker linker;
        const Result<void> loaded = load_and_init(linker, kFixtureDir / "fixture");
        ASSERT_TRUE(loaded) << loaded.error().message;
        const auto call = reinterpret_cast<BumpFunction>(linker.find_symbol("_fixture_tls_bump").value());
        worker = std::thread([&] {
            EXPECT_EQ(call(), 6);
            touched.count_down();
            release.wait();
        });
        touched.wait();
    }
    release.count_down();
    worker.join();
}

fs::path make_system_root(std::string_view name) {
    const fs::path root = process_dir() / std::string(name);
    fs::remove_all(root);
    fs::create_directories(root / "usr/lib");
    return root;
}

fs::path absolute_executable() {
    const fs::path dir = process_dir() / "nightcap-absolute-app";
    fs::create_directories(dir);
    fs::copy_file(kFixtureDir / "fixture_absolute", dir / "fixture_absolute", fs::copy_options::overwrite_existing);
    return dir / "fixture_absolute";
}

TEST(Linker, SystemRootProvidesAbsoluteDependency) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const fs::path root = make_system_root("nightcap-root-copy");
    fs::copy_file(kFixtureDir / "libfixture_absolute.dylib", root / "usr/lib/libfixture_absolute.dylib");
    LoadOptions options;
    options.system_root = root;
    Linker linker(options);
    const Result<void> loaded = load_and_init(linker, absolute_executable());
    ASSERT_TRUE(loaded) << loaded.error().message;
    EXPECT_EQ(run_main(linker), 47 + 0 + 52 + 2);
}

TEST(Linker, SystemRootSymlinkCannotLeaveTheRoot) {
    NIGHTCAP_REQUIRE_FIXTURES();
    const fs::path root = make_system_root("nightcap-root-symlink");
    fs::create_symlink(kFixtureDir / "libfixture_absolute.dylib", root / "usr/lib/libfixture_absolute.dylib");
    LoadOptions options;
    options.system_root = root;
    Linker linker(options);
    const Result<void> loaded = linker.load_executable(absolute_executable());
    ASSERT_FALSE(loaded);
    EXPECT_NE(loaded.error().message.find("outside the system root"), std::string::npos) << loaded.error().message;
}

int host_value = 100;
int host_add(int a, int b) { return a + b + host_value; }

TEST(Linker, HostLibrarySatisfiesDependency) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    HostLibrary host("@rpath/libfixture.dylib");
    host.define("_fixture_add", reinterpret_cast<const void*>(&host_add)).define("_fixture_value", &host_value);
    linker.add_host_library(std::move(host));
    const Result<void> loaded = load_and_init(linker, lone_executable());
    ASSERT_TRUE(loaded) << loaded.error().message;
    ASSERT_EQ(linker.images().size(), 1u);

    // host_add(1, 2) = 103; initializer stored host_add(4, 4) = 108; weak_ptr() = 2.
    EXPECT_EQ(run_main(linker), 103 + 0 + 108 + 2);
}

const fs::path kPlugins = kFixtureDir / "plugins";

TEST(LinkerRuntime, LoadsALibraryWhileTheProgramRuns) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    const Result<void> started = load_and_init(linker, kFixtureDir / "fixture");
    ASSERT_TRUE(started) << started.error().message;
    ASSERT_EQ(linker.images().size(), 2u);

    const Result<std::string> plugin = linker.load_library(kPlugins / "libplugin.dylib");
    ASSERT_TRUE(plugin) << plugin.error().message;
    EXPECT_TRUE(linker.has_library(*plugin));
    // The plugin and the dependency only its own rpath finds; libfixture is reused.
    const std::vector<ImageInfo> images = linker.images();
    ASSERT_EQ(images.size(), 4u);
    EXPECT_EQ(fs::path(images[2].path).filename(), "libplugin.dylib");
    EXPECT_EQ(fs::path(images[3].path).filename(), "libplugin_dep.dylib");

    // The initializer ran: fixture_add(1, 1) = 1 + 1 + 42 + 2, plus the dependency's 100.
    const auto value = linker.find_symbol_in(*plugin, "_plugin_value");
    ASSERT_TRUE(value);
    EXPECT_EQ(reinterpret_cast<BumpFunction>(*value)(), 146);
    // Weak definitions coalesce to the executable's copy, bound long before.
    const auto weak = linker.find_symbol_in(*plugin, "_plugin_weak");
    ASSERT_TRUE(weak);
    EXPECT_EQ(reinterpret_cast<BumpFunction>(*weak)(), 2);
    EXPECT_TRUE(linker.find_symbol("_plugin_dep_value"));

    const Result<std::string> again = linker.load_library(kPlugins / "libplugin.dylib");
    ASSERT_TRUE(again) << again.error().message;
    EXPECT_EQ(*again, *plugin);
    EXPECT_EQ(linker.images().size(), 4u);
}

TEST(LinkerRuntime, ThreadLocalsOfALaterImageArePerThread) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    ASSERT_TRUE(load_and_init(linker, kFixtureDir / "fixture"));
    // A thread that exists before the load still gets its own copy.
    std::latch loaded(1);
    int early = -1;
    std::thread before([&] {
        loaded.wait();
        if (const auto at = linker.find_symbol("_plugin_tls_bump")) early = reinterpret_cast<BumpFunction>(*at)();
    });
    const Result<std::string> plugin = linker.load_library(kPlugins / "libplugin.dylib");
    int first = -1, second = -1;
    if (const auto at = plugin ? linker.find_symbol_in(*plugin, "_plugin_tls_bump") : std::nullopt) {
        first = reinterpret_cast<BumpFunction>(*at)();
        second = reinterpret_cast<BumpFunction>(*at)();
    }
    loaded.count_down();
    before.join();
    ASSERT_TRUE(plugin) << plugin.error().message;
    EXPECT_EQ(first, 10);
    EXPECT_EQ(second, 11);
    EXPECT_EQ(early, 10);
}

TEST(LinkerRuntime, AFailedLoadLeavesNothingBehind) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    ASSERT_TRUE(load_and_init(linker, kFixtureDir / "fixture"));

    const Result<std::string> broken = linker.load_library(kPlugins / "libplugin_broken.dylib");
    ASSERT_FALSE(broken);
    EXPECT_NE(broken.error().message.find("libgone.dylib"), std::string::npos) << broken.error().message;
    EXPECT_EQ(linker.images().size(), 2u);
    EXPECT_FALSE(linker.find_symbol("_broken_value"));
    EXPECT_FALSE(linker.has_library((kPlugins / "libplugin_broken.dylib").string()));

    EXPECT_FALSE(linker.load_library(kPlugins / "missing.dylib"));
    const Result<std::string> program = linker.load_library(lone_executable());
    ASSERT_FALSE(program);
    EXPECT_NE(program.error().message.find("not a dylib or bundle"), std::string::npos) << program.error().message;
    EXPECT_EQ(linker.images().size(), 2u);
    // The program's own path is the program, as dlopen gives it on a Mac.
    EXPECT_TRUE(linker.load_library(kFixtureDir / "fixture"));

    // The linker still loads after a failure.
    const Result<std::string> plugin = linker.load_library(kPlugins / "libplugin.dylib");
    ASSERT_TRUE(plugin) << plugin.error().message;
}

TEST(LinkerRuntime, StubsImportsMissingAfterStartup) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker(stub_options());
    ASSERT_TRUE(load_and_init(linker, kFixtureDir / "fixture"));
    ASSERT_TRUE(linker.unbound_imports().empty());

    const Result<std::string> plugin = linker.load_library(kPlugins / "libplugin_unbound.dylib");
    ASSERT_TRUE(plugin) << plugin.error().message;
    EXPECT_TRUE(has_unbound(linker, "_plugin_absent"));
    EXPECT_TRUE(linker.find_symbol_in(*plugin, "_plugin_calls_absent"));
}

TEST(LinkerRuntime, LocalLibrariesStayOutOfProgramWideLookups) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    ASSERT_TRUE(load_and_init(linker, kFixtureDir / "fixture"));

    const Result<std::string> local = linker.load_library(kPlugins / "libplugin.dylib", false);
    ASSERT_TRUE(local) << local.error().message;
    EXPECT_FALSE(linker.find_symbol("_plugin_value"));
    EXPECT_FALSE(linker.find_symbol("_plugin_dep_value")) << "what it pulled in is local too";
    EXPECT_TRUE(linker.find_symbol_in(*local, "_plugin_value"));

    ASSERT_TRUE(linker.load_library(kPlugins / "libplugin.dylib", true));
    EXPECT_TRUE(linker.find_symbol("_plugin_value"));
}

TEST(LinkerRuntime, SearchGoesPastAFileItCannotLoad) {
    NIGHTCAP_REQUIRE_FIXTURES();
    // fixture's rpaths are @executable_path, then @loader_path/../lib.
    const fs::path top = process_dir() / "nightcap-search-past";
    fs::remove_all(top);
    fs::create_directories(top / "app");
    fs::create_directories(top / "lib");
    fs::copy_file(kFixtureDir / "fixture", top / "app/fixture");
    fs::copy_file(kFixtureDir / "libfixture.dylib", top / "app/libfixture.dylib");
    std::ofstream(top / "app/libplugin_dep.dylib") << "not a Mach-O file";
    fs::copy_file(kPlugins / "libplugin_dep.dylib", top / "lib/libplugin_dep.dylib");

    Linker linker;
    ASSERT_TRUE(load_and_init(linker, top / "app/fixture"));
    const Result<std::string> found = linker.load_library("@rpath/libplugin_dep.dylib");
    ASSERT_TRUE(found) << found.error().message;
    EXPECT_EQ(fs::path(*found), fs::canonical(top / "lib/libplugin_dep.dylib"));
    fs::remove_all(top);
}

TEST(LinkerRuntime, NeedsTheProgramLoadedFirst) {
    NIGHTCAP_REQUIRE_FIXTURES();
    Linker linker;
    EXPECT_FALSE(linker.load_library(kPlugins / "libplugin.dylib"));
}

}  // namespace
}  // namespace nightcap::loader
