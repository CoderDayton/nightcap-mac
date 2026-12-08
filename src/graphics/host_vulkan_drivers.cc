// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/host_vulkan_drivers.h"

#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string_view>
#include <thread>

#include <nlohmann/json.hpp>

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;

constexpr auto kCheckDeadline = std::chrono::seconds(5);
constexpr int kExitLoads = 20;
constexpr int kExitFails = 21;
constexpr int kMaxMissing = 64;

#if defined(__x86_64__)
#define NIGHTCAP_LIBRARY_TRIPLET "x86_64-linux-gnu"
constexpr std::uint16_t kElfMachine = EM_X86_64;
#elif defined(__aarch64__)
#define NIGHTCAP_LIBRARY_TRIPLET "aarch64-linux-gnu"
constexpr std::uint16_t kElfMachine = EM_AARCH64;
#else
#error "unsupported architecture"
#endif

constexpr const char* kStandardDirectories[] = {
    "/lib64", "/usr/lib64", "/lib/" NIGHTCAP_LIBRARY_TRIPLET, "/usr/lib/" NIGHTCAP_LIBRARY_TRIPLET, "/lib", "/usr/lib",
};

std::string Env(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
}

void AddOnce(std::vector<fs::path>& list, fs::path path) {
    if (std::find(list.begin(), list.end(), path) == list.end()) list.push_back(std::move(path));
}

std::vector<std::string> SplitColons(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t colon = text.find(':');
        if (colon != 0) out.emplace_back(text.substr(0, colon));
        if (colon == std::string_view::npos) break;
        text.remove_prefix(colon + 1);
    }
    return out;
}

// ldconfig's format: folders split by whitespace, commas or colons; include globs are relative to the file.
void ReadLdSoConf(const fs::path& file, int depth, std::vector<fs::path>& out) {
    if (depth > 8) return;
    std::ifstream input(file);
    std::string line;
    while (std::getline(input, line)) {
        line.erase(std::min(line.find('#'), line.size()));
        std::replace_if(line.begin(), line.end(), [](char c) { return c == ',' || c == ':' || c == '\t'; }, ' ');
        std::istringstream words(line);
        std::string word;
        if (!(words >> word) || word == "hwcap") continue;
        if (word != "include") {
            do {
                if (word.front() == '/') AddOnce(out, word);
            } while (words >> word);
            continue;
        }
        while (words >> word) {
            const fs::path pattern = word.front() == '/' ? fs::path(word) : file.parent_path() / word;
            glob_t matches{};
            if (glob(pattern.c_str(), 0, nullptr, &matches) == 0) {
                for (std::size_t i = 0; i < matches.gl_pathc; ++i) ReadLdSoConf(matches.gl_pathv[i], depth + 1, out);
            }
            globfree(&matches);
        }
    }
}

// A 32-bit driver's manifest sits beside the 64-bit one; this process could never load it.
bool MatchesThisProcess(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    unsigned char header[20] = {};
    if (!input.read(reinterpret_cast<char*>(header), sizeof header)) return false;
    const auto machine = static_cast<std::uint16_t>(header[18] | (header[19] << 8));
    return std::memcmp(header, ELFMAG, SELFMAG) == 0 && header[EI_CLASS] == ELFCLASS64 &&
           header[EI_DATA] == ELFDATA2LSB && machine == kElfMachine;
}

// glibc names a DT_NEEDED entry no search path holds as "<name>: cannot open shared object file: ...".
std::string MissingName(std::string_view error) {
    const std::size_t end = error.find(": cannot open shared object file");
    if (end == std::string_view::npos || error.substr(0, end).find('/') != std::string_view::npos) return {};
    return std::string(error.substr(0, end));
}

std::string FindIn(const std::string& name, const std::vector<fs::path>& directories) {
    for (const fs::path& directory : directories) {
        const fs::path path = directory / name;
        std::error_code error;
        if (fs::is_regular_file(path, error) && MatchesThisProcess(path)) return path.string();
    }
    return {};
}

void AddManifests(const fs::path& entry, std::vector<fs::path>& out) {
    std::error_code error;
    if (fs::is_directory(entry, error)) {
        std::vector<fs::path> found;
        for (const fs::directory_entry& file : fs::directory_iterator(entry, error)) {
            if (file.path().extension() == ".json") found.push_back(file.path());
        }
        std::sort(found.begin(), found.end());
        for (fs::path& path : found) AddOnce(out, std::move(path));
    } else if (fs::is_regular_file(entry, error)) {
        AddOnce(out, entry);
    }
}

void WriteAll(int fd, const std::string& text) {
    for (std::size_t written = 0; written < text.size();) {
        const ssize_t count = write(fd, text.data() + written, text.size() - written);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return;
        written += static_cast<std::size_t>(count);
    }
}

// In the child: loads the driver, loading each library the linker can't find from `directories` first.
// Writes "L" and the preloads, or "F" and dlerror's text, one per line.
int CheckInChild(const std::string& library, const std::vector<fs::path>& directories, int output) {
    std::vector<std::string> pending{library};
    std::vector<std::string> preloads;
    std::vector<std::string> looked_up;
    std::string failure = "too many missing libraries";
    for (int step = 0; step < kMaxMissing && !pending.empty(); ++step) {
        const std::string target = pending.back();
        if (dlopen(target.c_str(), RTLD_NOW | RTLD_LOCAL) != nullptr) {
            pending.pop_back();
            if (!pending.empty()) preloads.push_back(target);
            continue;
        }
        const char* raw = dlerror();
        failure = raw != nullptr ? raw : "dlopen failed";
        const std::string missing = MissingName(failure);
        if (missing.empty() || std::find(looked_up.begin(), looked_up.end(), missing) != looked_up.end()) break;
        looked_up.push_back(missing);
        const std::string found = FindIn(missing, directories);
        if (found.empty()) break;
        pending.push_back(found);
    }
    std::string message = pending.empty() ? "L\n" : "F\n" + failure + "\n";
    if (pending.empty()) {
        for (const std::string& preload : preloads) message += preload + "\n";
    }
    WriteAll(output, message);
    return pending.empty() ? kExitLoads : kExitFails;
}

// False when the child overran the deadline; it is then killed and reaped, never left behind.
bool WaitWithDeadline(pid_t child, int& status) {
    const auto deadline = std::chrono::steady_clock::now() + kCheckDeadline;
    for (;;) {
        const pid_t waited = waitpid(child, &status, WNOHANG);
        if (waited > 0) return true;
        if (waited < 0 && errno != EINTR) break;
        if (std::chrono::steady_clock::now() >= deadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    kill(child, SIGKILL);
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return false;
}

std::string ReadAvailable(int fd) {
    // Non-blocking: a process the driver started may still hold the write end.
    fcntl(fd, F_SETFL, O_NONBLOCK);
    std::string out;
    char buffer[4096];
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof buffer);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return out;
        out.append(buffer, static_cast<std::size_t>(count));
    }
}

}  // namespace

std::vector<fs::path> HostLibraryDirectories(const fs::path& ld_so_conf) {
    std::vector<fs::path> directories;
    ReadLdSoConf(ld_so_conf, 0, directories);
    for (const char* directory : kStandardDirectories) AddOnce(directories, directory);
    return directories;
}

std::vector<fs::path> VulkanDriverManifests() {
    std::vector<fs::path> manifests;
    std::string pinned = Env("VK_DRIVER_FILES");
    if (pinned.empty()) pinned = Env("VK_ICD_FILENAMES");
    if (!pinned.empty()) {
        for (const std::string& entry : SplitColons(pinned)) AddManifests(entry, manifests);
        return manifests;
    }
    const std::string home = Env("HOME");
    std::string config_home = Env("XDG_CONFIG_HOME");
    if (config_home.empty() && !home.empty()) config_home = home + "/.config";
    std::string config_dirs = Env("XDG_CONFIG_DIRS");
    if (config_dirs.empty()) config_dirs = "/etc/xdg";
    std::string data_home = Env("XDG_DATA_HOME");
    if (data_home.empty() && !home.empty()) data_home = home + "/.local/share";
    std::string data_dirs = Env("XDG_DATA_DIRS");
    if (data_dirs.empty()) data_dirs = "/usr/local/share:/usr/share";

    std::vector<std::string> roots;
    if (!config_home.empty()) roots.push_back(config_home);
    for (std::string& root : SplitColons(config_dirs)) roots.push_back(std::move(root));
    roots.emplace_back("/etc");
    if (!data_home.empty()) roots.push_back(data_home);
    for (std::string& root : SplitColons(data_dirs)) roots.push_back(std::move(root));
    for (const std::string& root : roots) AddManifests(fs::path(root) / "vulkan" / "icd.d", manifests);
    for (const std::string& entry : SplitColons(Env("VK_ADD_DRIVER_FILES"))) AddManifests(entry, manifests);
    return manifests;
}

std::string VulkanDriverLibrary(const fs::path& manifest) {
    std::ifstream input(manifest);
    if (!input) return {};
    const nlohmann::json json = nlohmann::json::parse(input, nullptr, false);
    if (!json.is_object()) return {};
    const auto icd = json.find("ICD");
    if (icd == json.end() || !icd->is_object()) return {};
    const auto path = icd->find("library_path");
    if (path == icd->end() || !path->is_string()) return {};
    const std::string library = path->get<std::string>();
    if (library.empty() || library.front() == '/' || library.find('/') == std::string::npos) return library;
    return (manifest.parent_path() / library).string();
}

DriverCheck CheckVulkanDriver(const std::string& library, const std::vector<fs::path>& directories) {
    DriverCheck check;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return check;
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child < 0) {
        close(fds[0]);
        close(fds[1]);
        return check;
    }
    if (child == 0) {
        close(fds[0]);
        const int null_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (null_fd >= 0) {
            dup2(null_fd, STDOUT_FILENO);
            dup2(null_fd, STDERR_FILENO);
        }
        _exit(CheckInChild(library, directories, fds[1]));
    }
    close(fds[1]);
    int status = 0;
    const bool exited = WaitWithDeadline(child, status);
    const std::string output = ReadAvailable(fds[0]);
    close(fds[0]);
    if (!exited || !WIFEXITED(status)) return check;
    std::istringstream lines(output);
    std::string line;
    std::getline(lines, line);
    if (WEXITSTATUS(status) == kExitLoads && line == "L") {
        check.outcome = DriverCheck::Outcome::kLoads;
        while (std::getline(lines, line)) {
            if (!line.empty()) check.preloads.push_back(line);
        }
    } else if (WEXITSTATUS(status) == kExitFails && line == "F") {
        check.outcome = DriverCheck::Outcome::kFails;
        std::getline(lines, check.error);
    }
    return check;
}

int PreloadVulkanDriverDependencies(const std::vector<fs::path>& manifests, const std::vector<fs::path>& directories) {
    int loaded = 0;
    for (const fs::path& manifest : manifests) {
        const std::string library = VulkanDriverLibrary(manifest);
        if (library.empty()) continue;
        std::error_code error;
        if (library.front() == '/' && fs::exists(library, error) && !MatchesThisProcess(library)) continue;
        const DriverCheck check = CheckVulkanDriver(library, directories);
        switch (check.outcome) {
        case DriverCheck::Outcome::kUnknown:
            std::fprintf(stderr, "  [vulkan] could not check host driver %s\n", library.c_str());
            continue;
        case DriverCheck::Outcome::kFails:
            std::fprintf(stderr, "  [vulkan] host driver %s cannot load: %s\n", library.c_str(), check.error.c_str());
            continue;
        case DriverCheck::Outcome::kLoads: break;
        }
        for (const std::string& preload : check.preloads) {
            if (dlopen(preload.c_str(), RTLD_NOW | RTLD_LOCAL) == nullptr) {
                const char* reason = dlerror();
                std::fprintf(stderr, "  [vulkan] cannot load host %s: %s\n", preload.c_str(),
                             reason != nullptr ? reason : "");
                break;
            }
            std::fprintf(stderr, "  [vulkan] loaded host %s for %s\n", preload.c_str(), library.c_str());
            ++loaded;
        }
    }
    return loaded;
}

void PrepareHostVulkanDrivers() {
    static std::once_flag once;
    std::call_once(once, [] {
        // The host's own linker finds every dependency through ld.so.cache; only the AppImage's does not.
        if (Env("SHARUN_DIR").empty()) return;
        const auto started = std::chrono::steady_clock::now();
        const std::vector<fs::path> manifests = VulkanDriverManifests();
        const int loaded = PreloadVulkanDriverDependencies(manifests, HostLibraryDirectories("/etc/ld.so.conf"));
        const auto spent =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        std::fprintf(stderr, "  [vulkan] host driver check: %zu drivers, %d libraries loaded, %lld ms\n",
                     manifests.size(), loaded, static_cast<long long>(spent));
    });
}

}  // namespace nightcap::graphics
