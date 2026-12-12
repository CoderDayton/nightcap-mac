// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_ping.h"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <thread>

namespace nightcap::session {
namespace {

constexpr std::int64_t kMs = 1000;
constexpr std::int64_t kSecond = 1'000'000;

std::int64_t MonotonicUs() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return std::int64_t{now.tv_sec} * kSecond + now.tv_nsec / 1000;
}

// Answers binding requests on `address`:3478 as a STUN server does.
class FakeStun {
public:
    explicit FakeStun(const char* address, bool honest = true) : honest_(honest) {
        fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(StunPinger::kPort);
        inet_pton(AF_INET, address, &at.sin_addr);
        bound_ = fd_ >= 0 && bind(fd_, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0;
        timeval wait{0, 50'000};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
        if (bound_) thread_ = std::thread([this] { Serve(); });
    }
    ~FakeStun() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        if (fd_ >= 0) close(fd_);
    }
    bool bound() const { return bound_; }

private:
    void Serve() {
        while (!stop_) {
            std::uint8_t packet[64];
            sockaddr_in from{};
            socklen_t length = sizeof from;
            const ssize_t got = recvfrom(fd_, packet, sizeof packet, 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got != 20 || packet[0] != 0x00 || packet[1] != 0x01) continue;
            packet[0] = 0x01;
            packet[1] = 0x01;
            if (!honest_) packet[19] ^= 0xff;
            sendto(fd_, packet, 20, 0, reinterpret_cast<const sockaddr*>(&from), length);
        }
    }

    int fd_ = -1;
    bool bound_ = false;
    bool honest_ = true;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

std::optional<int> RunFor(StunPinger& pinger, std::int64_t length) {
    const std::int64_t deadline = MonotonicUs() + length;
    std::optional<int> ms;
    while (!ms && MonotonicUs() < deadline) {
        pinger.Tick(MonotonicUs());
        ms = pinger.EstimateMs(MonotonicUs());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return ms;
}

TEST(SteadyPingTest, ASingleJumpDoesNotShow) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 6; ++i, now += 250 * kMs) steady.Feed(now, 50);
    EXPECT_EQ(steady.Feed(now, 400), 50);
    now += 250 * kMs;
    EXPECT_EQ(steady.Feed(now, 52), 50);
}

TEST(SteadyPingTest, ALastingChangeShows) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 8; ++i, now += 250 * kMs) steady.Feed(now, 50);
    std::optional<int> shown;
    for (int i = 0; i < 8; ++i, now += 250 * kMs) shown = steady.Feed(now, 120);
    EXPECT_EQ(shown, 120);
}

TEST(SteadyPingTest, AGapKeepsTheLastValueThenClears) {
    SteadyPing steady;
    std::int64_t now = 0;
    for (int i = 0; i < 4; ++i, now += 250 * kMs) steady.Feed(now, 60);
    EXPECT_EQ(steady.Feed(now + 2 * kSecond, std::nullopt), 60);
    EXPECT_EQ(steady.Feed(now + SteadyPing::kHoldUs + kSecond, std::nullopt), std::nullopt);
}

TEST(SteadyPingTest, ResetForgetsTheOldServer) {
    SteadyPing steady;
    steady.Feed(0, 60);
    steady.Reset();
    EXPECT_EQ(steady.Feed(kMs, std::nullopt), std::nullopt);
}

TEST(StunPingTest, NothingWithoutAServer) {
    StunPinger pinger;
    pinger.Tick(MonotonicUs());
    EXPECT_EQ(pinger.EstimateMs(MonotonicUs()), std::nullopt);
}

TEST(StunPingTest, FindsTheStunServerBesideTheGameServerAndTimesIt) {
    FakeStun stun("127.0.0.70");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.0.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.0.33", 51031)));
    const std::optional<int> ms = RunFor(pinger, 3 * kSecond);
    ASSERT_TRUE(ms) << "no binding response";
    EXPECT_LT(*ms, 50);
    ASSERT_TRUE(pinger.Responder());
    EXPECT_EQ(pinger.Responder()->AddressText(), "127.0.0.70");
}

TEST(StunPingTest, ABlockWithoutAStunServerGivesNothing) {
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.1.33", 51031)));
    EXPECT_EQ(RunFor(pinger, 500 * kMs), std::nullopt);
}

TEST(StunPingTest, AReplyToNoRequestOfOursIsIgnored) {
    FakeStun stun("127.0.2.70", false);
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.2.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.2.33", 51031)));
    EXPECT_EQ(RunFor(pinger, 500 * kMs), std::nullopt);
}

TEST(StunPingTest, AnOldReplyGoesStale) {
    FakeStun stun("127.0.3.70");
    ASSERT_TRUE(stun.bound()) << "port 3478 is taken on 127.0.3.70";
    StunPinger pinger;
    ASSERT_TRUE(pinger.Target(*ParseEndpoint("127.0.3.33", 51031)));
    ASSERT_TRUE(RunFor(pinger, 3 * kSecond));
    EXPECT_EQ(pinger.EstimateMs(MonotonicUs() + StunPinger::kStaleUs + kSecond), std::nullopt);
}

TEST(StunPingTest, AnIpv6ServerIsNotPinged) {
    StunPinger pinger;
    EXPECT_FALSE(pinger.Target(*ParseEndpoint("2001:db8::1", 51031)));
}

}
}
