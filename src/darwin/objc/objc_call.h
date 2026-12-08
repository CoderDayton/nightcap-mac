// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "objc_runtime.h"

namespace nightcap::darwin::objc {

// The registers of one call, saved by the forwarding trampoline and filled by
// nc_objc_call. Offsets are read by the assembly: do not reorder.
struct alignas(16) CallFrame {
    std::uint64_t gp[6];
    std::uint64_t rax;
    const std::uint8_t* stack;
    std::uint8_t xmm[8][16];
    std::uint64_t ret_gp[2];
    std::uint8_t ret_xmm[2][16];
};
static_assert(sizeof(CallFrame) == 240 && offsetof(CallFrame, xmm) == 64 && offsetof(CallFrame, ret_gp) == 192);

enum class ArgClass : std::uint8_t { None, Integer, Sse };

struct Argument {
    std::string type;
    std::size_t size = 0;
    std::size_t align = 1;
    bool memory = false;
    ArgClass eightbyte[2] = {ArgClass::None, ArgClass::None};
    int gp_first = 0;
    int sse_first = 0;
    bool on_stack = false;
    std::size_t stack_offset = 0;
};

struct Signature {
    Argument ret;
    std::vector<Argument> args;  // 0 is self, 1 is _cmd
    std::size_t stack_bytes = 0;
};

// Parses an Objective-C method type encoding and lays out its System V x86-64
// arguments. False when an encoding is not one it understands.
bool parse_signature(const char* types, Signature& out);

void frame_read_arg(const CallFrame& frame, const Signature& sig, std::size_t index, void* out);
void frame_write_return(CallFrame& frame, const Signature& sig, const void* value);

// Calls imp with args[i] pointing at the value of argument i; the result goes to ret.
void call_with(Imp imp, const Signature& sig, void* const* args, void* ret);

extern "C" {
void nc_objc_msgForward();
void nc_objc_msgForward_stret();
void nc_objc_call(Imp imp, CallFrame* frame, const void* stack, std::size_t stack_bytes);
Imp nc_objc_forward(CallFrame* frame, int stret);
}

}
