// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// uname, passwd lookups, getrusage, gettimeofday, mach time and uuid.
// Darwin's timeval has a 32-bit tv_usec, its rusage counts ru_maxrss in
// bytes, and its passwd has pw_change, pw_class and pw_expire.

#include <pwd.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "clock.h"
#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "identity.h"
#include "registry.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
namespace {

abi::timeval to_darwin(const ::timeval& host) { return {host.tv_sec, static_cast<std::int32_t>(host.tv_usec)}; }

template <std::size_t N>
void set(char (&out)[N], const char* value) {
    std::strncpy(out, value, N - 1);
    out[N - 1] = '\0';
}

int darwin_uname(abi::utsname* out) {
    *out = {};
    set(out->sysname, "Darwin");
    gethostname(out->nodename, sizeof out->nodename - 1);
    set(out->release, identity::kRelease);
    set(out->version, identity::kKernelVersion);
    set(out->machine, identity::kMachine);
    return 0;
}

char kNoClass[] = "";

// The session's HOME, kept for the life of the process because callers hold
// pw_dir after the environment changes. Null when HOME is not absolute.
char* session_home() {
    static std::mutex mutex;
    static std::set<std::string> seen;
    const char* home = home_directory();
    if (home == nullptr || home[0] != '/') return nullptr;
    const std::lock_guard lock(mutex);
    return const_cast<char*>(seen.emplace(home).first->c_str());
}

void to_darwin(const ::passwd& host, abi::passwd& out) {
    out = {};
    out.pw_name = host.pw_name;
    out.pw_passwd = host.pw_passwd;
    out.pw_uid = host.pw_uid;
    out.pw_gid = host.pw_gid;
    out.pw_class = kNoClass;
    out.pw_gecos = host.pw_gecos;
    out.pw_dir = host.pw_dir;
    // The client finds ~/Library here, so it follows the session like our
    // Foundation does.
    if (host.pw_uid == ::getuid()) {
        if (char* home = session_home()) out.pw_dir = home;
    }
    out.pw_shell = host.pw_shell;
}

// Returns a Darwin error number; the strings live in buffer.
int darwin_getpwuid_r(unsigned uid, abi::passwd* out, char* buffer, std::size_t size, abi::passwd** found) {
    ::passwd host{};
    ::passwd* entry = nullptr;
    const int error = ::getpwuid_r(uid, &host, buffer, size, &entry);
    *found = nullptr;
    if (error != 0) return to_darwin_errno(error);
    if (entry == nullptr) return 0;
    to_darwin(host, *out);
    *found = out;
    return 0;
}

int darwin_getpwnam_r(const char* name, abi::passwd* out, char* buffer, std::size_t size, abi::passwd** found) {
    ::passwd host{};
    ::passwd* entry = nullptr;
    const int error = ::getpwnam_r(name, &host, buffer, size, &entry);
    *found = nullptr;
    if (error != 0) return to_darwin_errno(error);
    if (entry == nullptr) return 0;
    to_darwin(host, *out);
    *found = out;
    return 0;
}

abi::passwd* darwin_getpwuid(unsigned uid) {
    thread_local abi::passwd entry{};
    thread_local std::vector<char> buffer(1024);
    for (;;) {
        abi::passwd* found = nullptr;
        const int error = darwin_getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &found);
        if (error == abi::DARWIN_ERANGE && buffer.size() < (1u << 20)) {
            buffer.resize(buffer.size() * 2);
            continue;
        }
        if (error != 0) *darwin_errno_location() = error;
        return found;
    }
}

void to_darwin(const ::rusage& host, abi::rusage* out) {
    out->ru_utime = to_darwin(host.ru_utime);
    out->ru_stime = to_darwin(host.ru_stime);
    out->ru_maxrss = host.ru_maxrss * 1024;
    out->ru_ixrss = host.ru_ixrss;
    out->ru_idrss = host.ru_idrss;
    out->ru_isrss = host.ru_isrss;
    out->ru_minflt = host.ru_minflt;
    out->ru_majflt = host.ru_majflt;
    out->ru_nswap = host.ru_nswap;
    out->ru_inblock = host.ru_inblock;
    out->ru_oublock = host.ru_oublock;
    out->ru_msgsnd = host.ru_msgsnd;
    out->ru_msgrcv = host.ru_msgrcv;
    out->ru_nsignals = host.ru_nsignals;
    out->ru_nvcsw = host.ru_nvcsw;
    out->ru_nivcsw = host.ru_nivcsw;
}

int darwin_getrusage(int who, abi::rusage* out) {
    if (who != RUSAGE_SELF && who != RUSAGE_CHILDREN) return darwin_error(abi::DARWIN_EINVAL);
    if (out == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    ::rusage host{};
    errno = 0;
    if (::getrusage(who, &host) != 0) {
        store_host_errno();
        return -1;
    }
    to_darwin(host, out);
    return 0;
}

// Same encoding on both; only the signal numbers inside differ. Darwin marks
// a continued child as stopped by SIGCONT.
int status_to_darwin(int status) {
    if (WIFEXITED(status)) return status & 0xff00;
    if (WIFSIGNALED(status)) {
        const int sig = generated::signal_to_darwin(WTERMSIG(status), WTERMSIG(status));
        return sig | (WCOREDUMP(status) ? 0x80 : 0);
    }
    if (WIFSTOPPED(status)) return generated::signal_to_darwin(WSTOPSIG(status), WSTOPSIG(status)) << 8 | 0x7f;
    if (WIFCONTINUED(status)) return abi::DARWIN_SIGCONT << 8 | 0x7f;
    return status;
}

int darwin_wait4(pid_t pid, int* status, int options, abi::rusage* usage) {
    ::rusage host{};
    int host_status = 0;
    errno = 0;
    const pid_t result = ::wait4(pid, &host_status, generated::wait_to_host(options), usage ? &host : nullptr);
    if (result < 0) {
        store_host_errno();
        return -1;
    }
    if (result > 0) {
        if (status != nullptr) *status = status_to_darwin(host_status);
        if (usage != nullptr) to_darwin(host, usage);
    }
    return result;
}

int darwin_waitpid(pid_t pid, int* status, int options) { return darwin_wait4(pid, status, options, nullptr); }

int darwin_system(const char* command) {
    errno = 0;
    const int result = ::system(command);
    if (result == -1) store_host_errno();
    return command == nullptr || result == -1 ? result : status_to_darwin(result);
}

// struct timezone has the same layout on both.
int darwin_gettimeofday(abi::timeval* out, struct timezone* zone) {
    ::timeval host{};
    ::gettimeofday(&host, zone);
    if (out != nullptr) *out = to_darwin(host);
    return 0;
}

std::uint64_t nanoseconds(clockid_t clock) {
    timespec now{};
    clock_gettime(clock, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1'000'000'000u + static_cast<std::uint64_t>(now.tv_nsec);
}

std::uint64_t mach_absolute_time() { return nanoseconds(kUptimeClock); }

struct Timebase {
    std::uint32_t numer, denom;
};

int mach_timebase_info(Timebase* out) {
    *out = {1, 1};
    return 0;  // KERN_SUCCESS
}

std::uint64_t clock_gettime_nsec_np(int clock) {
    const int host = generated::clock_to_host(clock, -1);
    if (host < 0) {
        darwin_error(abi::DARWIN_EINVAL);
        return 0;
    }
    return nanoseconds(host);
}

void random_bytes(void* out, std::size_t size) {
    auto* bytes = static_cast<unsigned char*>(out);
    while (size > 0) {
        const ssize_t got = getrandom(bytes, size, 0);
        if (got < 0) {
            if (errno == EINTR) continue;
            std::abort();
        }
        bytes += got;
        size -= static_cast<std::size_t>(got);
    }
}

// A random (version 4) UUID, as Darwin's uuid_generate gives.
void uuid_generate(unsigned char* out) {
    random_bytes(out, 16);
    out[6] = static_cast<unsigned char>((out[6] & 0x0f) | 0x40);
    out[8] = static_cast<unsigned char>((out[8] & 0x3f) | 0x80);
}

void srandomdev() {
    unsigned seed = 0;
    random_bytes(&seed, sizeof seed);
    ::srandom(seed);
}

// The wait bounds Darwin's wait for the kernel to learn the UUID. Here it is
// known at once or never, and never fails as a wait that ran out.
int darwin_gethostuuid(unsigned char* out, const abi::timespec*) {
    if (out == nullptr) return darwin_error(abi::DARWIN_EFAULT);
    const std::optional<identity::Uuid> uuid = identity::host_uuid();
    if (!uuid) return darwin_error(abi::DARWIN_EWOULDBLOCK);
    std::memcpy(out, uuid->data(), uuid->size());
    return 0;
}

}  // namespace

void register_system(loader::HostLibrary& library) {
    define(library, "_uname", &darwin_uname);
    define(library, "_getpwuid", &darwin_getpwuid);
    define(library, "_getpwuid_r", &darwin_getpwuid_r);
    define(library, "_getpwnam_r", &darwin_getpwnam_r);
    define(library, "_wait4", &darwin_wait4);
    define(library, "_waitpid", &darwin_waitpid);
    define(library, "_system", &darwin_system);
    define(library, "_getrusage", &darwin_getrusage);
    define(library, "_gettimeofday", &darwin_gettimeofday);
    define(library, "_mach_absolute_time", &mach_absolute_time);
    define(library, "_mach_timebase_info", &mach_timebase_info);
    define(library, "_clock_gettime_nsec_np", &clock_gettime_nsec_np);
    define(library, "_uuid_generate", &uuid_generate);
    define(library, "_srandomdev", &srandomdev);
    define(library, "_gethostuuid", &darwin_gethostuuid);
}

}  // namespace nightcap::darwin
