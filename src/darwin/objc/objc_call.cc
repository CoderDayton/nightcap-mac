// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "objc_call.h"

#include <algorithm>
#include <cstring>

namespace nightcap::darwin::objc {
namespace {

struct Leaf {
    std::size_t offset;
    std::size_t size;
    bool floating;
};

struct Layout {
    std::size_t size = 0;
    std::size_t align = 1;
    bool x87 = false;
    bool ok = true;
};

std::size_t round_up(std::size_t value, std::size_t to) { return (value + to - 1) / to * to; }

Layout parse_type(const char*& p, std::size_t base, std::vector<Leaf>& leaves);

Layout scalar(std::size_t size, bool floating, std::size_t base, std::vector<Leaf>& leaves) {
    leaves.push_back({base, size, floating});
    return {size, size};
}

Layout parse_aggregate(const char*& p, char close, std::size_t base, std::vector<Leaf>& leaves) {
    while (*p != '\0' && *p != '=' && *p != close) ++p;
    Layout total;
    if (*p == '=') ++p;
    const bool is_union = close == ')';
    std::size_t offset = 0;
    while (*p != '\0' && *p != close) {
        if (*p == '"') {
            do ++p;
            while (*p != '\0' && *p != '"');
            if (*p == '"') ++p;
            continue;
        }
        const char* probe = p;
        std::vector<Leaf> scratch;
        const Layout field = parse_type(probe, 0, scratch);
        const std::size_t aligned_offset = is_union ? 0 : round_up(offset, field.align);
        parse_type(p, base + aligned_offset, leaves);
        total.align = std::max(total.align, field.align);
        total.x87 = total.x87 || field.x87;
        total.ok = total.ok && field.ok;
        if (is_union) {
            total.size = std::max(total.size, field.size);
        } else {
            offset = aligned_offset + field.size;
            total.size = offset;
        }
    }
    if (*p == close) ++p;
    total.size = round_up(total.size, total.align);
    return total;
}

Layout parse_type(const char*& p, std::size_t base, std::vector<Leaf>& leaves) {
    while (*p != '\0' && std::strchr("rnNoORV", *p) != nullptr) ++p;
    const char c = *p;
    if (c == '\0') return {0, 1, false, false};
    ++p;
    switch (c) {
    case 'c':
    case 'C':
    case 'B': return scalar(1, false, base, leaves);
    case 's':
    case 'S': return scalar(2, false, base, leaves);
    case 'i':
    case 'I':
    case 'l':
    case 'L': return scalar(4, false, base, leaves);
    case 'q':
    case 'Q':
    case '*':
    case '#':
    case ':':
    case '?': return scalar(8, false, base, leaves);
    case 'f': return scalar(4, true, base, leaves);
    case 'd': return scalar(8, true, base, leaves);
    case 'D': return {16, 16, true, true};
    case 'v': return {0, 1, false, true};
    case '@':
        if (*p == '?') {
            ++p;
        } else if (*p == '"') {
            do ++p;
            while (*p != '\0' && *p != '"');
            if (*p == '"') ++p;
        }
        return scalar(8, false, base, leaves);
    case '^': {
        std::vector<Leaf> scratch;
        parse_type(p, 0, scratch);
        return scalar(8, false, base, leaves);
    }
    case '[': {
        std::size_t count = 0;
        while (*p >= '0' && *p <= '9') count = count * 10 + static_cast<std::size_t>(*p++ - '0');
        std::vector<Leaf> element_leaves;
        const char* element = p;
        const Layout item = parse_type(element, 0, element_leaves);
        p = element;
        if (*p == ']') ++p;
        if (item.size * count <= 16) {
            for (std::size_t i = 0; i < count; ++i) {
                for (const Leaf& leaf : element_leaves)
                    leaves.push_back({base + i * item.size + leaf.offset, leaf.size, leaf.floating});
            }
        }
        return {item.size * count, item.align, item.x87, item.ok};
    }
    case '{': return parse_aggregate(p, '}', base, leaves);
    case '(': return parse_aggregate(p, ')', base, leaves);
    default: return {0, 1, false, false};
    }
}

void skip_offset(const char*& p) {
    while (*p >= '0' && *p <= '9') ++p;
}

void classify(Argument& arg, Layout layout, const std::vector<Leaf>& leaves) {
    arg.size = layout.size;
    arg.align = layout.align;
    if (layout.size == 0) return;
    if (layout.size > 16 || layout.x87) {
        arg.memory = true;
        return;
    }
    for (std::size_t k = 0; k < (layout.size + 7) / 8; ++k) {
        ArgClass cls = ArgClass::Sse;
        bool seen = false;
        for (const Leaf& leaf : leaves) {
            if (leaf.offset / 8 != k) continue;
            seen = true;
            if (!leaf.floating) cls = ArgClass::Integer;
        }
        arg.eightbyte[k] = seen ? cls : ArgClass::Integer;
    }
}

int count_of(const Argument& arg, ArgClass cls) {
    return (arg.eightbyte[0] == cls ? 1 : 0) + (arg.eightbyte[1] == cls ? 1 : 0);
}

const std::uint8_t* arg_eightbyte(const CallFrame& frame, const Argument& arg, std::size_t k) {
    int gp = arg.gp_first;
    int sse = arg.sse_first;
    for (std::size_t i = 0; i < k; ++i) (arg.eightbyte[i] == ArgClass::Integer ? gp : sse)++;
    return arg.eightbyte[k] == ArgClass::Integer ? reinterpret_cast<const std::uint8_t*>(&frame.gp[gp])
                                                 : frame.xmm[sse];
}

}  // namespace

bool parse_signature(const char* types, Signature& out) {
    out = Signature{};
    const char* p = types;
    const auto parse_one = [&](Argument& arg) {
        const char* start = p;
        std::vector<Leaf> leaves;
        const Layout layout = parse_type(p, 0, leaves);
        if (!layout.ok) return false;
        arg.type.assign(start, p);
        classify(arg, layout, leaves);
        skip_offset(p);
        return true;
    };
    // A long double comes back in st0, which the call frame does not carry.
    if (!parse_one(out.ret) || out.ret.type == "D") return false;
    while (*p != '\0') {
        Argument arg;
        if (!parse_one(arg)) return false;
        out.args.push_back(std::move(arg));
    }
    int gp = out.ret.memory ? 1 : 0;
    int sse = 0;
    std::size_t stack = 0;
    for (Argument& arg : out.args) {
        const int need_gp = count_of(arg, ArgClass::Integer);
        const int need_sse = count_of(arg, ArgClass::Sse);
        if (!arg.memory && gp + need_gp <= 6 && sse + need_sse <= 8) {
            arg.gp_first = gp;
            arg.sse_first = sse;
            gp += need_gp;
            sse += need_sse;
            continue;
        }
        arg.on_stack = true;
        stack = round_up(stack, std::max<std::size_t>(8, arg.align));
        arg.stack_offset = stack;
        stack += round_up(arg.size, 8);
    }
    out.stack_bytes = round_up(stack, 16);
    return true;
}

void frame_read_arg(const CallFrame& frame, const Signature& sig, std::size_t index, void* out) {
    const Argument& arg = sig.args[index];
    if (arg.on_stack) {
        std::memcpy(out, frame.stack + arg.stack_offset, arg.size);
        return;
    }
    for (std::size_t k = 0; k < 2 && arg.eightbyte[k] != ArgClass::None; ++k) {
        std::memcpy(static_cast<std::uint8_t*>(out) + k * 8, arg_eightbyte(frame, arg, k),
                    std::min<std::size_t>(8, arg.size - k * 8));
    }
}

void frame_write_return(CallFrame& frame, const Signature& sig, const void* value) {
    const Argument& ret = sig.ret;
    if (ret.memory) {
        const auto* hidden = reinterpret_cast<void*>(frame.gp[0]);
        std::memcpy(const_cast<void*>(hidden), value, ret.size);
        frame.ret_gp[0] = frame.gp[0];
        return;
    }
    int gp = 0;
    int sse = 0;
    for (std::size_t k = 0; k < 2 && ret.eightbyte[k] != ArgClass::None; ++k) {
        const std::size_t bytes = std::min<std::size_t>(8, ret.size - k * 8);
        const auto* source = static_cast<const std::uint8_t*>(value) + k * 8;
        if (ret.eightbyte[k] == ArgClass::Integer) {
            frame.ret_gp[gp] = 0;
            std::memcpy(&frame.ret_gp[gp++], source, bytes);
        } else {
            std::memset(frame.ret_xmm[sse], 0, 16);
            std::memcpy(frame.ret_xmm[sse++], source, bytes);
        }
    }
}

void call_with(Imp imp, const Signature& sig, void* const* args, void* ret) {
    CallFrame frame{};
    std::vector<std::uint8_t> stack(sig.stack_bytes);
    if (sig.ret.memory) frame.gp[0] = reinterpret_cast<std::uint64_t>(ret);
    for (std::size_t i = 0; i < sig.args.size(); ++i) {
        const Argument& arg = sig.args[i];
        if (arg.on_stack) {
            std::memcpy(stack.data() + arg.stack_offset, args[i], arg.size);
            continue;
        }
        int gp = arg.gp_first;
        int sse = arg.sse_first;
        for (std::size_t k = 0; k < 2 && arg.eightbyte[k] != ArgClass::None; ++k) {
            const std::size_t bytes = std::min<std::size_t>(8, arg.size - k * 8);
            const auto* source = static_cast<const std::uint8_t*>(args[i]) + k * 8;
            if (arg.eightbyte[k] == ArgClass::Integer) {
                std::memcpy(&frame.gp[gp++], source, bytes);
            } else {
                std::memcpy(frame.xmm[sse++], source, bytes);
            }
        }
    }
    nc_objc_call(imp, &frame, stack.data(), stack.size());
    if (sig.ret.memory || sig.ret.size == 0) return;
    int gp = 0;
    int sse = 0;
    for (std::size_t k = 0; k < 2 && sig.ret.eightbyte[k] != ArgClass::None; ++k) {
        const std::size_t bytes = std::min<std::size_t>(8, sig.ret.size - k * 8);
        const std::uint8_t* source = sig.ret.eightbyte[k] == ArgClass::Integer
                                         ? reinterpret_cast<const std::uint8_t*>(&frame.ret_gp[gp++])
                                         : frame.ret_xmm[sse++];
        std::memcpy(static_cast<std::uint8_t*>(ret) + k * 8, source, bytes);
    }
}

}  // namespace nightcap::darwin::objc

// The forwarding trampoline is what a missed lookup returns: it saves every
// argument register and asks nc_objc_forward either for a method to jump to
// or for a result already written into the frame.
asm(R"(
.intel_syntax noprefix
.text
.p2align 4

.macro NC_FORWARD name, stret
.globl \name
.hidden \name
.type \name,@function
\name:
  .cfi_startproc
  push rbp
  .cfi_def_cfa_offset 16
  .cfi_offset rbp, -16
  mov rbp, rsp
  .cfi_def_cfa_register rbp
  sub rsp, 240
  mov [rsp + 0], rdi
  mov [rsp + 8], rsi
  mov [rsp + 16], rdx
  mov [rsp + 24], rcx
  mov [rsp + 32], r8
  mov [rsp + 40], r9
  mov [rsp + 48], rax
  lea rax, [rbp + 16]
  mov [rsp + 56], rax
  movaps [rsp + 64], xmm0
  movaps [rsp + 80], xmm1
  movaps [rsp + 96], xmm2
  movaps [rsp + 112], xmm3
  movaps [rsp + 128], xmm4
  movaps [rsp + 144], xmm5
  movaps [rsp + 160], xmm6
  movaps [rsp + 176], xmm7
  mov rdi, rsp
  mov esi, \stret
  call nc_objc_forward@PLT
  test rax, rax
  jz 1f
  mov r11, rax
  mov rdi, [rsp + 0]
  mov rsi, [rsp + 8]
  mov rdx, [rsp + 16]
  mov rcx, [rsp + 24]
  mov r8, [rsp + 32]
  mov r9, [rsp + 40]
  mov rax, [rsp + 48]
  movaps xmm0, [rsp + 64]
  movaps xmm1, [rsp + 80]
  movaps xmm2, [rsp + 96]
  movaps xmm3, [rsp + 112]
  movaps xmm4, [rsp + 128]
  movaps xmm5, [rsp + 144]
  movaps xmm6, [rsp + 160]
  movaps xmm7, [rsp + 176]
  leave
  .cfi_def_cfa rsp, 8
  jmp r11
1:
  .cfi_def_cfa rbp, 16
  mov rax, [rsp + 192]
  mov rdx, [rsp + 200]
  movaps xmm0, [rsp + 208]
  movaps xmm1, [rsp + 224]
  leave
  .cfi_def_cfa rsp, 8
  ret
  .cfi_endproc
.endm

NC_FORWARD nc_objc_msgForward, 0
NC_FORWARD nc_objc_msgForward_stret, 1

# nc_objc_call(imp, frame, stack, stack_bytes): loads the frame's registers,
# copies the stack arguments, calls imp and stores rax, rdx, xmm0, xmm1.
.globl nc_objc_call
.hidden nc_objc_call
.type nc_objc_call,@function
nc_objc_call:
  .cfi_startproc
  push rbp
  .cfi_def_cfa_offset 16
  .cfi_offset rbp, -16
  mov rbp, rsp
  .cfi_def_cfa_register rbp
  push rbx
  push r12
  .cfi_offset rbx, -24
  .cfi_offset r12, -32
  mov rbx, rsi
  mov r12, rdi
  sub rsp, rcx
  mov rdi, rsp
  mov rsi, rdx
  rep movsb
  mov rdi, [rbx + 0]
  mov rsi, [rbx + 8]
  mov rdx, [rbx + 16]
  mov rcx, [rbx + 24]
  mov r8, [rbx + 32]
  mov r9, [rbx + 40]
  movaps xmm0, [rbx + 64]
  movaps xmm1, [rbx + 80]
  movaps xmm2, [rbx + 96]
  movaps xmm3, [rbx + 112]
  movaps xmm4, [rbx + 128]
  movaps xmm5, [rbx + 144]
  movaps xmm6, [rbx + 160]
  movaps xmm7, [rbx + 176]
  mov eax, 8
  call r12
  mov [rbx + 192], rax
  mov [rbx + 200], rdx
  movaps [rbx + 208], xmm0
  movaps [rbx + 224], xmm1
  lea rsp, [rbp - 16]
  pop r12
  pop rbx
  pop rbp
  .cfi_def_cfa rsp, 8
  ret
  .cfi_endproc

.att_syntax prefix
)");
