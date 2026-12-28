// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// posix_spawn. Darwin's posix_spawnattr_t and posix_spawn_file_actions_t are
// pointers to objects that init allocates; ours hold the Darwin settings and
// become host objects at each spawn. A Mach-O target is launched through the
// runner command set by set_spawn_runner; with none set it fails with ENOEXEC.

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "mach/ipc_link.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/instance/instance_dir.h"
#include "open_flags.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

struct FileAction {
    enum class Kind { Open, Close, Dup2, Inherit } kind;
    int fd;
    int source = -1;
    int flags = 0;
    unsigned mode = 0;
    std::string path;
};

struct FileActions {
    std::vector<FileAction> list;
};

struct Attributes {
    std::int16_t flags = 0;
    std::uint32_t sigdefault = 0;
    std::uint32_t sigmask = 0;
    int group = 0;
};

constexpr int kSupportedFlags = abi::DARWIN_POSIX_SPAWN_RESETIDS | abi::DARWIN_POSIX_SPAWN_SETPGROUP |
                                abi::DARWIN_POSIX_SPAWN_SETSIGDEF | abi::DARWIN_POSIX_SPAWN_SETSIGMASK |
                                abi::DARWIN_POSIX_SPAWN_SETSID | abi::DARWIN_POSIX_SPAWN_CLOEXEC_DEFAULT;
// Private Darwin bits (ASLR, nano allocator, data exec) that mean nothing here.
constexpr int kIgnoredFlags = 0x0100 | 0x0200 | 0x2000 | 0x8000;

sigset_t host_sigset(std::uint32_t darwin) {
    sigset_t host;
    sigemptyset(&host);
    for (int sig = 1; sig < abi::DARWIN_NSIG; ++sig) {
        const int h = generated::signal_to_host(sig, -1);
        if (h > 0 && (darwin & (1u << (sig - 1)))) sigaddset(&host, h);
    }
    return host;
}

bool valid_fd(int fd) {
    rlimit limit{};
    if (::getrlimit(RLIMIT_NOFILE, &limit) != 0) return fd >= 0;
    return fd >= 0 && static_cast<rlim_t>(fd) < limit.rlim_cur;
}

int attr_init(Attributes** attr) {
    *attr = new (std::nothrow) Attributes{};
    return *attr == nullptr ? abi::DARWIN_ENOMEM : 0;
}

int attr_destroy(Attributes** attr) {
    if (attr == nullptr || *attr == nullptr) return abi::DARWIN_EINVAL;
    delete *attr;
    *attr = nullptr;
    return 0;
}

int attr_setflags(Attributes** attr, std::int16_t flags) {
    if (attr == nullptr || *attr == nullptr) return abi::DARWIN_EINVAL;
    (*attr)->flags = flags;
    return 0;
}

int attr_setsigdefault(Attributes** attr, const std::uint32_t* set) {
    if (attr == nullptr || *attr == nullptr || set == nullptr) return abi::DARWIN_EINVAL;
    (*attr)->sigdefault = *set;
    return 0;
}

int attr_setsigmask(Attributes** attr, const std::uint32_t* set) {
    if (attr == nullptr || *attr == nullptr || set == nullptr) return abi::DARWIN_EINVAL;
    (*attr)->sigmask = *set;
    return 0;
}

int attr_setpgroup(Attributes** attr, int group) {
    if (attr == nullptr || *attr == nullptr) return abi::DARWIN_EINVAL;
    (*attr)->group = group;
    return 0;
}

int actions_init(FileActions** actions) {
    *actions = new (std::nothrow) FileActions{};
    return *actions == nullptr ? abi::DARWIN_ENOMEM : 0;
}

int actions_destroy(FileActions** actions) {
    if (actions == nullptr || *actions == nullptr) return abi::DARWIN_EINVAL;
    delete *actions;
    *actions = nullptr;
    return 0;
}

int add_action(FileActions** actions, FileAction action) {
    if (actions == nullptr || *actions == nullptr) return abi::DARWIN_EINVAL;
    if (!valid_fd(action.fd) || (action.kind == FileAction::Kind::Dup2 && !valid_fd(action.source))) {
        return abi::DARWIN_EBADF;
    }
    try {
        (*actions)->list.push_back(std::move(action));
    } catch (const std::bad_alloc&) {
        return abi::DARWIN_ENOMEM;
    }
    return 0;
}

int actions_addclose(FileActions** actions, int fd) {
    return add_action(actions, {.kind = FileAction::Kind::Close, .fd = fd, .path = {}});
}

int actions_adddup2(FileActions** actions, int fd, int target) {
    return add_action(actions, {.kind = FileAction::Kind::Dup2, .fd = target, .source = fd, .path = {}});
}

int actions_addinherit(FileActions** actions, int fd) {
    return add_action(actions, {.kind = FileAction::Kind::Inherit, .fd = fd, .path = {}});
}

int actions_addopen(FileActions** actions, int fd, const char* path, int flags, unsigned mode) {
    if (path == nullptr) return abi::DARWIN_EINVAL;
    if (std::char_traits<char>::length(path) >= 1024) return abi::DARWIN_ENAMETOOLONG;
    FileAction action{.kind = FileAction::Kind::Open, .fd = fd, .path = {}};
    action.flags = host_open_flags(flags);
    action.mode = mode & 0xffff;  // Darwin's mode_t is 16 bits
    try {
        action.path = path;
    } catch (const std::bad_alloc&) {
        return abi::DARWIN_ENOMEM;
    }
    return add_action(actions, std::move(action));
}

class HostSpawn {
public:
    HostSpawn() {
        posix_spawnattr_init(&attr_);
        posix_spawn_file_actions_init(&actions_);
    }
    ~HostSpawn() {
        posix_spawn_file_actions_destroy(&actions_);
        posix_spawnattr_destroy(&attr_);
    }
    HostSpawn(const HostSpawn&) = delete;
    HostSpawn& operator=(const HostSpawn&) = delete;

    // Returns 0 or a host error number.
    int build(const Attributes& attr, const FileActions* actions, int shared) {
        short flags = 0;
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_RESETIDS) flags |= POSIX_SPAWN_RESETIDS;
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_SETPGROUP) flags |= POSIX_SPAWN_SETPGROUP;
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_SETSID) flags |= POSIX_SPAWN_SETSID;
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_SETSIGDEF) {
            flags |= POSIX_SPAWN_SETSIGDEF;
            const sigset_t set = host_sigset(attr.sigdefault);
            if (const int error = posix_spawnattr_setsigdefault(&attr_, &set)) return error;
        }
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_SETSIGMASK) {
            flags |= POSIX_SPAWN_SETSIGMASK;
            const sigset_t set = host_sigset(attr.sigmask);
            if (const int error = posix_spawnattr_setsigmask(&attr_, &set)) return error;
        }
        if (const int error = posix_spawnattr_setpgroup(&attr_, attr.group)) return error;
        if (const int error = posix_spawnattr_setflags(&attr_, flags)) return error;

        std::set<int> kept;
        if (shared >= 0) {
            if (const int error = posix_spawn_file_actions_adddup2(&actions_, shared, shared)) return error;
            kept.insert(shared);
        }
        if (actions != nullptr) {
            for (const FileAction& action : actions->list) {
                int error = 0;
                switch (action.kind) {
                case FileAction::Kind::Open:
                    error = posix_spawn_file_actions_addopen(&actions_, action.fd, action.path.c_str(), action.flags,
                                                             action.mode);
                    kept.insert(action.fd);
                    break;
                case FileAction::Kind::Close:
                    error = posix_spawn_file_actions_addclose(&actions_, action.fd);
                    kept.erase(action.fd);
                    break;
                case FileAction::Kind::Dup2:
                    error = posix_spawn_file_actions_adddup2(&actions_, action.source, action.fd);
                    kept.insert(action.fd);
                    break;
                case FileAction::Kind::Inherit:
                    // dup2 onto itself clears FD_CLOEXEC in glibc, as addinherit_np does.
                    error = posix_spawn_file_actions_adddup2(&actions_, action.fd, action.fd);
                    kept.insert(action.fd);
                    break;
                }
                if (error != 0) return error;
            }
        }
        // POSIX_SPAWN_CLOEXEC_DEFAULT: only descriptors the actions name survive.
        // glibc's close action ignores descriptors that aren't open.
        if (attr.flags & abi::DARWIN_POSIX_SPAWN_CLOEXEC_DEFAULT) {
            const int top = kept.empty() ? -1 : *kept.rbegin();
            for (int fd = 0; fd < top; ++fd) {
                if (kept.contains(fd)) continue;
                if (const int error = posix_spawn_file_actions_addclose(&actions_, fd)) return error;
            }
            if (const int error = posix_spawn_file_actions_addclosefrom_np(&actions_, top + 1)) return error;
        }
        return 0;
    }

    posix_spawnattr_t attr_;
    posix_spawn_file_actions_t actions_;
};

std::vector<std::string>& runner_command() {
    static std::vector<std::string> command;
    return command;
}

struct SharedDescriptor {
    std::string program;
    std::string variable;
    int descriptor = -1;
};

SharedDescriptor& shared_descriptor() {
    static SharedDescriptor shared;
    return shared;
}

int descriptor_for(const std::string& program) {
    const SharedDescriptor& shared = shared_descriptor();
    const bool named = std::string_view(program).substr(program.rfind('/') + 1) == shared.program;
    return named ? shared.descriptor : -1;
}

bool is_macho_file(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    unsigned char magic[4] = {};
    const bool read_all = ::read(fd, magic, sizeof magic) == static_cast<ssize_t>(sizeof magic);
    ::close(fd);
    if (!read_all) return false;
    const bool thin = magic[0] == 0xcf && magic[1] == 0xfa && magic[2] == 0xed && magic[3] == 0xfe;
    const bool fat = magic[0] == 0xca && magic[1] == 0xfe && magic[2] == 0xba && magic[3] == 0xbe;
    return thin || fat;
}

// The file posix_spawnp would run: the name as given when it has a slash,
// else the first executable on PATH.
std::string resolve_program(const char* file, bool search) {
    const std::string name = file;
    if (!search || name.find('/') != std::string::npos) return name;
    const char* path_env = std::getenv("PATH");
    std::string dirs = path_env != nullptr ? path_env : "/usr/bin:/bin";
    for (std::size_t begin = 0; begin <= dirs.size();) {
        std::size_t end = dirs.find(':', begin);
        if (end == std::string::npos) end = dirs.size();
        const std::string candidate = (end > begin ? dirs.substr(begin, end - begin) : std::string(".")) + "/" + name;
        if (::access(candidate.c_str(), X_OK) == 0) return candidate;
        begin = end + 1;
    }
    return name;
}

// A helper run through the runner belongs to this session: its environment, or
// ours when it passes none as Crashpad does, plus the instance folder it links by.
std::vector<char*> helper_environment(char* const envp[], int shared, std::array<std::string, 2>& added) {
    const std::string prefix = std::string(instance::kInstanceDirVariable) + "=";
    std::vector<char*> out;
    bool has = false;
    for (char* const* entry = envp != nullptr ? envp : environ; *entry != nullptr; ++entry) {
        has = has || std::string_view(*entry).starts_with(prefix);
        out.push_back(*entry);
    }
    if (!has && !ipc::link::instance_dir().empty()) {
        added[0] = prefix + ipc::link::instance_dir();
        out.push_back(added[0].data());
    }
    if (shared >= 0) {
        added[1] = shared_descriptor().variable + "=" + std::to_string(shared);
        out.push_back(added[1].data());
    }
    out.push_back(nullptr);
    return out;
}

int spawn(pid_t* pid, const char* path, FileActions* const* actions, Attributes* const* attr, char* const argv[],
          char* const envp[], bool search) {
    if ((actions != nullptr && *actions == nullptr) || (attr != nullptr && *attr == nullptr)) {
        return abi::DARWIN_EINVAL;
    }
    const Attributes settings = attr != nullptr ? **attr : Attributes{};
    if (settings.flags & ~(kSupportedFlags | kIgnoredFlags)) return abi::DARWIN_ENOTSUP;
    const std::string program = resolve_program(path, search);
    const bool helper = !runner_command().empty() && is_macho_file(program);
    const int shared = helper ? descriptor_for(program) : -1;
    HostSpawn host;
    if (const int error = host.build(settings, actions != nullptr ? *actions : nullptr, shared)) {
        return to_darwin_errno(error);
    }
    pid_t child = 0;
    int error;
    if (helper) {
        std::vector<std::string> words = runner_command();
        words.push_back(program);
        std::vector<char*> wrapped;
        for (std::string& word : words) wrapped.push_back(word.data());
        for (std::size_t i = 1; argv != nullptr && argv[i] != nullptr; ++i) wrapped.push_back(argv[i]);
        wrapped.push_back(nullptr);
        std::array<std::string, 2> added;
        std::vector<char*> environment = helper_environment(envp, shared, added);
        ipc::link::start_hub();
        error = ::posix_spawn(&child, words.front().c_str(), &host.actions_, &host.attr_, wrapped.data(),
                              environment.data());
    } else {
        error = search ? ::posix_spawnp(&child, path, &host.actions_, &host.attr_, argv, envp)
                       : ::posix_spawn(&child, path, &host.actions_, &host.attr_, argv, envp);
    }
    if (error != 0) return to_darwin_errno(error);
    if (pid != nullptr) *pid = child;
    return 0;
}

int darwin_posix_spawn(pid_t* pid, const char* path, FileActions* const* actions, Attributes* const* attr,
                       char* const argv[], char* const envp[]) {
    return spawn(pid, path, actions, attr, argv, envp, false);
}

int darwin_posix_spawnp(pid_t* pid, const char* file, FileActions* const* actions, Attributes* const* attr,
                        char* const argv[], char* const envp[]) {
    return spawn(pid, file, actions, attr, argv, envp, true);
}

}  // namespace

void set_spawn_runner(std::vector<std::string> command) { runner_command() = std::move(command); }

void set_spawn_descriptor(std::string program, std::string variable, int descriptor) {
    shared_descriptor() = {std::move(program), std::move(variable), descriptor};
}

int spawn_process(const SpawnRequest& request, pid_t* pid) {
    std::string program = resolve_program(request.program.c_str(), request.search_path);
    // Nightcap installs Studio's updates; Studio's own installer would replace files Nightcap manages.
    if (program.ends_with("/RobloxStudioInstaller")) return EPERM;
    const bool helper = !runner_command().empty() && is_macho_file(program);
    std::vector<std::string> words = helper ? runner_command() : std::vector<std::string>{};
    words.push_back(program);
    for (std::size_t i = 1; i < request.arguments.size(); ++i) words.push_back(request.arguments[i]);
    std::vector<char*> argv;
    for (std::string& word : words) argv.push_back(word.data());
    argv.push_back(nullptr);
    std::vector<std::string> env_copy = request.environment;
    std::vector<char*> envp;
    for (std::string& word : env_copy) envp.push_back(word.data());
    envp.push_back(nullptr);
    std::array<std::string, 2> added;
    const int shared = helper ? descriptor_for(program) : -1;
    if (helper) {
        envp = helper_environment(request.environment.empty() ? nullptr : envp.data(), shared, added);
        ipc::link::start_hub();
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    const int fds[3] = {request.input_fd, request.output_fd, request.error_fd};
    for (int target = 0; target < 3; ++target) {
        if (fds[target] >= 0) posix_spawn_file_actions_adddup2(&actions, fds[target], target);
    }
    if (shared >= 0) posix_spawn_file_actions_adddup2(&actions, shared, shared);
    if (!request.directory.empty()) posix_spawn_file_actions_addchdir_np(&actions, request.directory.c_str());
    const int error = ::posix_spawn(&*pid, words.front().c_str(), &actions, nullptr, argv.data(),
                                    request.environment.empty() && !helper ? environ : envp.data());
    posix_spawn_file_actions_destroy(&actions);
    return error;
}

void register_spawn(loader::HostLibrary& library) {
    define(library, "_posix_spawn", &darwin_posix_spawn);
    define(library, "_posix_spawnp", &darwin_posix_spawnp);
    define(library, "_posix_spawnattr_init", &attr_init);
    define(library, "_posix_spawnattr_destroy", &attr_destroy);
    define(library, "_posix_spawnattr_setflags", &attr_setflags);
    define(library, "_posix_spawnattr_setsigdefault", &attr_setsigdefault);
    define(library, "_posix_spawnattr_setsigmask", &attr_setsigmask);
    define(library, "_posix_spawnattr_setpgroup", &attr_setpgroup);
    define(library, "_posix_spawn_file_actions_init", &actions_init);
    define(library, "_posix_spawn_file_actions_destroy", &actions_destroy);
    define(library, "_posix_spawn_file_actions_addclose", &actions_addclose);
    define(library, "_posix_spawn_file_actions_adddup2", &actions_adddup2);
    define(library, "_posix_spawn_file_actions_addinherit_np", &actions_addinherit);
    define(library, "_posix_spawn_file_actions_addopen", &actions_addopen);
}

}  // namespace nightcap::darwin
