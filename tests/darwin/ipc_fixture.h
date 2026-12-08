// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <cstdint>

#include "darwin/generated/abi.h"
#include "probe_image.h"

namespace nightcap::darwin::testing {

using Port = std::uint32_t;

struct Header {
    std::uint32_t bits, size;
    Port remote, local, voucher;
    std::int32_t id;
};

// A simple message with room for any trailer.
struct Simple {
    Header header;
    std::uint32_t value;
    std::uint8_t trailer[68];
};

// header, body count, one port descriptor
struct WithPort {
    Header header;
    std::uint32_t count;
    Port name;
    std::uint32_t pad;
    std::uint16_t pad2;
    std::uint8_t disposition, type;
    std::uint8_t trailer[68];
};
static_assert(sizeof(Header) == 24);

inline constexpr std::uint32_t bits(std::uint32_t remote, std::uint32_t local = 0) { return remote | local << 8; }

class DarwinIpc : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        if (linker_ == nullptr) linker_ = load_probe("ipc_probe");
    }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static Port receive_right() {
        Port name = 0;
        EXPECT_EQ(allocate(abi::DARWIN_MACH_PORT_RIGHT_RECEIVE, &name), abi::DARWIN_KERN_SUCCESS);
        return name;
    }
    static int allocate(std::uint32_t right, Port* name) {
        return fn<int (*)(std::uint32_t, Port*)>("_probe_allocate")(right, name);
    }
    static int deallocate(Port name) { return fn<int (*)(Port)>("_probe_deallocate")(name); }
    static int mod_refs(Port name, std::uint32_t right, int delta) {
        return fn<int (*)(Port, std::uint32_t, int)>("_probe_mod_refs")(name, right, delta);
    }
    static int extract(Port name, std::uint32_t disposition, Port* out, std::uint32_t* type) {
        return fn<int (*)(Port, std::uint32_t, Port*, std::uint32_t*)>("_probe_extract")(name, disposition, out, type);
    }
    static Port make_send(Port receive) {
        Port out = 0;
        std::uint32_t type = 0;
        EXPECT_EQ(extract(receive, abi::DARWIN_MACH_MSG_TYPE_MAKE_SEND, &out, &type), abi::DARWIN_KERN_SUCCESS);
        return out;
    }
    static int insert_member(Port member, Port set) {
        return fn<int (*)(Port, Port)>("_probe_insert_member")(member, set);
    }
    static int request(Port name, int variant, std::uint32_t sync, Port notify, std::uint32_t type, Port* previous) {
        return fn<int (*)(Port, int, std::uint32_t, Port, std::uint32_t, Port*)>("_probe_request")(
            name, variant, sync, notify, type, previous);
    }
    static int msg(void* m, int option, std::uint32_t send_size, std::uint32_t rcv_size, Port rcv_name,
                   std::uint32_t timeout = 0) {
        return fn<int (*)(void*, int, std::uint32_t, std::uint32_t, Port, std::uint32_t)>("_probe_msg")(
            m, option, send_size, rcv_size, rcv_name, timeout);
    }
    static int send_value(Port dest, std::uint32_t disposition, std::uint32_t value, Port reply = 0,
                          std::uint32_t reply_disposition = 0) {
        Simple m{};
        m.header = {bits(disposition, reply_disposition), 0, dest, reply, 0, 1000};
        m.value = value;
        return msg(&m, abi::DARWIN_MACH_SEND_MSG, sizeof(Header) + 4, 0, 0);
    }
    // Polls by default; a timeout in ms otherwise.
    static int receive(Port name, Simple* out, std::uint32_t timeout = 0, int extra = 0) {
        return msg(out, abi::DARWIN_MACH_RCV_MSG | abi::DARWIN_MACH_RCV_TIMEOUT | extra, 0, sizeof *out, name, timeout);
    }

    static inline loader::Linker* linker_ = nullptr;
};

}  // namespace nightcap::darwin::testing
