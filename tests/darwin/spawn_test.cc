// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "darwin/generated/abi.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;
using Handle = void*;
using SpawnFn = int (*)(int*, const char*, const Handle*, const Handle*, char* const[], char* const[]);

constexpr std::uint32_t darwin_bit(int sig) { return 1u << (sig - 1); }

class DarwinSpawn : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("spawn_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    void SetUp() override {
        ASSERT_EQ(fn<int (*)(Handle*)>("_probe_attr_init")(&attr_), 0);
        ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_init")(&actions_), 0);
    }
    void TearDown() override {
        EXPECT_EQ(fn<int (*)(Handle*)>("_probe_attr_destroy")(&attr_), 0);
        EXPECT_EQ(fn<int (*)(Handle*)>("_probe_actions_destroy")(&actions_), 0);
    }

    int setflags(int flags) {
        return fn<int (*)(Handle*, short)>("_probe_attr_setflags")(&attr_, static_cast<short>(flags));
    }
    int addclose(int fd) { return fn<int (*)(Handle*, int)>("_probe_addclose")(&actions_, fd); }
    int adddup2(int fd, int to) { return fn<int (*)(Handle*, int, int)>("_probe_adddup2")(&actions_, fd, to); }
    int addinherit(int fd) { return fn<int (*)(Handle*, int)>("_probe_addinherit")(&actions_, fd); }

    // Spawns `sh -c script`; returns the error number, with the child's exit status in *status.
    int run_sh(const std::string& script, int* status, const char* spawner = "_probe_spawn",
               const char* shell = "/bin/sh") {
        std::vector<std::string> words{"sh", "-c", script};
        std::vector<char*> argv;
        for (auto& w : words) argv.push_back(w.data());
        argv.push_back(nullptr);
        char* envp[] = {const_cast<char*>("PATH=/usr/bin:/bin"), nullptr};
        int pid = 0;
        const int error = fn<SpawnFn>(spawner)(&pid, shell, &actions_, &attr_, argv.data(), envp);
        if (error == 0) {
            int raw = 0;
            EXPECT_EQ(::waitpid(pid, &raw, 0), pid);
            *status = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
        }
        return error;
    }

    // Runs script with stdout on a pipe; returns what it wrote.
    std::string capture(const std::string& script, int* status) {
        int fds[2];
        EXPECT_EQ(::pipe2(fds, O_CLOEXEC), 0);
        EXPECT_EQ(adddup2(fds[1], 1), 0);
        EXPECT_EQ(run_sh(script, status), 0);
        ::close(fds[1]);
        std::string out;
        char buffer[256];
        ssize_t n;
        while ((n = ::read(fds[0], buffer, sizeof buffer)) > 0) out.append(buffer, static_cast<std::size_t>(n));
        ::close(fds[0]);
        return out;
    }

    static inline loader::Linker* linker_ = nullptr;
    Handle attr_ = nullptr;
    Handle actions_ = nullptr;
};

TEST_F(DarwinSpawn, HostExecutablesRunAndReportExitCodes) {
    char* argv[] = {const_cast<char*>("true"), nullptr};
    char* envp[] = {nullptr};
    int pid = 0;
    ASSERT_EQ(fn<SpawnFn>("_probe_spawn")(&pid, "/bin/true", nullptr, nullptr, argv, envp), 0);
    int raw = 0;
    ASSERT_EQ(::waitpid(pid, &raw, 0), pid);
    EXPECT_TRUE(WIFEXITED(raw) && WEXITSTATUS(raw) == 0);

    int status = -1;
    EXPECT_EQ(run_sh("exit 7", &status), 0);
    EXPECT_EQ(status, 7);
}

TEST_F(DarwinSpawn, SpawnpSearchesPath) {
    int status = -1;
    EXPECT_EQ(run_sh("exit 3", &status, "_probe_spawnp", "sh"), 0);
    EXPECT_EQ(status, 3);
}

TEST_F(DarwinSpawn, Dup2AndOpenAndCloseActions) {
    int status = -1;
    EXPECT_EQ(capture("echo hello", &status), "hello\n");
    EXPECT_EQ(status, 0);

    char path[] = "/tmp/nightcap-spawn-XXXXXX";
    const int temp = ::mkstemp(path);
    ASSERT_GE(temp, 0);
    ::close(temp);
    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_destroy")(&actions_), 0);
    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_init")(&actions_), 0);
    const int flags = 1 | abi::DARWIN_O_CREAT | abi::DARWIN_O_TRUNC;  // O_WRONLY
    ASSERT_EQ(
        fn<int (*)(Handle*, int, const char*, int, unsigned short)>("_probe_addopen")(&actions_, 5, path, flags, 0600),
        0);
    EXPECT_EQ(run_sh("echo opened >&5", &status), 0);
    EXPECT_EQ(status, 0);
    char buffer[32] = {};
    FILE* file = std::fopen(path, "r");
    ASSERT_NE(file, nullptr);
    EXPECT_NE(std::fgets(buffer, sizeof buffer, file), nullptr);
    std::fclose(file);
    ::unlink(path);
    EXPECT_STREQ(buffer, "opened\n");

    const int open_fd = ::open("/dev/null", O_RDONLY);  // inherited: no O_CLOEXEC
    ASSERT_GE(open_fd, 0);
    const std::string probe_fd = "[ -e /proc/self/fd/" + std::to_string(open_fd) + " ]";
    EXPECT_EQ(run_sh(probe_fd, &status), 0);
    EXPECT_EQ(status, 0);
    EXPECT_EQ(addclose(open_fd), 0);
    EXPECT_EQ(run_sh(probe_fd, &status), 0);
    EXPECT_EQ(status, 1);
    ::close(open_fd);
}

TEST_F(DarwinSpawn, CloexecDefaultKeepsOnlyNamedDescriptors) {
    const int kept = ::open("/dev/null", O_RDONLY);
    const int dropped = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(kept, 0);
    ASSERT_GE(dropped, 0);
    ASSERT_EQ(setflags(abi::DARWIN_POSIX_SPAWN_CLOEXEC_DEFAULT), 0);
    ASSERT_EQ(addinherit(kept), 0);
    int status = -1;
    const std::string script = "[ -e /proc/self/fd/" + std::to_string(kept) + " ] && ! [ -e /proc/self/fd/" +
                               std::to_string(dropped) + " ] && echo ok";
    EXPECT_EQ(capture(script, &status), "ok\n");
    EXPECT_EQ(status, 0);
    ::close(kept);
    ::close(dropped);
}

TEST_F(DarwinSpawn, SigmaskAndSigdefault) {
    ASSERT_EQ(setflags(abi::DARWIN_POSIX_SPAWN_SETSIGMASK), 0);
    ASSERT_EQ(fn<int (*)(Handle*, std::uint32_t)>("_probe_attr_setsigmask")(&attr_, darwin_bit(abi::DARWIN_SIGUSR1)),
              0);
    int status = -1;
    char expected[64];
    std::snprintf(expected, sizeof expected, "SigBlk:\t%016llx\n", 1ull << (SIGUSR1 - 1));
    EXPECT_EQ(capture("grep SigBlk /proc/self/status", &status), expected);

    // An ignored signal stays ignored in the child unless SETSIGDEF resets it.
    struct sigaction old{};
    struct sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    ASSERT_EQ(::sigaction(SIGUSR2, &ignore, &old), 0);
    const std::string ignored = "grep SigIgn /proc/self/status";
    std::uint64_t mask = 0;
    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_destroy")(&actions_), 0);
    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_init")(&actions_), 0);
    std::sscanf(capture(ignored, &status).c_str(), "SigIgn:\t%lx", &mask);
    EXPECT_NE(mask & (1ull << (SIGUSR2 - 1)), 0u);

    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_destroy")(&actions_), 0);
    ASSERT_EQ(fn<int (*)(Handle*)>("_probe_actions_init")(&actions_), 0);
    ASSERT_EQ(setflags(abi::DARWIN_POSIX_SPAWN_SETSIGDEF), 0);
    ASSERT_EQ(fn<int (*)(Handle*, std::uint32_t)>("_probe_attr_setsigdefault")(&attr_, 0xffffffffu), 0);
    mask = ~0ull;
    std::sscanf(capture(ignored, &status).c_str(), "SigIgn:\t%lx", &mask);
    EXPECT_EQ(mask & (1ull << (SIGUSR2 - 1)), 0u);
    ::sigaction(SIGUSR2, &old, nullptr);
}

TEST_F(DarwinSpawn, FailuresUseDarwinErrorNumbers) {
    char* argv[] = {const_cast<char*>("x"), nullptr};
    char* envp[] = {nullptr};
    int pid = 0;
    EXPECT_EQ(fn<SpawnFn>("_probe_spawn")(&pid, "/nonexistent/nightcap", nullptr, nullptr, argv, envp),
              abi::DARWIN_ENOENT);
    // A Mach-O executable can't run on the host.
    const std::string macho = std::string(NIGHTCAP_DARWIN_FIXTURE_DIR) + "/spawn_probe";
    EXPECT_EQ(fn<SpawnFn>("_probe_spawn")(&pid, macho.c_str(), nullptr, nullptr, argv, envp), abi::DARWIN_ENOEXEC);
    EXPECT_EQ(addclose(-1), abi::DARWIN_EBADF);
    EXPECT_EQ(adddup2(-1, 3), abi::DARWIN_EBADF);
    ASSERT_EQ(setflags(abi::DARWIN_POSIX_SPAWN_SETEXEC), 0);
    int status = 0;
    EXPECT_EQ(run_sh("exit 0", &status), abi::DARWIN_ENOTSUP);
    Handle null = nullptr;
    EXPECT_EQ(fn<int (*)(Handle*)>("_probe_attr_destroy")(&null), abi::DARWIN_EINVAL);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
