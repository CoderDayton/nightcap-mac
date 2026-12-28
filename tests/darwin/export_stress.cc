// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls every Darwin export with generated arguments, each in its own child process, and reports what each did.
// Built with NIGHTCAP_EXPORT_STRESS=ON, meant for a sanitizer build:
//
//   export_stress <hello fixture> [--only TEXT] [--jobs N] [--seconds S] [--known FILE] > report.tsv
//
// Each row: name, argument set, outcome, detail, size_t argument count. Outcomes: returned, exited, crashed,
// sanitizer, hung. With --known,
// exits 1 when a crash, sanitizer report or hang is missing from FILE, so a new one fails the run.

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "export_stress.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/media.h"
#include "nightcap/darwin/opengl.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/usr_libs.h"
#include "nightcap/loader/linker.h"

namespace {

namespace darwin = nightcap::darwin;
namespace stress = nightcap::darwin::stress;

// Calls that act on other processes when given small numbers.
const std::set<std::string_view> kNeverCall = {"_kill", "_killpg", "_sigqueue", "_pthread_kill"};

struct Options {
    std::filesystem::path fixture;
    std::string only;
    int jobs = 8;
    int seconds = 3;
    std::filesystem::path known;
};

struct Running {
    pid_t pid;
    std::size_t index;
    stress::Args args;
    std::chrono::steady_clock::time_point started;
    std::filesystem::path output;
};

const char* args_name(stress::Args args) { return args == stress::Args::kZero ? "zero" : "small"; }

std::string read_all(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

// The first stack frame in Nightcap's own sources, else the first frame.
std::string first_frame(std::string_view log) {
    std::string first;
    std::istringstream lines{std::string(log)};
    for (std::string line; std::getline(lines, line);) {
        const auto hash = line.find_first_not_of(' ');
        if (hash == std::string::npos || line[hash] != '#') continue;
        const auto in = line.find(" in ");
        if (in == std::string::npos) continue;
        std::string frame = line.substr(in + 4);
        if (first.empty()) first = frame;
        if (frame.find("/src/darwin/") != std::string::npos || frame.find("/src/metal/") != std::string::npos) {
            const auto source = frame.rfind("/src/");
            const auto paren = frame.find('(');
            return frame.substr(0, std::min(paren, frame.find(' '))) + " " + frame.substr(source + 1);
        }
    }
    return first.substr(0, 160);
}

std::string line_after(std::string_view log, std::string_view marker) {
    const auto at = log.find(marker);
    if (at == std::string_view::npos) return {};
    const auto end = log.find('\n', at);
    return std::string(log.substr(at + marker.size(), std::min<std::size_t>(end - at - marker.size(), 120)));
}

struct Outcome {
    std::string kind;
    std::string detail;
};

Outcome classify(int status, bool timed_out, const std::string& log) {
    if (timed_out) return {"hung", ""};
    if (const auto sanitizer = log.find("ERROR: AddressSanitizer: "); sanitizer != std::string::npos) {
        std::string what = line_after(log, "ERROR: AddressSanitizer: ");
        what = what.substr(0, what.find(" on "));
        return {"sanitizer", what + " at " + first_frame(log.substr(sanitizer))};
    }
    if (const auto ub = log.find("runtime error: "); ub != std::string::npos) {
        const auto start = log.rfind('\n', ub);
        const std::string where = log.substr(start == std::string::npos ? 0 : start + 1, ub - (start + 1));
        const auto source = where.find("/src/");
        return {
            "sanitizer", "undefined: " + line_after(log, "runtime error: ") + " at " +
                             (source == std::string::npos ? where : where.substr(source + 1))};
    }
    if (WIFSIGNALED(status)) return {"crashed", std::string(strsignal(WTERMSIG(status))) + " " + first_frame(log)};
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && log.find("@@returned") != std::string::npos) {
        return {"returned", ""};
    }
    if (WIFEXITED(status)) return {"exited", std::to_string(WEXITSTATUS(status))};
    return {"crashed", "unknown status " + std::to_string(status)};
}

pid_t start_child(const stress::Export& entry, stress::Args args, const std::filesystem::path& output) {
    std::fflush(nullptr);
    const pid_t pid = fork();
    if (pid != 0) return pid;
    const int fd = ::open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        ::dup2(fd, STDOUT_FILENO);
        ::dup2(fd, STDERR_FILENO);
    }
    entry.call(entry.function, args);
    std::fflush(nullptr);
    static constexpr char kDone[] = "\n@@returned\n";
    (void)!::write(STDERR_FILENO, kDone, sizeof kDone - 1);
    _exit(0);
}

bool parse(int argc, char** argv, Options& options) {
    if (argc < 2) return false;
    options.fixture = argv[1];
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc) return false;
        const std::string_view flag = argv[i];
        if (flag == "--only") {
            options.only = argv[i + 1];
        } else if (flag == "--jobs") {
            options.jobs = std::max(1, std::atoi(argv[i + 1]));
        } else if (flag == "--seconds") {
            options.seconds = std::max(1, std::atoi(argv[i + 1]));
        } else if (flag == "--known") {
            options.known = argv[i + 1];
        } else {
            return false;
        }
    }
    return true;
}

// Rows of the known file: name<TAB>argument set<TAB>outcome. Lines starting with # are notes.
std::set<std::string> read_known(const std::filesystem::path& path) {
    std::set<std::string> known;
    if (path.empty()) return known;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string name, args, kind;
        std::getline(fields, name, '\t');
        std::getline(fields, args, '\t');
        std::getline(fields, kind, '\t');
        known.insert(name + "\t" + args + "\t" + kind);
    }
    return known;
}

bool load_runtime(const std::filesystem::path& fixture, nightcap::loader::Linker*& linker) {
    nightcap::loader::LoadOptions linker_options;
    linker_options.unbound_data = [](std::string_view symbol) { return darwin::missing_class_address(symbol); };
    darwin::attach_thread();
    linker = new nightcap::loader::Linker(linker_options);
    linker->add_host_library(darwin::make_libsystem());
    linker->add_host_library(darwin::make_libobjc());
    linker->add_host_library(darwin::make_foundation());
    linker->add_host_library(darwin::make_avfoundation());
    linker->add_host_library(darwin::make_contacts());
    linker->add_host_library(darwin::make_coreml());
    linker->add_host_library(darwin::make_usernotifications());
    linker->add_host_library(darwin::make_webkit());
    linker->add_host_library(darwin::make_forcefeedback());
    linker->add_host_library(darwin::make_metal());
    linker->add_host_library(darwin::make_corehaptics());
    linker->add_host_library(darwin::make_gamecontroller());
    linker->add_host_library(darwin::make_cfnetwork());
    linker->add_host_library(darwin::make_diskarbitration());
    linker->add_host_library(darwin::make_gss());
    linker->add_host_library(darwin::make_imageio());
    linker->add_host_library(darwin::make_libxml2());
    linker->add_host_library(darwin::make_corefoundation());
    linker->add_host_library(darwin::make_appkit());
    linker->add_host_library(darwin::make_quartzcore());
    linker->add_host_library(darwin::make_carbon());
    linker->add_host_library(darwin::make_applicationservices());
    linker->add_host_library(darwin::make_coregraphics());
    linker->add_host_library(darwin::make_colorsync());
    linker->add_host_library(darwin::make_iokit());
    linker->add_host_library(darwin::make_security());
    linker->add_host_library(darwin::make_coretext());
    linker->add_host_library(darwin::make_coreaudio());
    linker->add_host_library(darwin::make_audiotoolbox());
    linker->add_host_library(darwin::make_audiounit());
    linker->add_host_library(darwin::make_corevideo());
    linker->add_host_library(darwin::make_iosurface());
    linker->add_host_library(darwin::make_coremedia());
    linker->add_host_library(darwin::make_videotoolbox());
    linker->add_host_library(darwin::make_opengl());
    linker->add_host_library(darwin::make_systemconfiguration());
    linker->add_host_library(darwin::make_network());
    linker->add_host_library(darwin::make_uniformtypeidentifiers());
    linker->add_host_library(darwin::make_coreservices());
    linker->add_host_library(darwin::make_libbsm());
    linker->add_host_library(darwin::make_libresolv());
    linker->add_host_library(darwin::make_libiconv());
    darwin::attach_objc(*linker);
    if (const auto loaded = linker->load_executable(fixture); !loaded) {
        std::fprintf(stderr, "export_stress: cannot load %s: %s\n", fixture.c_str(), loaded.error().message.c_str());
        return false;
    }
    darwin::set_loaded_images(linker->images());
    darwin::set_linker(linker);
    char name[] = "hello";
    char* argv[] = {name, nullptr};
    char* envp[] = {nullptr};
    if (const auto ran = linker->run_initializers(1, argv, envp); !ran) {
        std::fprintf(stderr, "export_stress: initializers failed: %s\n", ran.error().message.c_str());
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (!parse(argc, argv, options)) {
        std::fprintf(stderr,
                     "usage: export_stress <hello fixture> [--only TEXT] [--jobs N] [--seconds S] [--known FILE]\n");
        return 2;
    }
    // Exports that save settings or files write under a throwaway home.
    char home_pattern[] = "/tmp/nightcap-export-stress-XXXXXX";
    if (mkdtemp(home_pattern) == nullptr) return 2;
    const std::filesystem::path home = home_pattern;
    for (const char* name : {"XDG_CONFIG_HOME", "XDG_STATE_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"}) {
        const std::filesystem::path dir = home / name;
        std::filesystem::create_directories(dir);
        setenv(name, dir.c_str(), 1);
    }
    setenv("HOME", home.c_str(), 1);
    setenv("NIGHTCAP_KEYRING", "0", 1);

    nightcap::loader::Linker* linker = nullptr;
    if (!load_runtime(options.fixture, linker)) return 2;

    const std::vector<stress::Export>& all = stress::exports();
    std::vector<std::size_t> chosen;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (kNeverCall.contains(all[i].name)) continue;
        if (!options.only.empty() && all[i].name.find(options.only) == std::string::npos) continue;
        if (!seen.insert(all[i].name).second) continue;
        chosen.push_back(i);
    }
    std::fprintf(stderr, "export_stress: %zu exports recorded, %zu to call\n", all.size(), chosen.size());

    const std::set<std::string> known = read_known(options.known);
    std::vector<std::pair<std::size_t, stress::Args>> queue;
    for (const std::size_t index : chosen) {
        queue.emplace_back(index, stress::Args::kZero);
        queue.emplace_back(index, stress::Args::kSmall);
    }
    std::map<std::string, int> totals;
    int unexpected = 0;
    std::vector<Running> running;
    std::size_t next = 0;
    int serial = 0;
    while (next < queue.size() || !running.empty()) {
        while (next < queue.size() && static_cast<int>(running.size()) < options.jobs) {
            const auto [index, args] = queue[next++];
            const std::filesystem::path output = home / ("child-" + std::to_string(serial++) + ".log");
            const pid_t pid = start_child(all[index], args, output);
            if (pid < 0) {
                std::perror("fork");
                return 2;
            }
            running.push_back({pid, index, args, std::chrono::steady_clock::now(), output});
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        for (auto it = running.begin(); it != running.end();) {
            int status = 0;
            const pid_t done = waitpid(it->pid, &status, WNOHANG);
            const bool late =
                done == 0 && std::chrono::steady_clock::now() - it->started > std::chrono::seconds(options.seconds);
            if (done == 0 && !late) {
                ++it;
                continue;
            }
            if (late) {
                kill(it->pid, SIGKILL);
                waitpid(it->pid, &status, 0);
            }
            const std::string log = read_all(it->output);
            std::filesystem::remove(it->output);
            const Outcome outcome = classify(status, late, log);
            const std::string& name = all[it->index].name;
            std::printf("%s\t%s\t%s\t%s\tsizes=%zu\n", name.c_str(), args_name(it->args), outcome.kind.c_str(),
                        outcome.detail.c_str(), all[it->index].sizes);
            ++totals[outcome.kind];
            const bool bad = outcome.kind == "crashed" || outcome.kind == "sanitizer" || outcome.kind == "hung";
            if (bad && !options.known.empty() &&
                !known.contains(name + "\t" + args_name(it->args) + "\t" + outcome.kind)) {
                std::fprintf(stderr, "export_stress: new: %s %s %s %s\n", name.c_str(), args_name(it->args),
                             outcome.kind.c_str(), outcome.detail.c_str());
                ++unexpected;
            }
            it = running.erase(it);
        }
    }
    std::fflush(stdout);
    std::fprintf(stderr, "export_stress:");
    for (const auto& [kind, count] : totals) std::fprintf(stderr, " %s=%d", kind.c_str(), count);
    std::fprintf(stderr, "\n");
    std::error_code ignored;
    std::filesystem::remove_all(home, ignored);
    return unexpected > 0 ? 1 : 0;
}
