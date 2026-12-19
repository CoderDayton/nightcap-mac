// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <cstring>
#include <string>
#include <thread>

#include "ipc_fixture.h"
#include "mach/mach.h"

namespace nightcap::darwin::testing {
namespace {

constexpr std::uint32_t kReceive = abi::DARWIN_MACH_PORT_RIGHT_RECEIVE;
constexpr int kHost = 0, kTask = 1, kThread = 2;
// What the client registers: EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES, x86_THREAD_STATE.
constexpr int kBehavior = static_cast<int>(0x80000003u);
constexpr int kFlavor = abi::DARWIN_x86_THREAD_STATE;
constexpr std::uint32_t kCrash = abi::DARWIN_EXC_MASK_CRASH, kResource = abi::DARWIN_EXC_MASK_RESOURCE;
constexpr std::uint32_t kGuard = abi::DARWIN_EXC_MASK_GUARD;

constexpr int kDefault = abi::DARWIN_EXCEPTION_DEFAULT;

#pragma pack(push, 4)
struct RaiseReply {  // MIG packs it to 4, so 36 bytes
    Header header;
    std::uint64_t ndr;
    int result;
};
#pragma pack(pop)

struct Handlers {
    std::uint32_t masks[32] = {}, count = 32;
    Port ports[32] = {};
    int behaviors[32] = {}, flavors[32] = {};
};

class DarwinIpcExceptions : public DarwinIpc {
protected:
    static int set(int target, std::uint32_t mask, Port port, int behavior = kBehavior, int flavor = kFlavor) {
        return fn<int (*)(int, Port, std::uint32_t, Port, int, int)>("_probe_set_exc")(target, thread(), mask, port,
                                                                                       behavior, flavor);
    }
    static int get(int target, std::uint32_t mask, Handlers& out) {
        return fn<int (*)(int, Port, std::uint32_t, std::uint32_t*, std::uint32_t*, Port*, int*, int*)>(
            "_probe_get_exc")(target, thread(), mask, out.masks, &out.count, out.ports, out.behaviors, out.flavors);
    }
    static int swap(int target, std::uint32_t mask, Port port, int behavior, int flavor, Handlers& out) {
        return fn<int (*)(int, Port, std::uint32_t, Port, int, int, std::uint32_t*, std::uint32_t*, Port*, int*, int*)>(
            "_probe_swap_exc")(target, thread(), mask, port, behavior, flavor, out.masks, &out.count, out.ports,
                               out.behaviors, out.flavors);
    }
    static Port thread() { return fn<Port (*)()>("_probe_thread_self")(); }
    // Answers one exception_raise on port with KERN_SUCCESS, keeping the thread port it carried.
    static std::thread answer_one(Port port, Port* carried) {
        return std::thread([port, carried] {
            struct {
                Header header;
                std::uint8_t body[512];
            } in{};
            if (msg(&in, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT, 0, sizeof in, port, 5000) != 0)
                return;
            std::memcpy(carried, in.body + 4, sizeof *carried);  // the first descriptor, after the count
            RaiseReply reply{
                {abi::DARWIN_MACH_MSG_TYPE_MOVE_SEND_ONCE, sizeof(RaiseReply), in.header.remote, 0, 0,
                 in.header.id + 100},
                0x100000000,
                abi::DARWIN_KERN_SUCCESS};
            msg(&reply, abi::DARWIN_MACH_SEND_MSG, sizeof reply, 0, 0);
        });
    }
    static int raise_breakpoint() {
        abi::darwin_mcontext64 state{};
        return mach::raise_exception(abi::DARWIN_EXC_BREAKPOINT, abi::DARWIN_EXC_I386_BPT, 0, state);
    }
    static int get_state(Port thread, int flavor, std::uint32_t* state, std::uint32_t* count) {
        return fn<int (*)(Port, int, std::uint32_t*, std::uint32_t*)>("_probe_get_state")(thread, flavor, state, count);
    }
};

TEST_F(DarwinIpcExceptions, PortsSetGetAndSwap) {
    for (const int target : {kTask, kHost, kThread}) {
        SCOPED_TRACE(target);
        const Port port = receive_right();
        const Port send = make_send(port);
        ASSERT_EQ(set(target, kCrash | kResource, send), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(deallocate(send), abi::DARWIN_KERN_SUCCESS) << "the target keeps its own send right";

        Handlers h;
        ASSERT_EQ(get(target, kCrash | kResource | kGuard, h), abi::DARWIN_KERN_SUCCESS);
        ASSERT_EQ(h.count, 2u) << "one entry per distinct handler, the unset slot included";
        EXPECT_EQ(h.masks[0], kCrash | kResource);
        EXPECT_EQ(h.ports[0], port);
        EXPECT_EQ(h.behaviors[0], kBehavior);
        EXPECT_EQ(h.flavors[0], kFlavor);
        EXPECT_EQ(h.masks[1], kGuard);
        EXPECT_EQ(h.ports[1], 0u);
        EXPECT_EQ(deallocate(h.ports[0]), abi::DARWIN_KERN_SUCCESS) << "handlers come back as new send rights";

        Handlers old;
        const Port other = receive_right();
        ASSERT_EQ(
            swap(target, kCrash, make_send(other), abi::DARWIN_EXCEPTION_DEFAULT, abi::DARWIN_x86_THREAD_STATE64, old),
            abi::DARWIN_KERN_SUCCESS);
        ASSERT_EQ(old.count, 1u);
        EXPECT_EQ(old.ports[0], port);
        EXPECT_EQ(deallocate(old.ports[0]), abi::DARWIN_KERN_SUCCESS);
        Handlers now;
        now.count = 1;
        ASSERT_EQ(get(target, kCrash | kResource, now), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(now.count, 1u) << "truncated to the caller's count";
        EXPECT_EQ(now.ports[0], other);
        EXPECT_EQ(deallocate(now.ports[0]), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(deallocate(other), abi::DARWIN_KERN_SUCCESS);

        ASSERT_EQ(set(target, kCrash | kResource, 0), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(mod_refs(port, abi::DARWIN_MACH_PORT_RIGHT_SEND, 0), abi::DARWIN_KERN_INVALID_RIGHT)
            << "no send rights left in the space";
        EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(mod_refs(other, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    }
    EXPECT_EQ(set(kTask, 0x4000, 0), abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(set(kTask, 0x3ffe, 0), abi::DARWIN_KERN_SUCCESS) << "the client's ExcMaskValid";
    EXPECT_EQ(set(kTask, kCrash, 0, 9), abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(set(kTask, kCrash, 0, kBehavior, 14), abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(set(kTask, kCrash, 0x7f0003), abi::DARWIN_MACH_SEND_INVALID_RIGHT);
}

TEST_F(DarwinIpcExceptions, AnAbandonedRaiseLeavesLaterOnesWorking) {
    mach::set_exception_answer_wait(1);
    const Port silent = receive_right();
    ASSERT_EQ(set(kTask, abi::DARWIN_EXC_MASK_BREAKPOINT, make_send(silent), kDefault), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(raise_breakpoint(), abi::DARWIN_KERN_FAILURE) << "nobody answers";
    ASSERT_EQ(mod_refs(silent, kReceive, -1), abi::DARWIN_KERN_SUCCESS);  // ends the raise still out

    const Port answering = receive_right();
    ASSERT_EQ(set(kTask, abi::DARWIN_EXC_MASK_BREAKPOINT, make_send(answering), kDefault), abi::DARWIN_KERN_SUCCESS);
    Port carried = 0;
    std::thread handler = answer_one(answering, &carried);
    EXPECT_EQ(raise_breakpoint(), abi::DARWIN_KERN_SUCCESS);
    handler.join();
    EXPECT_NE(carried, 0u);
    EXPECT_EQ(set(kTask, abi::DARWIN_EXC_MASK_BREAKPOINT, 0, kDefault), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(answering, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    mach::set_exception_answer_wait(10);
}

TEST_F(DarwinIpcExceptions, ARaiseLeavesNoNameForAThreadThatHadNone) {
    const Port answering = receive_right();
    ASSERT_EQ(set(kTask, abi::DARWIN_EXC_MASK_BREAKPOINT, make_send(answering), kDefault), abi::DARWIN_KERN_SUCCESS);
    Port carried = 0;
    std::thread handler = answer_one(answering, &carried);
    std::thread([] { EXPECT_EQ(raise_breakpoint(), abi::DARWIN_KERN_SUCCESS); }).join();
    handler.join();
    ASSERT_NE(carried, 0u);
    EXPECT_FALSE(mach::find_port(carried).has_value()) << "a later thread with the same tid would get it";
    EXPECT_EQ(set(kTask, abi::DARWIN_EXC_MASK_BREAKPOINT, 0, kDefault), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(mod_refs(answering, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpcExceptions, AThreadsPortsEndWithIt) {
    const Port port = receive_right();
    const Port send = make_send(port);
    std::thread([send] {
        EXPECT_EQ(set(kThread, abi::DARWIN_EXC_MASK_ARITHMETIC, send, kDefault), abi::DARWIN_KERN_SUCCESS);
        EXPECT_TRUE(mach::exception_armed(abi::DARWIN_EXC_ARITHMETIC));
    }).join();
    EXPECT_FALSE(mach::exception_armed(abi::DARWIN_EXC_ARITHMETIC));
    EXPECT_EQ(mod_refs(port, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinIpcExceptions, ThreadStateOfTheCaller) {
    std::uint32_t state[44] = {};
    std::uint32_t count = abi::DARWIN_x86_THREAD_STATE64_COUNT;
    unsigned long frame[2] = {};
    ASSERT_EQ(fn<int (*)(std::uint32_t*, std::uint32_t*, unsigned long*)>("_probe_state_here")(state, &count, frame),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, 42u);
    abi::darwin_x86_thread_state64 ts{};
    std::memcpy(&ts, state, sizeof ts);
    const auto here = reinterpret_cast<std::uint64_t>(fn<void (*)()>("_probe_state_here"));
    EXPECT_EQ(ts.__rbp, frame[0]);
    EXPECT_GT(ts.__rip, here) << "inside the caller, after its call";
    EXPECT_LT(ts.__rip, here + 0x100);
    EXPECT_LT(ts.__rsp, frame[0]);
    EXPECT_GT(ts.__rsp, frame[0] - 0x200);

    count = abi::DARWIN_x86_THREAD_STATE_COUNT;
    ASSERT_EQ(get_state(thread(), abi::DARWIN_x86_THREAD_STATE, state, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, 44u);
    EXPECT_EQ(state[0], static_cast<std::uint32_t>(abi::DARWIN_x86_THREAD_STATE64));
    EXPECT_EQ(state[1], 42u);

    std::uint32_t fp[133] = {};
    count = abi::DARWIN_x86_FLOAT_STATE64_COUNT;
    ASSERT_EQ(get_state(thread(), abi::DARWIN_x86_FLOAT_STATE64, fp, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, 131u);
    std::uint16_t fcw = 0;
    std::memcpy(&fcw, reinterpret_cast<const char*>(fp) + 8, sizeof fcw);
    EXPECT_EQ(fcw & 0x3f, 0x3f) << "x87 exceptions masked";
    EXPECT_EQ(fp[2 + 6] & 0x1f80, 0x1f80u) << "MXCSR exceptions masked";

    count = abi::DARWIN_x86_EXCEPTION_STATE_COUNT;
    EXPECT_EQ(get_state(thread(), abi::DARWIN_x86_EXCEPTION_STATE, state, &count), abi::DARWIN_KERN_SUCCESS);
    count = abi::DARWIN_x86_DEBUG_STATE64_COUNT;
    EXPECT_EQ(get_state(thread(), abi::DARWIN_x86_DEBUG_STATE64, state, &count), abi::DARWIN_KERN_SUCCESS);
    count = 10;
    EXPECT_EQ(get_state(thread(), abi::DARWIN_x86_THREAD_STATE64, state, &count), abi::DARWIN_KERN_INVALID_ARGUMENT);
    count = 44;
    EXPECT_EQ(get_state(thread(), 99, state, &count), abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(get_state(0x7f0003, 4, state, &count), abi::DARWIN_MACH_SEND_INVALID_DEST);

    std::thread([&] {
        attach_thread();
        count = 44;
        EXPECT_EQ(get_state(thread(), 4, state, &count), abi::DARWIN_KERN_SUCCESS) << "any thread may ask for its own";
    }).join();
    const Port me = thread();
    std::thread([&] {
        attach_thread();
        count = 44;
        EXPECT_EQ(get_state(me, 4, state, &count), abi::DARWIN_KERN_FAILURE) << "another thread's registers";
    }).join();
}

TEST_F(DarwinIpcExceptions, BootstrapIsItsOwnLaunchd) {
    EXPECT_NE(fn<Port (*)()>("_probe_bootstrap_port")(), 0u);
    const auto check_in = fn<int (*)(const char*, Port*)>("_probe_check_in");
    const auto look_up = fn<int (*)(const char*, Port*)>("_probe_look_up");
    Port port = 0;
    EXPECT_EQ(look_up("org.nightcap.test.missing", &port), 1102) << "BOOTSTRAP_UNKNOWN_SERVICE";
    Port service = 0;
    ASSERT_EQ(check_in("org.nightcap.test.service", &service), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(check_in("org.nightcap.test.service", &port), 1103) << "BOOTSTRAP_SERVICE_ACTIVE";
    ASSERT_EQ(look_up("org.nightcap.test.service", &port), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(port, service) << "one space: the send right joins the receive right's name";
    ASSERT_EQ(send_value(port, abi::DARWIN_MACH_MSG_TYPE_COPY_SEND, 9), abi::DARWIN_MACH_MSG_SUCCESS);
    Simple m{};
    ASSERT_EQ(receive(service, &m), abi::DARWIN_MACH_MSG_SUCCESS);
    EXPECT_EQ(m.value, 9u);
    EXPECT_EQ(look_up(std::string(200, 'x').c_str(), &port), 1104) << "longer than name_t";
    EXPECT_EQ(mod_refs(service, kReceive, -1), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(service), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(look_up("org.nightcap.test.service", &port), 1102) << "the service died with its receive right";

    const auto strerror = fn<const char* (*)(int)>("_probe_bootstrap_strerror");
    EXPECT_STREQ(strerror(0), "Success");
    EXPECT_STREQ(strerror(1102), "Unknown service name");
    EXPECT_STREQ(strerror(1103), "Service is active");
    EXPECT_STREQ(strerror(abi::DARWIN_KERN_INVALID_ARGUMENT), "(os/kern) invalid argument");
}

TEST_F(DarwinIpcExceptions, MigReplyPortPerThread) {
    const auto reply = fn<Port (*)()>("_probe_reply_port");
    const Port mine = reply();
    EXPECT_NE(mine, 0u);
    EXPECT_EQ(reply(), mine);
    fn<void (*)(Port)>("_probe_put_reply_port")(mine);
    EXPECT_EQ(reply(), mine);
    Port theirs = 0;
    std::thread([&] {
        attach_thread();
        theirs = reply();
    }).join();
    EXPECT_NE(theirs, mine);
    EXPECT_EQ(mod_refs(theirs, kReceive, 0), abi::DARWIN_KERN_INVALID_NAME) << "destroyed with its thread";
    fn<void (*)(Port)>("_probe_dealloc_reply_port")(mine);
    EXPECT_EQ(mod_refs(mine, kReceive, 0), abi::DARWIN_KERN_INVALID_NAME);
    EXPECT_NE(reply(), mine);

    const unsigned char* ndr = fn<const unsigned char* (*)()>("_probe_ndr")();
    const unsigned char expected[8] = {0, 0, 0, 0, 1, 0, 0, 0};
    EXPECT_EQ(std::memcmp(ndr, expected, 8), 0);
}

}  // namespace
}  // namespace nightcap::darwin::testing

#endif
