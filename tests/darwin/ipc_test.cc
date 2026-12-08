// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <unistd.h>

#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include "ipc_fixture.h"

namespace nightcap::darwin::testing {
namespace {

constexpr std::uint32_t kSend = abi::DARWIN_MACH_PORT_RIGHT_SEND;
constexpr std::uint32_t kReceive = abi::DARWIN_MACH_PORT_RIGHT_RECEIVE;
constexpr std::uint32_t kCopySend = abi::DARWIN_MACH_MSG_TYPE_COPY_SEND;

TEST_F(DarwinIpc, RightsAreCounted) {
    const Port port = receive_right();
    EXPECT_EQ(mod_refs(port, kSend, 0), abi::DARWIN_KERN_INVALID_RIGHT) << "a receive right holds no send refs";
    Port send = 0;
    std::uint32_t type = 0;
    ASSERT_EQ(extract(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, &send, &type), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(send, port) << "send and receive rights share a name";
    EXPECT_EQ(type, 17u);
    EXPECT_EQ(mod_refs(port, kSend, 2), abi::DARWIN_KERN_SUCCESS);
    for (int i = 0; i < 3; ++i) EXPECT_EQ(deallocate(port), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(port), abi::DARWIN_KERN_INVALID_RIGHT) << "only the receive right is left";
    EXPECT_EQ(mod_refs(port, kReceive, -2), abi::DARWIN_KERN_INVALID_VALUE);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(port), abi::DARWIN_KERN_INVALID_NAME);
    EXPECT_EQ(mod_refs(0, kSend, -1), abi::DARWIN_KERN_SUCCESS) << "MACH_PORT_NULL";

    Port set = 0, dead = 0, bad = 0;
    ASSERT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, &set), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(set), abi::DARWIN_KERN_INVALID_RIGHT);
    EXPECT_EQ(mod_refs(set, abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, -1), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_DEAD_NAME, &dead), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(dead), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(dead), abi::DARWIN_KERN_INVALID_NAME);
    EXPECT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_SEND, &bad), abi::DARWIN_KERN_INVALID_VALUE);
}

TEST_F(DarwinIpc, RoundTripAcrossThreads) {
    const Port service = receive_right();
    const Port send = make_send(service);
    const Port reply_port = receive_right();
    std::thread server([&] {
        attach_thread();
        Simple request{};
        ASSERT_EQ(msg(&request, abi::DARWIN_MACH_RCV_MSG, 0, sizeof request, service), abi::DARWIN_MACH_MSG_SUCCESS);
        EXPECT_EQ(request.header.local, service);
        EXPECT_EQ(request.header.bits, bits(18, 17)) << "reply is a send-once right, dest came as a send right";
        EXPECT_EQ(request.header.size, 28u);
        EXPECT_EQ(request.header.id, 1000);
        std::uint32_t trailer[2];
        std::memcpy(trailer, request.trailer, sizeof trailer);
        EXPECT_EQ(trailer[0], 0u);
        EXPECT_EQ(trailer[1], 8u) << "the minimum trailer";
        EXPECT_EQ(send_value(request.header.remote, abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE, request.value + 1),
                  abi::DARWIN_MACH_MSG_SUCCESS);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ASSERT_EQ(send_value(send, kCopySend, 41, reply_port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE),
              abi::DARWIN_MACH_MSG_SUCCESS);
    Simple reply{};
    EXPECT_EQ(receive(reply_port, &reply, 5000), abi::DARWIN_MACH_MSG_SUCCESS);
    server.join();
    EXPECT_EQ(reply.value, 42u);
    EXPECT_EQ(reply.header.bits, bits(0, 18));
    EXPECT_EQ(reply.header.remote, 0u);
    EXPECT_EQ(mod_refs(service, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS) << "the send right is a dead name now";
    EXPECT_EQ(mod_refs(reply_port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, TimeoutsAndQueueLimit) {
    const Port port = receive_right();
    const Port send = make_send(port);
    Simple m{};
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(receive(port, &m, 50), abi::DARWIN_MACH_RCV_TIMED_OUT);
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(45));
    EXPECT_EQ(receive(port, &m), abi::DARWIN_MACH_RCV_TIMED_OUT) << "a zero timeout polls";

    for (std::uint32_t i = 0; i < 5; ++i) ASSERT_EQ(send_value(send, kCopySend, i), abi::DARWIN_MACH_MSG_SUCCESS);
    Simple extra{};
    extra.header = {bits(kCopySend), 0, send, 0, 0, 1};
    EXPECT_EQ(msg(&extra, abi::DARWIN_MACH_SEND_MSG | abi::DARWIN_MACH_SEND_TIMEOUT, 28, 0, 0, 30),
              abi::DARWIN_MACH_SEND_TIMED_OUT)
        << "the default queue limit is 5";
    std::thread late([&] {
        attach_thread();
        EXPECT_EQ(send_value(send, kCopySend, 5), abi::DARWIN_MACH_MSG_SUCCESS) << "blocks until there is room";
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    for (std::uint32_t i = 0; i < 6; ++i) {
        ASSERT_EQ(receive(port, &m, 2000), abi::DARWIN_MACH_MSG_SUCCESS);
        EXPECT_EQ(m.value, i) << "in order";
    }
    late.join();
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, LargeMessagesAndTrailers) {
    const Port port = receive_right();
    const Port send = make_send(port);
    ASSERT_EQ(send_value(send, kCopySend, 7), abi::DARWIN_MACH_MSG_SUCCESS);
    Simple m{};
    EXPECT_EQ(
        msg(&m, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT | abi::DARWIN_MACH_RCV_LARGE, 0, 30, port),
        abi::DARWIN_MACH_RCV_TOO_LARGE);
    EXPECT_EQ(m.header.size, 28u) << "RCV_LARGE reports the size and keeps the message";
    const int audit = abi::DARWIN_MACH_RCV_TRAILER_AUDIT << 24;
    ASSERT_EQ(receive(port, &m, 0, audit), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.value, 7u);
    std::uint32_t trailer[13];
    std::memcpy(trailer, m.trailer, sizeof trailer);
    EXPECT_EQ(trailer[1], 52u);
    EXPECT_EQ(trailer[3], geteuid());
    EXPECT_EQ(trailer[10], static_cast<std::uint32_t>(getpid())) << "audit token pid";
    const std::uint32_t first_seqno = trailer[2];

    ASSERT_EQ(send_value(send, kCopySend, 8), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(msg(&m, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, 30, port),
              abi::DARWIN_MACH_RCV_TOO_LARGE);
    EXPECT_EQ(receive(port, &m), abi::DARWIN_MACH_RCV_TIMED_OUT) << "without RCV_LARGE the message is destroyed";
    ASSERT_EQ(send_value(send, kCopySend, 9), abi::DARWIN_MACH_MSG_SUCCESS);
    ASSERT_EQ(receive(port, &m, 0, abi::DARWIN_MACH_RCV_TRAILER_SEQNO << 24), abi::DARWIN_MACH_MSG_SUCCESS);
    std::memcpy(trailer, m.trailer, 12);
    EXPECT_EQ(trailer[1], 12u);
    EXPECT_EQ(trailer[2], first_seqno + 1);
    EXPECT_EQ(receive(port, &m, 0, 1 << 28), abi::DARWIN_MACH_RCV_INVALID_TRAILER);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, SendAndReceiveErrors) {
    EXPECT_EQ(send_value(0x7f0003, kCopySend, 0), abi::DARWIN_MACH_SEND_INVALID_DEST);
    EXPECT_EQ(send_value(fn<Port (*)()>("_probe_task_self")(), kCopySend, 0), abi::DARWIN_MACH_SEND_INVALID_DEST)
        << "kernel objects are not queues";
    EXPECT_EQ(send_value(fn<Port (*)()>("_probe_bootstrap_port")(), kCopySend, 0), abi::DARWIN_MACH_SEND_INVALID_DEST);
    const Port port = receive_right();
    EXPECT_EQ(send_value(port, kCopySend, 0), abi::DARWIN_MACH_SEND_INVALID_DEST) << "no send right to copy";
    EXPECT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 0, 0x7f0003, kCopySend),
              abi::DARWIN_MACH_SEND_INVALID_REPLY);
    Simple m{};
    m.header = {bits(abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND), 0, port, 0, 0, 0};
    EXPECT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 20, 0, 0), abi::DARWIN_MACH_SEND_MSG_TOO_SMALL);
    EXPECT_EQ(receive(0x7f0003, &m), abi::DARWIN_MACH_RCV_INVALID_NAME);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 3), abi::DARWIN_MACH_MSG_SUCCESS);
    // Combined send and receive, as MIG clients call it.
    m.header = {bits(abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND), 0, port, 0, 0, 2};
    m.value = 4;
    EXPECT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG | abi::DARWIN_MACH_RCV_MSG, 28, sizeof m, port),
              abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.value, 3u) << "the receive takes the older message";
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, DescriptorsCarryRights) {
    const Port port = receive_right();
    const Port carried = receive_right();
    WithPort m{};
    m.header = {bits(abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND) | abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 0, port, 0, 0, 5};
    m.count = 1;
    m.name = carried;
    m.disposition = abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE;
    m.type = abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR;
    ASSERT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 40, 0, 0), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(mod_refs(carried, kReceive, 0), abi::DARWIN_KERN_INVALID_NAME) << "the right left with the message";
    WithPort got{};
    ASSERT_EQ(msg(&got, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof got, port),
              abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(got.disposition, 16u) << "MACH_MSG_TYPE_PORT_RECEIVE";
    EXPECT_NE(got.name, 0u);
    EXPECT_NE(got.name, carried) << "names are never reused";
    EXPECT_EQ(mod_refs(got.name, kReceive, 0), abi::DARWIN_KERN_SUCCESS);
    fn<void (*)(void*)>("_probe_msg_destroy")(&got);
    EXPECT_EQ(mod_refs(got.name, kReceive, 0), abi::DARWIN_KERN_INVALID_NAME) << "mach_msg_destroy dropped it";

    m.name = 0x7f0003;
    EXPECT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 40, 0, 0), abi::DARWIN_MACH_SEND_INVALID_RIGHT);
    m.name = carried;
    m.type = 9;
    EXPECT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 40, 0, 0), abi::DARWIN_MACH_SEND_INVALID_TYPE);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, OutOfLineDataIsCopied) {
    struct [[gnu::packed]] Ool {
        Header header;
        std::uint32_t count;
        std::uint64_t address;
        std::uint8_t deallocate, copy, pad, type;
        std::uint32_t size;
        std::uint8_t trailer[68];
    };
    const Port port = receive_right();
    std::vector<std::uint8_t> data(5000);
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i * 7);
    Ool m{};
    m.header = {bits(abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND) | abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 0, port, 0, 0, 6};
    m.count = 1;
    m.address = reinterpret_cast<std::uint64_t>(data.data());
    m.type = abi::DARWIN_MACH_MSG_OOL_DESCRIPTOR;
    m.size = 5000;
    ASSERT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 44, 0, 0), abi::DARWIN_MACH_MSG_SUCCESS);
    data.assign(data.size(), 0);
    Ool got{};
    ASSERT_EQ(msg(&got, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof got, port),
              abi::DARWIN_MACH_MSG_SUCCESS);
    const std::uint64_t address = got.address;
    ASSERT_NE(address, 0u);
    EXPECT_NE(address, reinterpret_cast<std::uint64_t>(data.data()));
    EXPECT_EQ(address % static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE)), 0u) << "fresh pages";
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(address);
    EXPECT_EQ(bytes[4999], static_cast<std::uint8_t>(4999 * 7)) << "copied when sent";
    fn<void (*)(void*)>("_probe_msg_destroy")(&got);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

}  // namespace
}  // namespace nightcap::darwin::testing

#endif
