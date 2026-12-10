// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/instance/instance_lock.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"
#include "release_key.h"
#include "update/core/run_update.h"
#include "update/io/file_lock.h"
#include "update/nightcap/product.h"
#include "update/roblox/provider.h"
#include "update/roblox/studio_product.h"

extern char** environ;

#ifndef NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST
#define NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST ""
#endif
#ifndef NIGHTCAP_DEFAULT_SYSTEM_ROOT
#define NIGHTCAP_DEFAULT_SYSTEM_ROOT ""
#endif
#ifndef NIGHTCAP_DEFAULT_RUNTIME
#define NIGHTCAP_DEFAULT_RUNTIME ""
#endif

namespace {

using nightcap::update::Path;

constexpr char kUsage[] =
    "usage: nightcap-updater COMMAND [OPTIONS]\n"
    "  update [--startup-preflight] [--no-latest-check] [--skip-canary] [--automatic]\n"
    "  update --product nightcap\n"
    "  check-latest\n"
    "  check-latest --product nightcap [--force]\n"
    "  update|check-latest|verify-current --product studio\n"
    "  assess [--offline]   prints <state> <installed> <newest> [rejected] [stale] [size=<bytes>]\n"
    "  verify-current\n"
    "  status\n"
    "  rollback\n"
    "  prepare-client OUTPUT ZIP CLIENT_VERSION\n";

int UsageError(const std::string& what) {
    std::fprintf(stderr, "[native-updater] %s\n%s", what.c_str(), kUsage);
    return 2;
}

int Failure(const std::string& message) {
    std::fprintf(stderr, "[native-updater] %s\n", message.c_str());
    return 1;
}

bool IsRegularFile(const Path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
}

nightcap::update::RobloxEnvironment ResolveEnvironment() {
    const nightcap::runtime::ProcessEnvironment process;
    const nightcap::runtime::Paths paths = nightcap::runtime::Paths::FromEnvironment(process);
    nightcap::update::RobloxEnvironment env;
    env.config_file = paths.config_file();
    env.data_root = paths.data_root();
    env.cache_root = paths.cache_root();
    env.state_root = paths.state_root();

    std::error_code error;
    const Path executable = std::filesystem::read_symlink("/proc/self/exe", error);
    const Path dir = executable.parent_path();
    const std::string leaf = dir.filename().string();
    const std::string parent_leaf = dir.parent_path().filename().string();
    const bool private_dir =
        leaf == "nightcap" && (parent_leaf == "lib" || parent_leaf == "lib64" || parent_leaf == "libexec");
    const Path prefix = private_dir ? dir.parent_path().parent_path() : dir.parent_path();

    if (const auto set = process.Get("NIGHTCAP_UPDATE_COMPATIBILITY_PATH"); set && !set->empty()) {
        env.catalog_path = *set;
    } else {
        for (const Path& candidate :
             {prefix / "share" / "nightcap" / "metadata" / "roblox_compatibility.json",
              prefix / "metadata" / "roblox_compatibility.json"}) {
            if (IsRegularFile(candidate)) {
                env.catalog_path = candidate;
                break;
            }
        }
        if (env.catalog_path.empty()) env.catalog_path = NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST;
    }

    if (const auto set = process.Get("NIGHTCAP_SYSTEM_ROOT"); set && !set->empty()) {
        env.system_root = *set;
    } else if (const Path installed = nightcap::runtime::InstalledSystemRoot(); !installed.empty()) {
        env.system_root = installed;
    } else {
        env.system_root = NIGHTCAP_DEFAULT_SYSTEM_ROOT;
    }

    if (const auto set = process.Get("NIGHTCAP_UPDATE_CANARY_BIN"); set && !set->empty()) {
        env.canary_launcher = *set;
    } else if (private_dir && IsRegularFile(prefix / "bin" / "nightcap")) {
        env.canary_launcher = prefix / "bin" / "nightcap";
    } else if (IsRegularFile(dir / "nightcap")) {
        env.canary_launcher = dir / "nightcap";
    } else {
        env.canary_launcher = NIGHTCAP_DEFAULT_RUNTIME;
    }

    if (const auto set = process.Get("NIGHTCAP_UPDATE_RUNTIME_BINARY"); set && !set->empty()) {
        env.runtime_binary = *set;
    } else {
        env.runtime_binary = env.canary_launcher;
    }
    return env;
}

// Waits for `argv` with this process's terminal and session, so pkexec can reach the desktop's agent.
nightcap::Result<int> RunProgram(const std::vector<std::string>& argv) {
    std::vector<char*> args;
    for (const std::string& arg : argv) args.push_back(const_cast<char*>(arg.c_str()));
    args.push_back(nullptr);
    pid_t pid = -1;
    if (const int error = posix_spawnp(&pid, args[0], nullptr, nullptr, args.data(), environ); error != 0) {
        return nightcap::fail("cannot run " + argv[0] + ": " + nightcap::update::StrError(error));
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return nightcap::fail("cannot wait for " + argv[0] + ": " + nightcap::update::StrError(errno));
    }
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return WEXITSTATUS(status);
}

nightcap::update::NightcapEnvironment NightcapSetup() {
    const nightcap::runtime::ProcessEnvironment process;
    const nightcap::runtime::Paths paths = nightcap::runtime::Paths::FromEnvironment(process);
    nightcap::update::NightcapEnvironment env;
    env.config_file = paths.config_file();
    env.data_root = paths.data_root();
    env.running_version = nightcap::runtime::CurrentBuildInfo().version;
    env.public_key_pem = kReleasePublicKey;
    env.method = nightcap::update::DetectInstallMethod(nightcap::update::SystemInstallProbe());
    env.run = RunProgram;
    return env;
}

int RunNightcapUpdate() {
    nightcap::update::NightcapEnvironment env = NightcapSetup();
    nightcap::update::RunServices services;
    services.progress = nightcap::update::Progress::FromEnvironment();
    services.cache_dir =
        nightcap::runtime::Paths::FromEnvironment(nightcap::runtime::ProcessEnvironment()).cache_root() / "update";
    nightcap::update::NightcapProduct product(std::move(env));
    const nightcap::update::RunOutcome outcome =
        nightcap::update::RunUpdate(product, nightcap::update::RunOptions{}, services);
    if (outcome.exit_code != 0) return outcome.exit_code;
    // Exit 0 means a newer Nightcap is in place; "newest release" and "another update is running" are not that.
    if (!product.Updated(outcome)) return Failure(outcome.message.empty() ? "nothing was installed" : outcome.message);
    std::printf("%s\n", outcome.message.c_str());
    return 0;
}

int CheckNightcap(bool force) {
    nightcap::update::NightcapProduct product(NightcapSetup());
    auto status = product.Check(force);
    if (!status) return Failure(status.error().message);
    std::fputs(nightcap::update::DumpJson(status->ToJson()).c_str(), stdout);
    return 0;
}

enum class ProductChoice { kRoblox, kNightcap, kStudio };

// Strips "--product NAME" from `args`; Roblox when it isn't there.
ProductChoice TakeProduct(std::vector<std::string>& args, std::string& error) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] != "--product") continue;
        const std::string name = i + 1 < args.size() ? args[i + 1] : std::string();
        if (name != "nightcap" && name != "roblox" && name != "studio") {
            error = "--product takes nightcap, roblox or studio";
            return ProductChoice::kRoblox;
        }
        args.erase(args.begin() + static_cast<std::ptrdiff_t>(i), args.begin() + static_cast<std::ptrdiff_t>(i) + 2);
        return name == "nightcap" ? ProductChoice::kNightcap
               : name == "studio" ? ProductChoice::kStudio
                                  : ProductChoice::kRoblox;
    }
    return ProductChoice::kRoblox;
}

nightcap::update::StudioProduct StudioSetup() {
    const nightcap::runtime::Paths paths =
        nightcap::runtime::Paths::FromEnvironment(nightcap::runtime::ProcessEnvironment());
    nightcap::update::StudioEnvironment env;
    env.config_file = paths.config_file();
    env.data_root = paths.data_root() / "studio";
    env.digest_cache = paths.cache_root() / "update" / "digests";
    // The lock a running Studio holds under nightcap's state folder.
    env.in_use = [lock = paths.state_root() / "studio" / "instance.lock"] {
        const nightcap::Result<bool> held = nightcap::instance::lock_held(lock);
        return !held || *held;
    };
    return nightcap::update::StudioProduct(std::move(env));
}

int RunStudio(const std::string& command) {
    nightcap::update::StudioProduct product = StudioSetup();
    if (command == "update") {
        nightcap::update::RunServices services;
        services.progress = nightcap::update::Progress::FromEnvironment();
        services.cache_dir =
            nightcap::runtime::Paths::FromEnvironment(nightcap::runtime::ProcessEnvironment()).cache_root() / "update";
        const nightcap::update::RunOutcome outcome =
            nightcap::update::RunUpdate(product, nightcap::update::RunOptions{}, services);
        if (outcome.exit_code == 0 && !outcome.active_payload_id.empty()) {
            std::printf("%s\n", outcome.active_payload_id.c_str());
        }
        return outcome.exit_code;
    }
    if (command == "check-latest") {
        auto latest = nightcap::update::DiscoverRelease(nightcap::update::kStudioClient);
        if (!latest) return Failure(latest.error().message);
        std::printf("%s %s\n", latest->version_name.c_str(), latest->client_version.c_str());
        return 0;
    }
    auto current = product.VerifyCurrent(product.OpenStore(std::chrono::seconds(30)));
    if (!current) return Failure(current.error().message);
    std::printf("%s\n", current->payload_id.c_str());
    return 0;
}

int RunUpdateCommand(const std::vector<std::string>& args) {
    nightcap::update::RunOptions options;
    for (const std::string& arg : args) {
        if (arg == "--force-run-latest") {
            std::fputs("[native-updater] --force-run-latest is no longer supported\n", stderr);
            return 2;
        }
        if (arg == "--startup-preflight") {
            options.startup_preflight = true;
        } else if (arg == "--no-latest-check") {
            options.no_latest_check = true;
        } else if (arg == "--skip-canary") {
            options.skip_canary = true;
        } else if (arg == "--automatic") {
            options.automatic = true;
        } else {
            return UsageError("unknown option: " + arg);
        }
    }
    nightcap::update::RobloxEnvironment env = ResolveEnvironment();
    nightcap::update::RunServices services;
    services.progress = nightcap::update::Progress::FromEnvironment();
    services.cache_dir = env.cache_root / "update";
    nightcap::update::RobloxProduct product(std::move(env));
    const nightcap::update::RunOutcome outcome = nightcap::update::RunUpdate(product, options, services);
    if (outcome.exit_code == 0 && !outcome.active_payload_id.empty()) {
        std::printf("%s\n", outcome.active_payload_id.c_str());
    }
    return outcome.exit_code;
}

int Run(int argc, char** argv) {
    if (argc < 2) return UsageError("a command is required");
    const std::string command = argv[1];
    std::vector<std::string> args(argv + 2, argv + argc);
    std::string product_error;
    const bool takes_product = command == "update" || command == "check-latest" || command == "verify-current";
    const ProductChoice chosen = takes_product ? TakeProduct(args, product_error) : ProductChoice::kRoblox;
    if (!product_error.empty()) return UsageError(product_error);
    if (chosen == ProductChoice::kStudio) {
        if (!args.empty()) return UsageError("unknown option: " + args.front());
        return RunStudio(command);
    }
    if (chosen == ProductChoice::kNightcap) {
        if (command == "verify-current") return UsageError("verify-current takes --product roblox or studio");
        if (command == "update") {
            if (!args.empty()) return UsageError("unknown option: " + args.front());
            return RunNightcapUpdate();
        }
        if (command == "check-latest") {
            const bool force = args.size() == 1 && args.front() == "--force";
            if (!args.empty() && !force) return UsageError("unknown option: " + args.front());
            return CheckNightcap(force);
        }
    }
    if (command == "update") return RunUpdateCommand(args);

    constexpr auto kLockWait = std::chrono::seconds(30);
    if (command == "assess") {
        const bool offline = args.size() == 1 && args.front() == "--offline";
        if (!args.empty() && !offline) return UsageError("unknown option: " + args.front());
        nightcap::update::RobloxProduct product(ResolveEnvironment());
        // Never waits for the store: a download running in the launcher doesn't hold it up.
        auto assessed = product.Assess(product.OpenStore(std::chrono::milliseconds(0)), !offline);
        if (!assessed) return Failure(assessed.error().message);
        const auto shown = [](const std::string& name) { return name.empty() ? std::string("-") : name; };
        const std::string size =
            assessed->download_size ? " size=" + std::to_string(*assessed->download_size) : std::string();
        std::printf("%s %s %s%s%s%s\n", std::string(nightcap::update::StateName(assessed->state)).c_str(),
                    shown(assessed->installed).c_str(), shown(assessed->newest).c_str(),
                    assessed->newest_rejected ? " rejected" : "", assessed->stale ? " stale" : "", size.c_str());
        return 0;
    }
    if (command == "check-latest" || command == "verify-current" || command == "status" || command == "rollback") {
        if (!args.empty()) return UsageError("unknown option: " + args.front());
        nightcap::update::RobloxProduct product(ResolveEnvironment());
        if (command == "check-latest") {
            auto latest = product.CheckLatest();
            if (!latest) return Failure(latest.error().message);
            std::printf("%s %s\n", latest->version_name.c_str(), latest->client_version.c_str());
            return 0;
        }
        nightcap::update::Store store = product.OpenStore(kLockWait);
        if (command == "verify-current") {
            auto current = product.VerifyCurrent(store);
            if (!current) return Failure(current.error().message);
            std::printf("%s\n", current->payload_id.c_str());
            return 0;
        }
        if (command == "status") {
            auto status = product.Status(store);
            if (!status) return Failure(status.error().message);
            std::fputs(nightcap::update::DumpJson(*status).c_str(), stdout);
            return 0;
        }
        if (auto made = nightcap::update::MakeDirectories(product.StoreRoot(), 0700); !made) {
            return Failure(made.error().message);
        }
        auto lock = nightcap::update::AcquireFileLock(product.StoreRoot() / ".native-update.lock", kLockWait);
        if (!lock) return Failure(lock.error().message);
        auto restored = product.Rollback(store);
        if (!restored) return Failure(restored.error().message);
        std::printf("%s\n", restored->payload_id.c_str());
        return 0;
    }
    if (command == "prepare-client") {
        if (args.size() != 3) return UsageError("prepare-client needs OUTPUT ZIP CLIENT_VERSION");
        nightcap::update::RobloxProduct product(ResolveEnvironment());
        auto prepared = product.PrepareClient(args[0], args[1], args[2]);
        if (!prepared) return Failure(prepared.error().message);
        std::printf("%s\n", prepared->c_str());
        return 0;
    }
    return UsageError("unknown command: " + command);
}

}  // namespace

int main(int argc, char** argv) { return Run(argc, argv); }
