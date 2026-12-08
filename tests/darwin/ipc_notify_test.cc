// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

#include "ipc_fixture.h"

namespace nightcap::darwin::testing {
namespace {

constexpr std::uint32_t kReceive = abi::DARWIN_MACH_PORT_RIGHT_RECEIVE;
constexpr std::uint32_t kMakeSendOnce = abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE;

struct NameNotification {
    Header header;
    std::uint64_t ndr;
    std::uint32_t value;  // not_count or not_port
    std::uint8_t trailer[68];
};

TEST_F(DarwinIpc, NoSendersNotification) {
    const Port port = receive_right();
    const Port notify = receive_right();
    const Port send = make_send(port);
    Port previous = 1;
    ASSERT_EQ(request(port, abi::DARWIN_MACH_NOTIFY_NO_SENDERS, 0, notify, kMakeSendOnce, &previous),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(previous, 0u);
    Simple none{};
    EXPECT_EQ(receive(notify, &none), abi::DARWIN_MACH_RCV_TIMED_OUT) << "a sender is left";
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS);
    NameNotification n{};
    ASSERT_EQ(msg(&n, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof n, notify),
              abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(n.header.id, abi::DARWIN_MACH_NOTIFY_NO_SENDERS);
    EXPECT_EQ(n.header.size, 36u);
    EXPECT_EQ(n.header.local, notify);
    EXPECT_EQ(n.header.bits, bits(0, 18));
    EXPECT_EQ(n.value, 1u) << "make-send count";
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(notify, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, DeadNameNotification) {
    const Port port = receive_right();
    const Port notify = receive_right();
    const Port send = make_send(port);
    Port previous = 1;
    ASSERT_EQ(request(send, abi::DARWIN_MACH_NOTIFY_DEAD_NAME, 0, notify, kMakeSendOnce, &previous),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    NameNotification n{};
    ASSERT_EQ(msg(&n, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof n, notify),
              abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(n.header.id, abi::DARWIN_MACH_NOTIFY_DEAD_NAME);
    EXPECT_EQ(n.value, send);
    EXPECT_EQ(send_value(send, abi::DARWIN_MACH_MSG_TYPE_COPY_SEND, 0), abi::DARWIN_MACH_SEND_INVALID_DEST);
    EXPECT_EQ(mod_refs(send, abi::DARWIN_MACH_PORT_RIGHT_DEAD_NAME, 0), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS) << "the notification added a reference";
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_INVALID_NAME);
    EXPECT_EQ(mod_refs(notify, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, SendOnceRights) {
    const Port port = receive_right();
    Port once = 0;
    std::uint32_t type = 0;
    ASSERT_EQ(extract(port, kMakeSendOnce, &once, &type), abi::DARWIN_KERN_SUCCESS);
    EXPECT_NE(once, port) << "each send-once right has its own name";
    EXPECT_EQ(type, 18u);
    ASSERT_EQ(send_value(once, abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE, 5), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(send_value(once, abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE, 6), abi::DARWIN_MACH_SEND_INVALID_DEST)
        << "used up";
    Simple m{};
    ASSERT_EQ(receive(port, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.header.bits, bits(0, 18));

    ASSERT_EQ(extract(port, kMakeSendOnce, &once, &type), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(once, abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE, -1), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(receive(port, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.header.id, abi::DARWIN_MACH_NOTIFY_SEND_ONCE) << "destroying an unused send-once right";
    EXPECT_EQ(m.header.size, 24u);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, PortDestroyedReturnsTheReceiveRight) {
    const Port port = receive_right();
    const Port notify = receive_right();
    const Port send = make_send(port);
    ASSERT_EQ(send_value(send, abi::DARWIN_MACH_MSG_TYPE_COPY_SEND, 77), abi::DARWIN_MACH_MSG_SUCCESS);
    Port previous = 1;
    ASSERT_EQ(request(port, abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED, 0, notify, kMakeSendOnce, &previous),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(request(port, abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED, 1, notify, kMakeSendOnce, &previous),
              abi::DARWIN_KERN_INVALID_VALUE);
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    WithPort n{};
    ASSERT_EQ(msg(&n, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof n, notify),
              abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(n.header.id, abi::DARWIN_MACH_NOTIFY_PORT_DESTROYED);
    EXPECT_NE(n.header.bits & abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 0u);
    EXPECT_EQ(n.disposition, 16u);
    EXPECT_EQ(n.name, send) << "the receive right rejoins its send rights' name";
    Simple m{};
    ASSERT_EQ(receive(n.name, &m), abi::DARWIN_MACH_MSG_SUCCESS) << "the port and its queue survived";
    EXPECT_EQ(m.value, 77u);
    EXPECT_EQ(mod_refs(n.name, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(notify, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, PortSetsReceiveFromAnyMember) {
    Port set = 0;
    ASSERT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, &set), abi::DARWIN_KERN_SUCCESS);
    const Port a = receive_right(), b = receive_right();
    ASSERT_EQ(insert_member(a, set), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(insert_member(b, set), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(insert_member(b, set), abi::DARWIN_KERN_ALREADY_IN_SET);
    EXPECT_EQ(insert_member(set, a), abi::DARWIN_KERN_INVALID_RIGHT);
    Simple m{};
    EXPECT_EQ(receive(a, &m), abi::DARWIN_MACH_RCV_IN_SET);
    ASSERT_EQ(send_value(b, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 2), abi::DARWIN_MACH_MSG_SUCCESS);
    ASSERT_EQ(receive(set, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.header.local, b);

    std::atomic<int> result = -1;
    std::uint32_t value = 0;
    std::thread waiter([&] {
        attach_thread();
        Simple got{};
        result = msg(&got, abi::DARWIN_MACH_RCV_MSG, 0, sizeof got, set);
        value = got.value;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ASSERT_EQ(send_value(a, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 3), abi::DARWIN_MACH_MSG_SUCCESS);
    waiter.join();
    EXPECT_EQ(result, abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(value, 3u);

    std::thread orphan([&] {
        attach_thread();
        Simple got{};
        result = msg(&got, abi::DARWIN_MACH_RCV_MSG, 0, sizeof got, set);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(mod_refs(set, abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, -1), abi::DARWIN_KERN_SUCCESS);
    orphan.join();
    EXPECT_EQ(result, abi::DARWIN_MACH_RCV_PORT_DIED);
    EXPECT_EQ(receive(a, &m), abi::DARWIN_MACH_RCV_TIMED_OUT) << "out of the set again";
    EXPECT_EQ(mod_refs(a, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(b, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpc, ReceiverSeesItsPortDie) {
    const Port port = receive_right();
    std::atomic<int> result = -1;
    std::thread waiter([&] {
        attach_thread();
        Simple got{};
        result = msg(&got, abi::DARWIN_MACH_RCV_MSG, 0, sizeof got, port);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    waiter.join();
    EXPECT_EQ(result, abi::DARWIN_MACH_RCV_PORT_DIED);
}

}  // namespace
}  // namespace nightcap::darwin::testing

#endif
