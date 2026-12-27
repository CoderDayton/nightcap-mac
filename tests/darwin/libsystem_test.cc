// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <gtest/gtest.h>
#include <linux/if_tun.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sched.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>

#include "darwin/generated/abi.h"
#include "darwin/libsystem/errno.h"
#include "nightcap/darwin/libsystem.h"
#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR
#include "probe_image.h"
#endif
#include "support/scratch.h"

namespace nightcap::darwin {
namespace {

TEST(DarwinErrno, MapsHostNumbersToDarwin) {
    EXPECT_EQ(to_darwin_errno(ENOENT), 2);
    EXPECT_EQ(to_darwin_errno(ERANGE), 34);
    EXPECT_EQ(to_darwin_errno(EAGAIN), 35);
    EXPECT_EQ(to_darwin_errno(EDEADLK), 11);
    EXPECT_EQ(to_darwin_errno(ENOTSUP), 45);
    EXPECT_EQ(to_darwin_errno(ENOBUFS), 55);
    EXPECT_EQ(to_darwin_errno(ENOSYS), 78);
    EXPECT_EQ(to_darwin_errno(EOVERFLOW), 84);
    EXPECT_EQ(to_darwin_errno(ECANCELED), 89);
    EXPECT_EQ(to_darwin_errno(EOWNERDEAD), 105);
    EXPECT_EQ(to_darwin_errno(0), 0);
    EXPECT_EQ(to_darwin_errno(ECHRNG), 5) << "host-only errors become EIO";
}

TEST(DarwinErrno, MapsDarwinNumbersToHost) {
    EXPECT_EQ(to_host_errno(35), EAGAIN);
    EXPECT_EQ(to_host_errno(11), EDEADLK);
    EXPECT_EQ(to_host_errno(45), ENOTSUP);
    EXPECT_EQ(to_host_errno(102), EOPNOTSUPP);
    EXPECT_EQ(to_host_errno(88), 0) << "EBADMACHO has no host equivalent";
}

// macOS code passes NSData.bytes, which is nil for empty data, with a length of 0. Darwin's
// libc takes that; under UBSan this fails if a wrapper hands the nil to glibc's nonnull arguments.
template <typename F>
F* host_function(const loader::HostLibrary& library, const char* name) {
    const std::optional<std::uintptr_t> address = library.find(name);
    EXPECT_TRUE(address.has_value()) << name;
    return reinterpret_cast<F*>(address.value_or(0));
}

TEST(DarwinString, ZeroLengthCallsTakeNullPointers) {
    using Copy = void*(void*, const void*, std::size_t);
    using CheckedCopy = void*(void*, const void*, std::size_t, std::size_t);
    const loader::HostLibrary lib = make_libsystem();
    char buffer[4] = {};
    EXPECT_EQ(host_function<Copy>(lib, "_memcpy")(buffer, nullptr, 0), buffer);
    EXPECT_EQ(host_function<Copy>(lib, "_memmove")(buffer, nullptr, 0), buffer);
    EXPECT_EQ(host_function<void*(void*, int, std::size_t)>(lib, "_memset")(nullptr, 0, 0), nullptr);
    EXPECT_EQ(host_function<int(const void*, const void*, std::size_t)>(lib, "_memcmp")(nullptr, nullptr, 0), 0);
    EXPECT_EQ(host_function<void*(const void*, int, std::size_t)>(lib, "_memchr")(nullptr, 0, 0), nullptr);
    EXPECT_EQ(host_function<CheckedCopy>(lib, "___memcpy_chk")(buffer, nullptr, 0, sizeof buffer), buffer);
    EXPECT_EQ(host_function<CheckedCopy>(lib, "___memmove_chk")(buffer, nullptr, 0, sizeof buffer), buffer);
    EXPECT_EQ(host_function<void*(void*, int, std::size_t, std::size_t)>(lib, "___memset_chk")(nullptr, 0, 0, 0),
              nullptr);
}

// Linux answers EINVAL here as it does on a filesystem without the flags; callers fall back on ENOTSUP only.
TEST(DarwinRename, AFlagTheFilesystemLacksIsNotSupported) {
    const test_support::ScratchDir scratch;
    const std::filesystem::path outer = scratch.path() / "outer";
    std::filesystem::create_directory(outer);
    const loader::HostLibrary lib = make_libsystem();
    const auto rename = host_function<int(int, const char*, int, const char*, std::uint32_t)>(lib, "_renameatx_np");
    EXPECT_EQ(rename(-2, outer.c_str(), -2, (outer / "inner").c_str(), 4), -1);
    EXPECT_EQ(*host_function<int*()>(lib, "___error")(), 45);
}

TEST(DarwinClone, AReadOnlyFileKeepsItsAttributesAndMode) {
    const test_support::ScratchDir scratch;
    const std::string source = scratch.path() / "source", copy = scratch.path() / "copy";
    const int fd = open(source.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    ASSERT_GE(fd, 0);
    const bool tagged = fsetxattr(fd, "user.tag", "a", 1, 0) == 0;
    ASSERT_EQ(fchmod(fd, 0444), 0);
    close(fd);
    if (!tagged) GTEST_SKIP() << "no user attributes here";
    const loader::HostLibrary lib = make_libsystem();
    const auto clone = host_function<int(const char*, const char*, std::uint32_t)>(lib, "_clonefile");
    ASSERT_EQ(clone(source.c_str(), copy.c_str(), 0), 0);
    char tag = 0;
    EXPECT_EQ(getxattr(copy.c_str(), "user.tag", &tag, 1), 1);
    EXPECT_EQ(tag, 'a');
    struct stat info{};
    ASSERT_EQ(stat(copy.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 07777, 0444u);
}

// Studio counts itself offline unless an interface that is up has a link entry. Linux gives a tunnel's link no
// address, as with WireGuard. The child makes one in its own network namespace.
TEST(DarwinInterfaces, ATunnelHasALinkEntry) {
    constexpr int kNoTunnel = 77;
    const loader::HostLibrary lib = make_libsystem();
    const auto list = host_function<int(abi::ifaddrs**)>(lib, "_getifaddrs");
    const pid_t child = fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        if (unshare(CLONE_NEWUSER | CLONE_NEWNET) != 0) _exit(kNoTunnel);
        ifreq request{};
        std::strcpy(request.ifr_name, "tunnel0");
        request.ifr_flags = IFF_TUN | IFF_NO_PI;
        const int tunnel = open("/dev/net/tun", O_RDWR | O_CLOEXEC);
        if (tunnel < 0 || ioctl(tunnel, TUNSETIFF, &request) != 0) _exit(kNoTunnel);
        const int control = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        request.ifr_flags = IFF_UP;
        if (ioctl(control, SIOCSIFFLAGS, &request) != 0) _exit(kNoTunnel);
        abi::ifaddrs* entries = nullptr;
        if (list(&entries) != 0) _exit(1);
        for (const auto* entry = entries; entry != nullptr; entry = static_cast<abi::ifaddrs*>(entry->ifa_next)) {
            const auto& link = *static_cast<const abi::sockaddr_dl*>(entry->ifa_addr);
            if (std::strcmp(entry->ifa_name, "tunnel0") != 0 || link.sdl_family != abi::DARWIN_AF_LINK) continue;
            const bool right = (entry->ifa_flags & 1) != 0 && link.sdl_index == if_nametoindex("tunnel0") &&
                               link.sdl_type == abi::DARWIN_IFT_OTHER && link.sdl_alen == 0 && link.sdl_nlen == 7 &&
                               std::memcmp(link.sdl_data, "tunnel0", 7) == 0;
            _exit(right ? 0 : 2);
        }
        _exit(3);
    }
    int status = 0;
    ASSERT_EQ(waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    if (WEXITSTATUS(status) == kNoTunnel) GTEST_SKIP() << "no tunnel can be made here";
    EXPECT_EQ(WEXITSTATUS(status), 0) << "1: no list, 2: wrong link entry, 3: no link entry";
}

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

class LibSystem : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = testing::load_probe("libsystem_probe"); }

    template <typename F>
    static F probe(const char* name) {
        return testing::probe<F>(linker_, name);
    }

    static loader::Linker* linker_;
};

loader::Linker* LibSystem::linker_ = nullptr;

TEST_F(LibSystem, StrtolSetsDarwinErrno) {
    EXPECT_EQ(probe<int (*)()>("_probe_strtol_errno")(), 34);
    EXPECT_EQ(probe<int (*)()>("_probe_errno_kept_on_success")(), 7);
}

TEST_F(LibSystem, BsdStringFunctions) {
    const auto strlcpy_probe = probe<long (*)(char*, std::size_t)>("_probe_strlcpy");
    char small[6] = {};
    EXPECT_EQ(strlcpy_probe(small, sizeof small), 508);
    EXPECT_STREQ(small, "night");
    char large[16] = {};
    EXPECT_EQ(strlcpy_probe(large, sizeof large), 508);
    EXPECT_STREQ(large, "nightcap");

    unsigned char filled[20] = {};
    probe<void (*)(unsigned char*, std::size_t)>("_probe_pattern")(filled, sizeof filled);
    for (std::size_t i = 0; i < sizeof filled; ++i) EXPECT_EQ(filled[i], i % 16) << i;

    unsigned char bytes[8] = {};
    const auto memset_s_probe = probe<int (*)(unsigned char*, std::size_t, std::size_t)>("_probe_memset_s");
    EXPECT_EQ(memset_s_probe(bytes, 4, 8), 84) << "EOVERFLOW, in Darwin numbering";
    EXPECT_EQ(bytes[3], 0xab);
    EXPECT_EQ(bytes[4], 0);
    EXPECT_EQ(memset_s_probe(bytes, 8, 8), 0);
    EXPECT_EQ(bytes[7], 0xab);
}

TEST_F(LibSystem, NullBuffersAreAnsweredNotFollowed) { EXPECT_EQ(probe<int (*)()>("_probe_null_buffers")(), 0); }
TEST_F(LibSystem, Malloc) { EXPECT_EQ(probe<int (*)()>("_probe_malloc")(), 1); }

TEST_F(LibSystem, StrerrorTakesDarwinNumbers) {
    const auto message = probe<const char* (*)(int)>("_probe_strerror");
    EXPECT_STREQ(message(35), std::strerror(EAGAIN));
    EXPECT_STREQ(message(93), "Attribute not found");
    EXPECT_STREQ(message(1000), "Unknown error: 1000");

    const auto message_r = probe<int (*)(int, char*, std::size_t)>("_probe_strerror_r");
    char buffer[64];
    EXPECT_EQ(message_r(11, buffer, sizeof buffer), 0);
    EXPECT_STREQ(buffer, std::strerror(EDEADLK));
    EXPECT_EQ(message_r(1000, buffer, sizeof buffer), 22);
    EXPECT_STREQ(buffer, "Unknown error: 1000");
    EXPECT_EQ(message_r(35, buffer, 4), 34) << "ERANGE when truncated";
}

TEST_F(LibSystem, RuneLocaleMatchesDarwinCtypeBits) {
    const auto runetype = probe<unsigned (*)(int)>("_probe_runetype");
    EXPECT_NE(runetype('A') & 0x8000u, 0u) << "upper";
    EXPECT_EQ(runetype('a') & 0x8000u, 0u);
    EXPECT_NE(runetype('a') & 0x1000u, 0u) << "lower";
    EXPECT_NE(runetype('7') & 0x400u, 0u) << "digit";
    EXPECT_EQ(runetype('7') & 0xffu, 7u) << "digit value";
    EXPECT_EQ(runetype('f') & 0xffu, 15u) << "hex digit value";
    EXPECT_NE(runetype(' ') & 0x4000u, 0u) << "space";
    EXPECT_NE(runetype(' ') & 0x20000u, 0u) << "blank";
    EXPECT_NE(runetype('!') & 0x2000u, 0u) << "punct";
    EXPECT_NE(runetype('\n') & 0x200u, 0u) << "control";
    EXPECT_EQ(runetype('\n') & 0x40000u, 0u) << "not print";
    EXPECT_EQ(runetype(200), 0u) << "C locale has no characters past ASCII";

    const auto maskrune = probe<int (*)(int, unsigned long)>("_probe_maskrune");
    EXPECT_EQ(maskrune('Z', 0x8000), 0x8000);
    EXPECT_EQ(maskrune(0x4e00, 0x100), 0);
    EXPECT_EQ(probe<int (*)(int)>("_probe_tolower")('Q'), 'q');
    EXPECT_EQ(probe<int (*)(int)>("_probe_tolower")(0x4e00), 0x4e00);
}

TEST_F(LibSystem, DerivedForwardersMapDarwinConstants) {
    // Uptime started long after 1970; an unmapped 8 would read the wall clock.
    EXPECT_GT(probe<long (*)()>("_probe_uptime_vs_realtime")(), 1'000'000'000);
    EXPECT_EQ(probe<int (*)()>("_probe_kill_zero")(), 0);
    EXPECT_GE(probe<long (*)()>("_probe_online_cpus")(), 1);
    EXPECT_EQ(probe<int (*)()>("_probe_inet6")(), 1);
}

TEST_F(LibSystem, UnlimitedRlimitIsDarwinInfinity) {
    rlimit host{};
    ASSERT_EQ(getrlimit(RLIMIT_AS, &host), 0);
    if (host.rlim_max != RLIM_INFINITY) GTEST_SKIP() << "RLIMIT_AS has a hard limit here";
    // Darwin's RLIM_INFINITY; Linux's ~0 would read as -1 there.
    EXPECT_EQ(probe<unsigned long long (*)()>("_probe_address_space_limit")(), (1ull << 63) - 1);
}

TEST_F(LibSystem, StdioRoundTripsThroughDarwinFile) {
    std::string path = ::testing::TempDir() + "nightcap_stdio_XXXXXX";
    const int fd = ::mkstemp(path.data());
    ASSERT_GE(fd, 0);
    ::close(fd);
    EXPECT_EQ(probe<int (*)(const char*)>("_probe_stdio_round_trip")(path.c_str()), 0);
    std::remove(path.c_str());
}

TEST_F(LibSystem, SocketsUseDarwinLayouts) {
    const int s = ::socket(AF_INET6, SOCK_DGRAM, 0);
    sockaddr_in6 loopback{};
    loopback.sin6_family = AF_INET6;
    loopback.sin6_addr = in6addr_loopback;
    const bool ipv6 = s >= 0 && ::bind(s, reinterpret_cast<sockaddr*>(&loopback), sizeof loopback) == 0;
    if (s >= 0) ::close(s);
    if (ipv6) {
        EXPECT_EQ(probe<int (*)()>("_probe_udp6_loopback")(), 0);
    }
    EXPECT_EQ(probe<int (*)()>("_probe_pass_fd")(), 0);
    EXPECT_EQ(probe<int (*)()>("_probe_numeric_lookup")(), 0);
    EXPECT_EQ(probe<int (*)()>("_probe_loopback_interfaces")(), 3);
    EXPECT_EQ(probe<int (*)()>("_probe_nosigpipe_dup")(), 32);
    EXPECT_EQ(probe<int (*)()>("_probe_nosigpipe_prune")(), 0);
    if (!ipv6) GTEST_SKIP() << "no IPv6 loopback here";
}

TEST_F(LibSystem, SignalMasksUseDarwinNumbers) {
    const auto mask = probe<unsigned (*)(int, unsigned)>("_probe_sigprocmask");
    constexpr int kBlock = 1, kSetMask = 3;
    constexpr unsigned kUsr2 = 1u << 30;  // Darwin's SIGUSR2 is 31.
    sigset_t realtime, now;
    sigemptyset(&realtime);
    sigaddset(&realtime, SIGRTMIN + 3);
    pthread_sigmask(SIG_BLOCK, &realtime, nullptr);

    const unsigned old = mask(kBlock, kUsr2);
    pthread_sigmask(SIG_BLOCK, nullptr, &now);
    EXPECT_TRUE(sigismember(&now, SIGUSR2));
    EXPECT_EQ(mask(kSetMask, old) & kUsr2, kUsr2);
    pthread_sigmask(SIG_BLOCK, nullptr, &now);
    EXPECT_FALSE(sigismember(&now, SIGUSR2));
    EXPECT_TRUE(sigismember(&now, SIGRTMIN + 3)) << "SIG_SETMASK keeps signals Darwin can't name";
    pthread_sigmask(SIG_UNBLOCK, &realtime, nullptr);
}

TEST_F(LibSystem, SignalHandlersGetDarwinContext) {
    struct sigaction before{}, after{};
    sigaction(SIGSEGV, nullptr, &before);
    EXPECT_EQ(probe<int (*)()>("_probe_signal_delivery")(), 0);
    EXPECT_EQ(probe<int (*)()>("_probe_segv_context")(), 7);
    sigaction(SIGSEGV, nullptr, &after);
    EXPECT_EQ(reinterpret_cast<void*>(after.sa_sigaction), reinterpret_cast<void*>(before.sa_sigaction))
        << "restoring the reported SIG_DFL brings back the host's handler";
}

volatile sig_atomic_t host_usr1_seen;

TEST_F(LibSystem, AChainedHostHandlerAlsoRunsAfterDarwinsHandler) {
    struct sigaction host{}, before{};
    host.sa_handler = [](int) { host_usr1_seen = host_usr1_seen + 1; };
    sigaction(SIGUSR1, &host, &before);
    host_usr1_seen = 0;
    chain_host_handler(SIGUSR1);
    EXPECT_EQ(probe<int (*)()>("_probe_signal_delivery")(), 0);
    struct sigaction after{};
    sigaction(SIGUSR1, &before, &after);
    EXPECT_EQ(host_usr1_seen, 1);
    EXPECT_EQ(reinterpret_cast<void*>(after.sa_handler), reinterpret_cast<void*>(host.sa_handler));
}

volatile sig_atomic_t host_usr2_seen;

TEST_F(LibSystem, SignalsAreNotLostWhileActionsChange) {
    struct sigaction host{}, before{};
    host.sa_handler = [](int) { host_usr2_seen = host_usr2_seen + 1; };
    sigaction(SIGUSR2, &host, &before);
    host_usr2_seen = 0;
    constexpr int kRaises = 20000;
    const int darwin = probe<int (*)(int)>("_probe_signal_race")(kRaises);
    sigaction(SIGUSR2, &before, nullptr);
    ASSERT_GE(darwin, 0);
    EXPECT_EQ(darwin + host_usr2_seen, kRaises) << darwin << " reached Darwin's handler";
}

TEST_F(LibSystem, JumpsAndContextsSwitchStacks) {
    EXPECT_EQ(probe<int (*)()>("_probe_setjmp")(), 0);
    EXPECT_EQ(probe<int (*)()>("_probe_fiber")(), 0);
}

TEST_F(LibSystem, StackGuardIsRandomized) { EXPECT_NE(probe<unsigned long (*)()>("_probe_guard")(), 0u); }

TEST_F(LibSystem, AssertUsesDarwinFormat) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto fn = probe<void (*)()>("_probe_assert");
    EXPECT_DEATH(fn(), "Assertion failed: \\(x > 0\\), function probe_assert, file probe.c, line 12\\.");
}

TEST_F(LibSystem, StackCheckFailureAborts) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto fn = probe<void (*)()>("_probe_stack_chk_fail");
    EXPECT_DEATH(fn(), "stack buffer overflow");
}

#endif

}  // namespace
}  // namespace nightcap::darwin
