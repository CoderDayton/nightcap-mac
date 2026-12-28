// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <net/if.h>
#include <pwd.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "darwin/generated/abi.h"
#include "darwin/libsystem/identity.h"
#include "nightcap/darwin/core_pinning.h"
#include "probe_image.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

std::string read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::int64_t host_ns(clockid_t clock) {
    timespec now{};
    clock_gettime(clock, &now);
    return now.tv_sec * 1'000'000'000LL + now.tv_nsec;
}

class DarwinSystem : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("system_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    // These return Darwin's errno, or 0.
    static int by_name(const char* name, void* out, std::size_t* size) {
        return fn<int (*)(const char*, void*, std::size_t*)>("_probe_sysctlbyname")(name, out, size);
    }

    static int by_mib(std::vector<int> mib, void* out, std::size_t* size, void* in = nullptr, std::size_t in_size = 0) {
        return fn<int (*)(int*, unsigned, void*, std::size_t*, void*, std::size_t)>("_probe_sysctl")(
            mib.data(), static_cast<unsigned>(mib.size()), out, size, in, in_size);
    }

    template <typename T>
    static T number(const char* name) {
        T value{};
        std::size_t size = sizeof value;
        EXPECT_EQ(by_name(name, &value, &size), 0) << name;
        EXPECT_EQ(size, sizeof value) << name;
        return value;
    }

    static std::string text(const char* name) {
        std::size_t size = 0;
        EXPECT_EQ(by_name(name, nullptr, &size), 0) << name;
        std::string value(size, '\0');
        EXPECT_EQ(by_name(name, value.data(), &size), 0) << name;
        EXPECT_EQ(size, value.size()) << name << " counts its NUL";
        return value.c_str();
    }

    template <typename T>
    static std::vector<T> table(std::vector<int> mib) {
        std::size_t size = 0;
        EXPECT_EQ(by_mib(mib, nullptr, &size), 0);
        std::vector<T> rows(size / sizeof(T) + 1);
        size = rows.size() * sizeof(T);
        EXPECT_EQ(by_mib(mib, rows.data(), &size), 0);
        rows.resize(size / sizeof(T));
        return rows;
    }

    static std::string executable() { return linker_->images().front().path; }

    static loader::Linker* linker_;
};

loader::Linker* DarwinSystem::linker_ = nullptr;

TEST_F(DarwinSystem, HardwareComesFromTheHost) {
    const int logical = number<int>("hw.logicalcpu");
    EXPECT_EQ(number<int>("hw.ncpu"), sysconf(_SC_NPROCESSORS_CONF));
    EXPECT_EQ(logical, sysconf(_SC_NPROCESSORS_ONLN));
    const int physical = number<int>("hw.physicalcpu");
    EXPECT_GE(physical, 1);
    EXPECT_LE(physical, logical);
    EXPECT_GE(number<int>("hw.packages"), 1);
    EXPECT_EQ(number<std::uint64_t>("hw.memsize"),
              static_cast<std::uint64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE)));
    EXPECT_EQ(number<std::int64_t>("hw.pagesize"), sysconf(_SC_PAGESIZE));
    EXPECT_GT(number<std::uint64_t>("hw.cpufrequency"), 0u);
    EXPECT_EQ(number<int>("hw.cputype"), abi::DARWIN_CPU_TYPE_X86_64);
    EXPECT_EQ(number<int>("hw.cpu64bit_capable"), 1);
    EXPECT_EQ(number<int>("hw.optional.x86_64"), 1);
    EXPECT_EQ(number<int>("hw.optional.sse4_1"), __builtin_cpu_supports("sse4.1") ? 1 : 0);
    EXPECT_EQ(number<int>("hw.optional.avx2_0"), __builtin_cpu_supports("avx2") ? 1 : 0);
    EXPECT_EQ(number<int>("machdep.cpu.logical_per_package") * number<int>("hw.packages"), logical);
    EXPECT_EQ(text("hw.machine"), "x86_64");
    EXPECT_FALSE(text("hw.model").empty());
    EXPECT_FALSE(text("machdep.cpu.brand_string").empty());
    // Crashpad's system snapshot: leaf 1's ECX is the high half, so SSE4.1 (ECX bit 19) is bit 51.
    EXPECT_GT(number<int>("machdep.cpu.family"), 0);
    EXPECT_EQ((number<std::uint64_t>("machdep.cpu.feature_bits") >> 51) & 1,
              __builtin_cpu_supports("sse4.1") ? 1u : 0u);
    EXPECT_NE(number<std::uint64_t>("machdep.cpu.extfeature_bits"), 0u);
    number<int>("machdep.cpu.model");
    number<int>("machdep.cpu.stepping");
}

// performance.cpu_cores: the client sizes its thread pools from these, so each says the limit.
TEST_F(DarwinSystem, ACpuLimitIsTheCountTheClientIsTold) {
    struct Clear {
        ~Clear() { SetReportedCpuLimit(0); }
    } clear;
    const auto conf = fn<long (*)(int)>("_probe_sysconf");
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    EXPECT_EQ(conf(abi::DARWIN__SC_NPROCESSORS_ONLN), online);

    SetReportedCpuLimit(1);
    for (const char* name :
         {"hw.ncpu", "hw.activecpu", "hw.logicalcpu", "hw.logicalcpu_max", "hw.physicalcpu", "hw.physicalcpu_max",
          "machdep.cpu.core_count", "machdep.cpu.thread_count"}) {
        EXPECT_EQ(number<int>(name), 1) << name;
    }
    EXPECT_EQ(conf(abi::DARWIN__SC_NPROCESSORS_ONLN), 1);
    EXPECT_EQ(conf(abi::DARWIN__SC_NPROCESSORS_CONF), 1);
    EXPECT_EQ(conf(abi::DARWIN__SC_PAGESIZE), sysconf(_SC_PAGESIZE));

    SetReportedCpuLimit(0);
    EXPECT_EQ(number<int>("hw.logicalcpu"), online);
    EXPECT_EQ(conf(abi::DARWIN__SC_NPROCESSORS_ONLN), online);
}

TEST_F(DarwinSystem, NumberedNamesUseTheirOwnSizes) {
    int ncpu = 0;
    std::size_t size = sizeof ncpu;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, abi::DARWIN_HW_NCPU}, &ncpu, &size), 0);
    EXPECT_EQ(ncpu, sysconf(_SC_NPROCESSORS_CONF));
    // hw.pagesize is a quad by name and an int by number.
    int page = 0;
    size = sizeof page;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, abi::DARWIN_HW_PAGESIZE}, &page, &size), 0);
    EXPECT_EQ(size, sizeof page);
    EXPECT_EQ(page, sysconf(_SC_PAGESIZE));
    std::uint64_t memsize = 0;
    size = sizeof memsize;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, abi::DARWIN_HW_MEMSIZE}, &memsize, &size), 0);
    EXPECT_EQ(memsize, number<std::uint64_t>("hw.memsize"));
    unsigned frequency = 0;
    size = sizeof frequency;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, abi::DARWIN_HW_CPU_FREQ}, &frequency, &size), 0);
    EXPECT_EQ(size, sizeof frequency);
    EXPECT_GT(frequency, 0u);
}

TEST_F(DarwinSystem, ReportsAnIntelMac) {
    EXPECT_EQ(text("kern.ostype"), "Darwin");
    const std::string product = text("kern.osproductversion");
    ASSERT_FALSE(product.empty());
    EXPECT_TRUE(product[0] >= '1' && product[0] <= '9') << product;
    EXPECT_FALSE(text("kern.osversion").empty());

    abi::utsname names{};
    ASSERT_EQ(fn<int (*)(void*)>("_probe_uname")(&names), 0);
    EXPECT_STREQ(names.sysname, "Darwin");
    EXPECT_STREQ(names.machine, "x86_64");
    EXPECT_EQ(names.release, text("kern.osrelease"));
    EXPECT_EQ(names.version, text("kern.version"));
    char host[256] = {};
    gethostname(host, sizeof host);
    EXPECT_STREQ(names.nodename, host);
    EXPECT_EQ(text("kern.hostname"), host);

    // Native, not under Rosetta, and no Arm features.
    int value = 0;
    std::size_t size = sizeof value;
    EXPECT_EQ(by_name("sysctl.proc_translated", &value, &size), abi::DARWIN_ENOENT);
    EXPECT_EQ(by_name("hw.optional.arm.FEAT_FP16", &value, &size), abi::DARWIN_ENOENT);
}

TEST_F(DarwinSystem, SysctlFollowsDarwinBufferRules) {
    std::size_t size = 0;
    EXPECT_EQ(by_name("kern.ostype", nullptr, &size), 0);
    EXPECT_EQ(size, 7u);
    char small[3] = {'x', 'x', 'x'};
    size = sizeof small;
    EXPECT_EQ(by_name("kern.ostype", small, &size), abi::DARWIN_ENOMEM);
    EXPECT_EQ(std::string(small, 3), "xxx") << "a short buffer gets nothing";
    EXPECT_EQ(size, 0u);

    // Tables fill whole rows, then report ENOMEM with the bytes written.
    abi::kinfo_proc one[1];
    size = sizeof one;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROC, abi::DARWIN_KERN_PROC_ALL}, one, &size),
              abi::DARWIN_ENOMEM);
    EXPECT_EQ(size, sizeof one);

    int value = 4;
    size = sizeof value;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, abi::DARWIN_HW_NCPU}, nullptr, &size, &value, sizeof value),
              abi::DARWIN_EPERM);
    EXPECT_EQ(by_name("kern.nightcap", &value, &size), abi::DARWIN_ENOENT);
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_HW, 9999}, &value, &size), abi::DARWIN_ENOENT);
    EXPECT_EQ(by_mib({}, &value, &size), abi::DARWIN_EINVAL);

    abi::timeval boot{};
    size = sizeof boot;
    ASSERT_EQ(by_mib({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_BOOTTIME}, &boot, &size), 0);
    const std::int64_t expected = (host_ns(CLOCK_REALTIME) - host_ns(CLOCK_BOOTTIME)) / 1'000'000'000;
    EXPECT_NEAR(static_cast<double>(boot.tv_sec), static_cast<double>(expected), 2.0);
}

TEST_F(DarwinSystem, ProcessTableComesFromProc) {
    const int pid = getpid();
    const auto self =
        table<abi::kinfo_proc>({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROC, abi::DARWIN_KERN_PROC_PID, pid});
    ASSERT_EQ(self.size(), 1u);
    EXPECT_EQ(self[0].kp_proc.p_pid, pid);
    EXPECT_EQ(self[0].kp_proc.p_flag, abi::DARWIN_P_LP64) << "64-bit, never traced";
    EXPECT_EQ(self[0].kp_eproc.e_ppid, getppid());
    EXPECT_EQ(self[0].kp_eproc.e_ucred.cr_uid, geteuid());
    const std::string base = std::filesystem::path(executable()).filename().string();
    EXPECT_EQ(self[0].kp_proc.p_comm, base.substr(0, abi::DARWIN_MAXCOMLEN)) << "named after the Mach-O file";

    const auto missing =
        table<abi::kinfo_proc>({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROC, abi::DARWIN_KERN_PROC_PID, 0x7ffffff0});
    EXPECT_TRUE(missing.empty()) << "a missing pid is an empty answer, not an error";

    const auto all = table<abi::kinfo_proc>({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROC, abi::DARWIN_KERN_PROC_ALL});
    EXPECT_TRUE(std::any_of(all.begin(), all.end(), [&](const abi::kinfo_proc& p) { return p.kp_proc.p_pid == pid; }));
    const auto all4 =
        table<abi::kinfo_proc>({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROC, abi::DARWIN_KERN_PROC_ALL, 0});
    EXPECT_TRUE(std::any_of(all4.begin(), all4.end(), [&](const abi::kinfo_proc& p) { return p.kp_proc.p_pid == pid; }))
        << "the four-name form with a trailing 0";

    const auto args = table<char>({abi::DARWIN_CTL_KERN, abi::DARWIN_KERN_PROCARGS2, pid});
    ASSERT_GT(args.size(), sizeof(int));
    int argc = 0;
    std::memcpy(&argc, args.data(), sizeof argc);
    const std::string cmdline = read_file("/proc/self/cmdline");
    EXPECT_EQ(argc, std::count(cmdline.begin(), cmdline.end(), '\0'));
    EXPECT_EQ(std::string(args.data() + sizeof argc), executable());
}

TEST_F(DarwinSystem, KnowsItsOwnExecutable) {
    const std::string path = executable();
    const auto get = fn<int (*)(char*, unsigned*)>("_probe_executable_path");
    char one = 'x';
    unsigned size = 1;
    EXPECT_EQ(get(&one, &size), -1);
    EXPECT_EQ(size, path.size() + 1) << "a short buffer learns the size it needs";
    std::string out(size, 'x');
    EXPECT_EQ(get(out.data(), &size), 0);
    EXPECT_EQ(out.c_str(), path);

    const unsigned count = fn<unsigned (*)()>("_probe_image_count")();
    EXPECT_EQ(count, linker_->images().size());
    const auto name = fn<const char* (*)(unsigned)>("_probe_image_name");
    ASSERT_NE(name(0), nullptr);
    EXPECT_EQ(name(0), path);
    EXPECT_EQ(name(count), nullptr);

    const auto header = fn<const void* (*)(unsigned)>("_probe_image_header");
    ASSERT_EQ(reinterpret_cast<std::uintptr_t>(header(0)), linker_->images().front().header_address);
    std::uint32_t magic = 0;
    std::memcpy(&magic, header(0), sizeof magic);
    EXPECT_EQ(magic, 0xfeedfacfu);
    EXPECT_EQ(header(count), nullptr);
}

struct HostRoute {
    std::string interface;
    unsigned flags;
};

std::vector<HostRoute> host_ipv4_routes() {
    std::istringstream table(read_file("/proc/net/route"));
    std::string line;
    std::getline(table, line);
    std::vector<HostRoute> routes;
    while (std::getline(table, line)) {
        std::istringstream fields(line);
        HostRoute route;
        std::string destination, gateway;
        fields >> route.interface >> destination >> gateway >> std::hex >> route.flags;
        if (fields && (route.flags & abi::DARWIN_RTF_UP) != 0) routes.push_back(route);
    }
    return routes;
}

TEST_F(DarwinSystem, RoutesComeFromTheHost) {
    // The client's query for the default route's interface.
    const std::vector<int> mib = {abi::DARWIN_CTL_NET, abi::DARWIN_PF_ROUTE,     0,
                                  abi::DARWIN_AF_INET, abi::DARWIN_NET_RT_FLAGS, abi::DARWIN_RTF_GATEWAY};
    const std::vector<char> dump = table<char>(mib);
    std::vector<unsigned> indexes;
    for (std::size_t at = 0; at < dump.size();) {
        abi::rt_msghdr header{};
        ASSERT_GE(dump.size() - at, sizeof header);
        std::memcpy(&header, dump.data() + at, sizeof header);
        ASSERT_GE(header.rtm_msglen, sizeof header + 2 * sizeof(abi::sockaddr_in));
        ASSERT_LE(header.rtm_msglen, dump.size() - at);
        EXPECT_EQ(header.rtm_version, abi::DARWIN_RTM_VERSION);
        EXPECT_EQ(header.rtm_type, abi::DARWIN_RTM_GET);
        EXPECT_NE(header.rtm_flags & abi::DARWIN_RTF_GATEWAY, 0);
        EXPECT_NE(header.rtm_addrs & abi::DARWIN_RTA_GATEWAY, 0);
        abi::sockaddr_in destination{};
        std::memcpy(&destination, dump.data() + at + sizeof header, sizeof destination);
        EXPECT_EQ(destination.sin_len, sizeof destination);
        EXPECT_EQ(destination.sin_family, abi::DARWIN_AF_INET);
        indexes.push_back(header.rtm_index);
        at += header.rtm_msglen;
    }
    std::vector<unsigned> expected;
    for (const HostRoute& route : host_ipv4_routes()) {
        if ((route.flags & abi::DARWIN_RTF_GATEWAY) != 0) expected.push_back(if_nametoindex(route.interface.c_str()));
    }
    std::sort(indexes.begin(), indexes.end());
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(indexes, expected);

    std::size_t size = 0;
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_NET, abi::DARWIN_PF_ROUTE, 0, 0, abi::DARWIN_NET_RT_DUMP, 0}, nullptr, &size), 0);
    EXPECT_GE(size, dump.size()) << "every family and route is at least the gateway routes";
    EXPECT_EQ(by_mib({abi::DARWIN_CTL_NET, abi::DARWIN_PF_ROUTE, 0, 0, 99, 0}, nullptr, &size), abi::DARWIN_EINVAL);
    int value = 0;
    EXPECT_EQ(by_mib(mib, nullptr, &size, &value, sizeof value), abi::DARWIN_EPERM);
}

TEST(DarwinIdentity, HmacSha256MatchesRfc4231) {
    const std::string key = "Jefe", message = "what do ya want for nothing?";
    const auto digest = identity::hmac_sha256({reinterpret_cast<const std::uint8_t*>(key.data()), key.size()},
                                              {reinterpret_cast<const std::uint8_t*>(message.data()), message.size()});
    const std::uint8_t expected[32] = {0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24,
                                       0x26, 0x08, 0x95, 0x75, 0xc7, 0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27,
                                       0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43};
    EXPECT_EQ(std::memcmp(digest.data(), expected, sizeof expected), 0);
}

TEST_F(DarwinSystem, HostUuidIsStableAndNotTheMachineId) {
    std::string machine_id = read_file("/etc/machine-id");
    if (machine_id.size() < 32) GTEST_SKIP() << "no /etc/machine-id";
    const auto get = fn<int (*)(unsigned char*)>("_probe_gethostuuid");
    identity::Uuid first{}, second{};
    ASSERT_EQ(get(first.data()), 0);
    ASSERT_EQ(get(second.data()), 0);
    EXPECT_EQ(first, second);
    EXPECT_EQ(first, identity::host_uuid());
    EXPECT_EQ(first[6] >> 4, 4) << "version 4";
    EXPECT_EQ(first[8] >> 6, 2) << "RFC 4122 variant";
    char hex[33] = {};
    for (std::size_t i = 0; i < first.size(); ++i) std::snprintf(hex + 2 * i, 3, "%02x", first[i]);
    EXPECT_NE(machine_id.substr(0, 32), hex) << "the raw machine ID never leaves the host";
    EXPECT_EQ(get(nullptr), abi::DARWIN_EFAULT);
}

TEST_F(DarwinSystem, ListsOpenFileDescriptors) {
    int fds[2];
    ASSERT_EQ(pipe(fds), 0);
    const auto list = fn<int (*)(int, int, void*, int, int*)>("_probe_proc_pidinfo");
    int error = 0;
    std::vector<abi::proc_fdinfo> rows(4096);
    const int bytes = list(getpid(), abi::DARWIN_PROC_PIDLISTFDS, rows.data(),
                           static_cast<int>(rows.size() * sizeof(abi::proc_fdinfo)), &error);
    ASSERT_GT(bytes, 0) << error;
    EXPECT_EQ(bytes % static_cast<int>(sizeof(abi::proc_fdinfo)), 0);
    rows.resize(static_cast<std::size_t>(bytes) / sizeof(abi::proc_fdinfo));
    const auto pipe_row =
        std::find_if(rows.begin(), rows.end(), [&](const abi::proc_fdinfo& r) { return r.proc_fd == fds[0]; });
    ASSERT_NE(pipe_row, rows.end());
    EXPECT_EQ(pipe_row->proc_fdtype, static_cast<std::uint32_t>(abi::DARWIN_PROX_FDTYPE_PIPE));
    EXPECT_GE(list(getpid(), abi::DARWIN_PROC_PIDLISTFDS, nullptr, 0, &error), bytes)
        << "a null buffer asks for the size";
    EXPECT_EQ(list(0x7ffffff0, abi::DARWIN_PROC_PIDLISTFDS, rows.data(), 4096, &error), 0);
    EXPECT_EQ(error, abi::DARWIN_ESRCH);
    close(fds[0]);
    close(fds[1]);
}

// The client finds ~/Library through getpwuid; a session with its own HOME,
// such as the updater's test launch, must keep the client's files there.
TEST_F(DarwinSystem, CurrentUsersHomeFollowsTheEnvironment) {
    const passwd* host = getpwuid(getuid());
    ASSERT_NE(host, nullptr);
    const std::string host_dir = host->pw_dir;
    const char* old_home = std::getenv("HOME");
    const std::string saved = old_home != nullptr ? old_home : "";
    const auto lookup = fn<abi::passwd* (*)(unsigned)>("_probe_getpwuid");

    ASSERT_EQ(setenv("HOME", "/tmp/nightcap-other-home", 1), 0);
    EXPECT_STREQ(lookup(getuid())->pw_dir, "/tmp/nightcap-other-home");
    abi::passwd entry{};
    void* found = nullptr;
    std::vector<char> buffer(4096);
    ASSERT_EQ(fn<int (*)(unsigned, void*, char*, std::size_t, void**)>("_probe_getpwuid_r")(
                  getuid(), &entry, buffer.data(), buffer.size(), &found),
              0);
    EXPECT_STREQ(entry.pw_dir, "/tmp/nightcap-other-home");
    if (getuid() != 0) {
        const passwd* root = getpwuid(0);
        ASSERT_NE(root, nullptr);
        const std::string root_dir = root->pw_dir;
        EXPECT_EQ(lookup(0)->pw_dir, root_dir);
    }

    ASSERT_EQ(setenv("HOME", "relative", 1), 0);
    EXPECT_EQ(lookup(getuid())->pw_dir, host_dir);
    ASSERT_EQ(unsetenv("HOME"), 0);
    EXPECT_EQ(lookup(getuid())->pw_dir, host_dir);
    if (old_home != nullptr) {
        ASSERT_EQ(setenv("HOME", saved.c_str(), 1), 0);
    }
}

// Studio's home: what the client reads names it, and the host's HOME stays as it was.
TEST_F(DarwinSystem, AHomeOfItsOwnStandsInForTheHosts) {
    const char* const host = std::getenv("HOME");
    const std::string before = host != nullptr ? host : "";
    set_home_directory("/tmp/nightcap-studio-home");
    const auto variable = fn<const char* (*)(const char*)>("_probe_getenv");
    EXPECT_STREQ(variable("HOME"), "/tmp/nightcap-studio-home");
    EXPECT_STREQ(fn<abi::passwd* (*)(unsigned)>("_probe_getpwuid")(getuid())->pw_dir, "/tmp/nightcap-studio-home");
    EXPECT_EQ(std::string(std::getenv("HOME")), before);
    set_home_directory({});
    EXPECT_EQ(std::string(variable("HOME")), before);
}

TEST_F(DarwinSystem, TheDesktopsQtSettingsAreHiddenFromTheMacsQt) {
    const auto variable = fn<const char* (*)(const char*)>("_probe_getenv");
    for (const char* name :
         {"QT_QPA_PLATFORMTHEME", "QT_QPA_PLATFORM", "QT_STYLE_OVERRIDE", "QT_PLUGIN_PATH", "QT_SCALE_FACTOR",
          "QT_SCREEN_SCALE_FACTORS"}) {
        const char* const inherited = std::getenv(name);
        const std::optional<std::string> before =
            inherited != nullptr ? std::optional<std::string>(inherited) : std::nullopt;
        ::setenv(name, "desktop", 1);
        EXPECT_EQ(variable(name), nullptr) << name;
        EXPECT_STREQ(std::getenv(name), "desktop");
        before ? ::setenv(name, before->c_str(), 1) : ::unsetenv(name);
    }
    ::setenv("QT_MAC_WANTS_LAYER", "1", 1);
    EXPECT_STREQ(variable("QT_MAC_WANTS_LAYER"), "1");
    ::unsetenv("QT_MAC_WANTS_LAYER");
}

TEST_F(DarwinSystem, UserAndUsageMatchTheHost) {
    const passwd* host = getpwuid(getuid());
    ASSERT_NE(host, nullptr);
    const char* home = std::getenv("HOME");
    const std::string name = host->pw_name, dir = home != nullptr && home[0] == '/' ? home : host->pw_dir;
    const auto* user = fn<abi::passwd* (*)(unsigned)>("_probe_getpwuid")(getuid());
    ASSERT_NE(user, nullptr);
    EXPECT_EQ(user->pw_name, name);
    EXPECT_EQ(user->pw_dir, dir);
    EXPECT_EQ(user->pw_uid, getuid());
    EXPECT_STREQ(user->pw_class, "");

    const auto lookup = fn<int (*)(unsigned, void*, char*, std::size_t, void**)>("_probe_getpwuid_r");
    abi::passwd entry{};
    void* found = nullptr;
    char tiny[1];
    EXPECT_EQ(lookup(getuid(), &entry, tiny, sizeof tiny, &found), abi::DARWIN_ERANGE);
    std::vector<char> buffer(4096);
    ASSERT_EQ(lookup(getuid(), &entry, buffer.data(), buffer.size(), &found), 0);
    EXPECT_EQ(found, &entry);
    EXPECT_EQ(entry.pw_name, name);

    rusage before{};
    getrusage(RUSAGE_SELF, &before);
    abi::rusage usage{};
    ASSERT_EQ(fn<int (*)(int, void*)>("_probe_getrusage")(0, &usage), 0);
    EXPECT_EQ(fn<int (*)(int, void*)>("_probe_getrusage")(0, nullptr), abi::DARWIN_EFAULT);
    EXPECT_GE(usage.ru_maxrss, before.ru_maxrss * 1024) << "Darwin counts bytes, Linux kilobytes";
    EXPECT_LT(usage.ru_utime.tv_usec, 1'000'000);

    abi::timeval now{};
    ASSERT_EQ(fn<int (*)(void*)>("_probe_gettimeofday")(&now), 0);
    EXPECT_NEAR(static_cast<double>(now.tv_sec), static_cast<double>(std::time(nullptr)), 2.0);
}

// SIGUSR1 is 10 on Linux and 30 on Darwin.
TEST_F(DarwinSystem, WaitStatusesCarryDarwinSignalNumbers) {
    const pid_t child = fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        std::signal(SIGUSR1, SIG_DFL);
        std::raise(SIGUSR1);
        _exit(0);
    }
    int status = 0;
    ASSERT_EQ(fn<int (*)(int, int*)>("_probe_waitpid")(child, &status), 0);
    EXPECT_EQ(status & 0x7f, abi::DARWIN_SIGUSR1);

    const auto run = fn<int (*)(const char*)>("_probe_system");
    EXPECT_EQ(run("kill -USR1 $$") & 0x7f, abi::DARWIN_SIGUSR1);
    EXPECT_EQ(run("exit 3"), 3 << 8);
    EXPECT_NE(run(nullptr), 0);
}

TEST_F(DarwinSystem, ClocksAndIds) {
    struct Timebase {
        unsigned numer, denom;
    } timebase{};
    const auto ticks = fn<unsigned long long (*)(Timebase*)>("_probe_mach_time")(&timebase);
    EXPECT_EQ(timebase.numer, 1u);
    EXPECT_EQ(timebase.denom, 1u);
    EXPECT_NEAR(static_cast<double>(ticks), static_cast<double>(host_ns(CLOCK_MONOTONIC_RAW)), 5e7);

    const auto nsec = fn<unsigned long long (*)(int, int*)>("_probe_clock_nsec");
    int error = 0;
    EXPECT_NEAR(static_cast<double>(nsec(abi::DARWIN_CLOCK_REALTIME, &error)),
                static_cast<double>(host_ns(CLOCK_REALTIME)), 5e7);
    EXPECT_EQ(nsec(12345, &error), 0u);
    EXPECT_EQ(error, abi::DARWIN_EINVAL);

    unsigned char first[16] = {}, second[16] = {};
    fn<void (*)(unsigned char*)>("_probe_uuid")(first);
    fn<void (*)(unsigned char*)>("_probe_uuid")(second);
    EXPECT_EQ(first[6] >> 4, 4) << "version 4";
    EXPECT_EQ(first[8] >> 6, 2) << "RFC 4122 variant";
    EXPECT_NE(std::memcmp(first, second, sizeof first), 0);

    fn<long (*)()>("_probe_srandomdev")();
}

}  // namespace
}  // namespace nightcap::darwin

#endif
