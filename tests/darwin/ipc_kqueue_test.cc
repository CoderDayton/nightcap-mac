// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <chrono>
#include <ctime>
#include <thread>

#include "ipc_fixture.h"

namespace nightcap::darwin::testing {
namespace {

using Kevent = abi::kevent;

class DarwinIpcKqueue : public DarwinIpc {
protected:
    void SetUp() override {
        kq_ = fn<int (*)()>("_probe_kqueue")();
        ASSERT_GE(kq_, 0);
    }
    void TearDown() override { EXPECT_EQ(fn<int (*)(int)>("_probe_close")(kq_), 0); }

    int kevent(const Kevent* changes, int nchanges, Kevent* events, int nevents, const timespec* timeout) {
        return fn<int (*)(int, const Kevent*, int, Kevent*, int, const timespec*)>("_probe_kevent")(
            kq_, changes, nchanges, events, nevents, timeout);
    }
    int watch(Port name, int flags) {
        Kevent k{};
        k.ident = name;
        k.filter = static_cast<std::int16_t>(abi::DARWIN_EVFILT_MACHPORT);
        k.flags = static_cast<std::uint16_t>(flags);
        return kevent(&k, 1, nullptr, 0, &kZero) < 0 ? fn<int (*)()>("_probe_errno")() : 0;
    }
    int poll(Kevent* out, const timespec* timeout = &kZero) { return kevent(nullptr, 0, out, 1, timeout); }

    static Port port_set() {
        Port name = 0;
        EXPECT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, &name), abi::DARWIN_KERN_SUCCESS);
        return name;
    }
    static void drop(Port receive) { mod_refs(receive, abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, -1); }
    static void drop_set(Port set) { mod_refs(set, abi::DARWIN_MACH_PORT_RIGHT_PORT_SET, -1); }

    static constexpr timespec kZero{};
    static constexpr timespec kSecond{1, 0};
    int kq_ = -1;
};

// Crashpad's handshake waits this way: a port set under EV_CLEAR.
TEST_F(DarwinIpcKqueue, APortSetReportsEachNewMessageOnceUnderClear) {
    const Port port = receive_right();
    const Port set = port_set();
    ASSERT_EQ(insert_member(port, set), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(watch(set, abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR), 0);
    Kevent out{};
    EXPECT_EQ(poll(&out), 0);

    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 7), abi::DARWIN_MACH_MSG_SUCCESS);
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.ident, set);
    EXPECT_EQ(out.filter, abi::DARWIN_EVFILT_MACHPORT);
    EXPECT_EQ(out.data, port);  // the member that has the message
    EXPECT_EQ(poll(&out), 0);   // still queued, but nothing new

    Simple m{};
    ASSERT_EQ(receive(set, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.value, 7u);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 8), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(poll(&out, &kSecond), 1);
    ASSERT_EQ(receive(set, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    drop(port);
    drop_set(set);
}

TEST_F(DarwinIpcKqueue, AReceiveRightIsLevelTriggeredWithoutClear) {
    const Port port = receive_right();
    ASSERT_EQ(watch(port, abi::DARWIN_EV_ADD), 0);
    Kevent out{};
    EXPECT_EQ(poll(&out), 0);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 1), abi::DARWIN_MACH_MSG_SUCCESS);
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.ident, port);
    EXPECT_EQ(out.data, port);
    EXPECT_EQ(poll(&out), 1);  // reported until received

    Simple m{};
    ASSERT_EQ(receive(port, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(poll(&out), 0);
    ASSERT_EQ(watch(port, abi::DARWIN_EV_DELETE), 0);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 2), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(poll(&out), 0);
    ASSERT_EQ(receive(port, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    drop(port);
}

TEST_F(DarwinIpcKqueue, ASendFromAnotherThreadWakesAWaiter) {
    const Port port = receive_right();
    ASSERT_EQ(watch(port, abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR), 0);
    std::thread sender([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        EXPECT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 3), abi::DARWIN_MACH_MSG_SUCCESS);
    });
    Kevent out{};
    constexpr timespec kFive{5, 0};
    EXPECT_EQ(poll(&out, &kFive), 1);
    sender.join();
    Simple m{};
    EXPECT_EQ(receive(port, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    drop(port);
}

TEST_F(DarwinIpcKqueue, JoiningASetWithAQueuedMessageWakesIt) {
    const Port port = receive_right();
    const Port set = port_set();
    ASSERT_EQ(watch(set, abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR), 0);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 4), abi::DARWIN_MACH_MSG_SUCCESS);
    Kevent out{};
    EXPECT_EQ(poll(&out), 0);
    ASSERT_EQ(insert_member(port, set), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.data, port);
    Simple m{};
    ASSERT_EQ(receive(set, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    drop(port);
    drop_set(set);
}

// xnu's filt_machportattach: ENOENT for no right, ENOTSUP for a right that can't be received on.
TEST_F(DarwinIpcKqueue, OnlyReceiveRightsAndSetsCanBeWatched) {
    EXPECT_EQ(watch(0x7ff0, abi::DARWIN_EV_ADD), abi::DARWIN_ENOENT);
    const Port port = receive_right();
    Port once = 0;
    std::uint32_t type = 0;
    ASSERT_EQ(extract(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND_ONCE, &once, &type), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(watch(once, abi::DARWIN_EV_ADD), abi::DARWIN_ENOTSUP);
    mod_refs(once, abi::DARWIN_MACH_PORT_RIGHT_SEND_ONCE, -1);
    drop(port);
}

// The knote outlives its port: the kqueue just stops reporting it.
// xnu's filt_machportprocess: a watched right destroyed or moved away reports one last EV_EOF.
TEST_F(DarwinIpcKqueue, ADestroyedPortReportsOneLastEof) {
    const Port port = receive_right();
    ASSERT_EQ(watch(port, abi::DARWIN_EV_ADD), 0);
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, 5), abi::DARWIN_MACH_MSG_SUCCESS);
    drop(port);
    Kevent out{};
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.ident, port);
    EXPECT_TRUE(out.flags & abi::DARWIN_EV_EOF);
    EXPECT_EQ(poll(&out), 0);
}

TEST_F(DarwinIpcKqueue, AMovedReceiveRightReportsOneLastEof) {
    const Port port = receive_right();
    const Port carrier = receive_right();
    ASSERT_EQ(watch(port, abi::DARWIN_EV_ADD | abi::DARWIN_EV_CLEAR), 0);
    WithPort m{};
    m.header = {bits(abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND) | abi::DARWIN_MACH_MSGH_BITS_COMPLEX, 0, carrier, 0, 0, 5};
    m.count = 1;
    m.name = port;
    m.disposition = abi::DARWIN_MACH_MSG_TYPE_MOVE_RECEIVE;
    m.type = abi::DARWIN_MACH_MSG_PORT_DESCRIPTOR;
    ASSERT_EQ(msg(&m, abi::DARWIN_MACH_SEND_MSG, 40, 0, 0), abi::DARWIN_MACH_MSG_SUCCESS);
    Kevent out{};
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.ident, port);
    EXPECT_TRUE(out.flags & abi::DARWIN_EV_EOF);
    EXPECT_EQ(poll(&out), 0);

    WithPort got{};
    ASSERT_EQ(msg(&got, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof got, carrier),
              abi::DARWIN_MACH_MSG_SUCCESS);
    drop(got.name);
    drop(carrier);
}

TEST_F(DarwinIpcKqueue, ADestroyedSetReportsOneLastEof) {
    const Port set = port_set();
    ASSERT_EQ(watch(set, abi::DARWIN_EV_ADD), 0);
    drop_set(set);
    Kevent out{};
    ASSERT_EQ(poll(&out, &kSecond), 1);
    EXPECT_EQ(out.ident, set);
    EXPECT_TRUE(out.flags & abi::DARWIN_EV_EOF);
    EXPECT_EQ(poll(&out), 0);
}

}  // namespace
}  // namespace nightcap::darwin::testing

#endif
