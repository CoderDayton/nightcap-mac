// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <fstream>
#include <optional>

#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
namespace {

int secret = 0x5eed;

// A program this process started, which may not read its parent. Listens on a port of its own, then says whether it
// can read `secret` each time it's asked.
class Proxy {
public:
    Proxy() {
        int asked[2], answered[2];
        if (::pipe(asked) != 0 || ::pipe(answered) != 0) return;
        pid_ = ::fork();
        if (pid_ == 0) {
            ::prctl(PR_SET_PDEATHSIG, SIGKILL);
            serve(asked[0], answered[1]);
        }
        ::close(asked[0]);
        ::close(answered[1]);
        ask_ = asked[1];
        answer_ = answered[0];
        if (::read(answer_, &port_, sizeof port_) != sizeof port_) port_ = 0;
    }
    ~Proxy() {
        ::close(ask_);
        ::close(answer_);
        if (pid_ <= 0) return;
        ::kill(pid_, SIGKILL);
        ::waitpid(pid_, nullptr, 0);
    }
    Proxy(const Proxy&) = delete;
    Proxy& operator=(const Proxy&) = delete;

    std::uint16_t port() const { return port_; }
    bool reads_us() const {
        char byte = 0;
        return ::write(ask_, &byte, 1) == 1 && ::read(answer_, &byte, 1) == 1 && byte == 1;
    }

private:
    [[noreturn]] static void serve(int asked, int answered) {
        const int server = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof address;
        auto* const name = reinterpret_cast<sockaddr*>(&address);
        if (::bind(server, name, length) != 0 || ::listen(server, 8) != 0 || ::getsockname(server, name, &length) != 0)
            ::_exit(1);
        const std::uint16_t port = ntohs(address.sin_port);
        if (::write(answered, &port, sizeof port) != sizeof port) ::_exit(1);
        const pid_t game = ::getppid();
        for (char byte; ::read(asked, &byte, 1) == 1;) {
            int copy = 0;
            const iovec local{&copy, sizeof copy}, remote{&secret, sizeof secret};
            byte = ::process_vm_readv(game, &local, 1, &remote, 1, 0) == sizeof copy && copy == secret;
            if (::write(answered, &byte, 1) != 1) break;
        }
        ::_exit(0);
    }

    pid_t pid_ = -1;
    int ask_ = -1;
    int answer_ = -1;
    std::uint16_t port_ = 0;
};

// Connects as Mach-O code does. Darwin's address starts with its length and a one-byte family.
int connect_to(std::uint16_t port) {
    static const loader::HostLibrary library = make_libsystem();
    const std::optional<std::uintptr_t> connect = library.find("_connect");
    if (!connect) return -1;
    sockaddr_in address{};
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto* const bytes = reinterpret_cast<std::uint8_t*>(&address);
    bytes[0] = sizeof address;
    bytes[1] = AF_INET;
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    const int result = reinterpret_cast<int (*)(int, const void*, socklen_t)>(*connect)(fd, &address, sizeof address);
    ::close(fd);
    return result;
}

class LocalProxy : public ::testing::Test {
protected:
    void SetUp() override {
        int scope = 0;
        std::ifstream("/proc/sys/kernel/yama/ptrace_scope") >> scope;
        if (scope != 1) GTEST_SKIP() << "Only ptrace_scope 1 limits reads to a process's own parents";
        ::prctl(PR_SET_PTRACER, 0, 0, 0, 0);
    }
    void TearDown() override {
        set_local_proxy(0);
        ::prctl(PR_SET_PTRACER, 0, 0, 0, 0);
    }
};

TEST_F(LocalProxy, ReadsTheGameOnceItConnects) {
    const Proxy proxy, other;
    set_local_proxy(proxy.port());
    EXPECT_FALSE(proxy.reads_us());
    ASSERT_EQ(connect_to(proxy.port()), 0);
    EXPECT_TRUE(proxy.reads_us());
    EXPECT_FALSE(other.reads_us());
}

TEST_F(LocalProxy, OneThatStartsAgainReadsTheGame) {
    const Proxy first, second;
    set_local_proxy(first.port());
    ASSERT_EQ(connect_to(first.port()), 0);
    set_local_proxy(second.port());
    ASSERT_EQ(connect_to(second.port()), 0);
    EXPECT_TRUE(second.reads_us());
    EXPECT_FALSE(first.reads_us());
}

TEST_F(LocalProxy, OtherProgramsAndNoProxyChangeNothing) {
    const Proxy proxy, other;
    ASSERT_EQ(connect_to(proxy.port()), 0);
    EXPECT_FALSE(proxy.reads_us());
    set_local_proxy(proxy.port());
    ASSERT_EQ(connect_to(other.port()), 0);
    EXPECT_FALSE(proxy.reads_us());
    EXPECT_FALSE(other.reads_us());
}

}  // namespace
}  // namespace nightcap::darwin
