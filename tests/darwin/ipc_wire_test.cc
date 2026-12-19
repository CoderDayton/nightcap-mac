// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstddef>
#include <vector>

#include "mach/ipc_wire.h"
#include "mach/mach.h"

namespace nightcap::darwin::testing {
namespace {

using ipc::RightType;
using namespace ipc::wire;

std::vector<std::byte> bytes(std::size_t size, unsigned seed) {
    std::vector<std::byte> out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::byte>((i * 131 + seed) & 0xff);
    return out;
}

// A check-in carrying R, whose queue holds a message carrying a second receive right.
Body check_in_body() {
    Body body;
    body.message.bytes = bytes(64, 1);
    body.message.dest = {RightType::kSend, 0x100000001};
    body.message.reply = {RightType::kSendOnce, 0x100000002};
    body.message.carried = {{28, {RightType::kReceive, 0x100000003}}, {40, {RightType::kNone, ipc::kDead}}};
    body.message.ool = {{48, bytes(300, 2)}};
    body.message.sender = 4242;
    WireMessage queued;
    queued.bytes = bytes(40, 3);
    queued.dest = {RightType::kSend, 0x100000003};
    queued.carried = {{28, {RightType::kReceive, 0x100000004}}};
    body.moved.push_back({0x100000004, 0, 0, 0, 5, 0, {}, {}, {}});
    body.moved.push_back({0x100000003, 2, 1, 7, 5, 0, {}, {RightType::kSendOnce, 0x100000005}, {queued}});
    return body;
}

TEST(DarwinIpcWire, ABodyRoundTripsWithItsQueuesAndRights) {
    const Body body = check_in_body();
    const std::optional<Body> back = decode(encode(body));
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, body);
}

TEST(DarwinIpcWire, ATruncatedBodyIsRejectedAtEveryLength) {
    const std::vector<std::byte> whole = encode(check_in_body());
    for (std::size_t size = 0; size < whole.size(); ++size) {
        EXPECT_FALSE(decode(std::span(whole).first(size)).has_value()) << size;
    }
}

TEST(DarwinIpcWire, ANameOffsetPastTheMessageIsRejected) {
    Body body = check_in_body();
    body.message.carried[0].first = body.message.bytes.size() - 4;  // receive() would write past the end
    EXPECT_FALSE(decode(encode(body)).has_value());
    body = check_in_body();
    body.message.bytes.resize(16);  // shorter than a mach_msg_header_t
    body.message.carried.clear();
    body.message.ool.clear();
    EXPECT_FALSE(decode(encode(body)).has_value());
}

TEST(DarwinIpcWire, AKernelRightRoundTripsAndAnUnknownTypeIsRejected) {
    Body body = check_in_body();
    body.message.carried.push_back({52, {RightType::kKernel, std::uint64_t{0} << 56 | 4321}});
    const std::optional<Body> back = decode(encode(body));
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, body);
    body.message.carried.back().second.type = static_cast<RightType>(static_cast<int>(RightType::kKernel) + 1);
    EXPECT_FALSE(decode(encode(body)).has_value());
}

constexpr std::uint64_t kTaskRight = std::uint64_t{static_cast<std::uint8_t>(mach::Kind::kTask)} << 56;
constexpr std::uint64_t kThreadRight = std::uint64_t{static_cast<std::uint8_t>(mach::Kind::kThread)} << 56;

// pids: the sender, and the tasks the hub let it pass on.
TEST(DarwinIpcWire, AKernelRightNamesOnlyATaskTheHubLetThrough) {
    const auto self = static_cast<std::uint64_t>(::getpid());
    const std::vector<std::uint64_t> just_self = {self}, other = {1}, forwarded = {1, self};
    EXPECT_EQ(kernel_name(kTaskRight | self, just_self), mach::kTaskPort);
    EXPECT_EQ(kernel_name(kTaskRight | self, other), 0u) << "neither sent nor passed on";
    EXPECT_EQ(kernel_name(kTaskRight | self, forwarded), mach::kTaskPort) << "passed on by pid 1";
    const auto tid = static_cast<std::uint32_t>(::gettid());
    EXPECT_NE(kernel_name(kThreadRight | tid, just_self), 0u);
    EXPECT_EQ(kernel_name(kThreadRight | tid, other), 0u) << "not a thread of a task it may name";
}

TEST(DarwinIpcWire, TheHubBlanksOnlyTheTasksItRefuses) {
    Packet packet;
    packet.kind = Kind::kMessage;
    packet.name = "n";
    packet.sent = {7};
    packet.tasks = {11, 22, 33};
    std::optional<Datagram> datagram = pack(packet);
    ASSERT_TRUE(datagram.has_value());
    blank_tasks(*datagram, {true, false, true});
    const std::optional<Packet> back = unpack(*datagram, false);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->tasks, (std::vector<std::uint64_t>{11, 0, 33}));
    EXPECT_EQ(back->sent, packet.sent);
}

TEST(DarwinIpcWire, ATaskNameFailsOnceItsProcessEnds) {
    const pid_t child = ::fork();
    if (child == 0) {
        ::pause();
        ::_exit(0);
    }
    ASSERT_GT(child, 0);
    const mach::Name task = mach::task_port(child);
    ASSERT_EQ(mach::task_pid(task), child);
    ::kill(child, SIGKILL);
    ASSERT_EQ(::waitpid(child, nullptr, 0), child);
    EXPECT_FALSE(mach::task_pid(task).has_value()) << "a later process with this pid would be reached through it";
    EXPECT_FALSE(mach::find_port(task).has_value());
}

Packet message_packet(std::size_t body_size) {
    Packet packet;
    packet.kind = Kind::kMessage;
    packet.id = 0x100000001;
    packet.moved = {0x100000003, 0x100000004};
    packet.body = bytes(body_size, 9);
    return packet;
}

void expect_round_trip(std::size_t body_size, bool through_memfd) {
    int pair[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair), 0);
    const Packet packet = message_packet(body_size);
    std::optional<Datagram> out = pack(packet);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out->fd() >= 0, through_memfd);
    ASSERT_TRUE(send(pair[0], *out, true));
    std::optional<Datagram> in = receive(pair[1], true);
    ASSERT_TRUE(in.has_value());
    EXPECT_EQ(in->fd() >= 0, through_memfd);
    const std::optional<Packet> head = unpack(*in, false);
    ASSERT_TRUE(head.has_value());
    EXPECT_EQ(head->id, packet.id);
    EXPECT_EQ(head->moved, packet.moved);
    EXPECT_TRUE(head->body.empty()) << "the hub routes without the body";
    const std::optional<Packet> full = unpack(*in, true);
    ASSERT_TRUE(full.has_value());
    EXPECT_EQ(full->body, packet.body);
    ::close(pair[0]);
    ::close(pair[1]);
}

TEST(DarwinIpcWire, ASmallBodyTravelsInTheDatagram) { expect_round_trip(kInline, false); }

TEST(DarwinIpcWire, ALargeBodyTravelsInAMemfd) { expect_round_trip(kInline + 1, true); }

TEST(DarwinIpcWire, ABootstrapPacketKeepsItsNameAndRequest) {
    Packet packet;
    packet.kind = Kind::kCheckIn;
    packet.request = 17;
    packet.code = 1103;
    packet.id = 0x200000009;
    packet.name = "com.googlecode.crashpad.child_port_handshake.1.2";
    std::optional<Datagram> out = pack(packet);
    ASSERT_TRUE(out.has_value());
    const std::optional<Packet> back = unpack(*out, true);
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(back->kind, Kind::kCheckIn);
    EXPECT_EQ(back->request, 17u);
    EXPECT_EQ(back->code, 1103);
    EXPECT_EQ(back->id, packet.id);
    EXPECT_EQ(back->name, packet.name);
}

}  // namespace
}  // namespace nightcap::darwin::testing
