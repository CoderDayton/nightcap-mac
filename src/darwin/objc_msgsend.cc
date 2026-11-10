// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// objc_msgSend and its variants. The fast path probes the class's cache
// table with only r10 and r11 (rax carries the vector-register count of
// variadic methods and must survive); a miss saves every argument register,
// calls into the runtime and jumps to the method it returns.

#include "objc_runtime.h"

extern "C" {
void nc_objc_msgSend();
void nc_objc_msgSend_stret();
void nc_objc_msgSendSuper2();
void nc_objc_msgSendSuper2_stret();
}

asm(R"(
.intel_syntax noprefix
.text
.p2align 4
.globl nc_objc_slow_rdi
.hidden nc_objc_slow_rdi
.type nc_objc_slow_rdi,@function
.globl nc_objc_slow_rsi
.hidden nc_objc_slow_rsi
.type nc_objc_slow_rsi,@function

# r10 = class, r11 = selector; the receiver is in rdi (or rsi for _stret).
.macro NC_SLOW name, recv, stret
\name:
  .cfi_startproc
  push rbp
  .cfi_def_cfa_offset 16
  .cfi_offset rbp, -16
  mov rbp, rsp
  .cfi_def_cfa_register rbp
  sub rsp, 192
  mov [rsp + 0], rdi
  mov [rsp + 8], rsi
  mov [rsp + 16], rdx
  mov [rsp + 24], rcx
  mov [rsp + 32], r8
  mov [rsp + 40], r9
  mov [rsp + 48], rax
  movaps [rsp + 64], xmm0
  movaps [rsp + 80], xmm1
  movaps [rsp + 96], xmm2
  movaps [rsp + 112], xmm3
  movaps [rsp + 128], xmm4
  movaps [rsp + 144], xmm5
  movaps [rsp + 160], xmm6
  movaps [rsp + 176], xmm7
  mov rdi, r10
  mov rsi, r11
  mov rdx, [rsp + \recv]
  mov ecx, \stret
  call nc_objc_lookup_slow@PLT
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
  .cfi_endproc
.endm

NC_SLOW nc_objc_slow_rdi, 0, 0
NC_SLOW nc_objc_slow_rsi, 8, 1

# A message to nil returns zero in every return register.
.macro NC_NIL
  xor eax, eax
  xor edx, edx
  xorps xmm0, xmm0
  xorps xmm1, xmm1
  ret
.endm

.macro NC_MSGSEND name, selreg, recv, nilret
.globl \name
.hidden \name
.type \name,@function
.p2align 4
\name:
  test \recv, \recv
  jz 4f
  test \recv, 1
  jnz 5f
  mov r10, [\recv]
  movabs r11, 0x00007ffffffffff8
  and r10, r11
  mov r11, r10
6:
  mov r10, [r11 + 16]
  push r11
  mov r11, \selreg
  shl r11, 1
  and r11, [r10]
1:
  cmp \selreg, [r10 + r11 + 8]
  je 3f
  cmp qword ptr [r10 + r11 + 8], 0
  je 2f
  add r11, 16
  and r11, [r10]
  jmp 1b
3:
  mov r11, [r10 + r11 + 16]
  add rsp, 8
  jmp r11
2:
  pop r10
  mov r11, \selreg
  jmp \nilret
5:
  mov r10, \recv
  shr r10, 1
  and r10d, 7
  cmp r10d, 7
  jne 7f
  mov r10, \recv
  shr r10, 4
  movzx r10d, r10b
  add r10d, 8
7:
  lea r11, [rip + nc_objc_tagged_table]
  mov r11, [r11 + r10*8]
  test r11, r11
  jnz 6b
4:
  NC_NIL
.endm

# Super: the first argument points at {receiver, current class}; lookup
# starts at the current class's superclass.
.macro NC_MSGSEND_SUPER name, superreg, selreg, nilret
.globl \name
.hidden \name
.type \name,@function
.p2align 4
\name:
  mov r10, [\superreg + 8]
  mov r10, [r10 + 8]
  mov \superreg, [\superreg]
  mov r11, r10
  mov r10, [r10 + 16]
  push r11
  mov r11, \selreg
  shl r11, 1
  and r11, [r10]
1:
  cmp \selreg, [r10 + r11 + 8]
  je 3f
  cmp qword ptr [r10 + r11 + 8], 0
  je 2f
  add r11, 16
  and r11, [r10]
  jmp 1b
3:
  mov r11, [r10 + r11 + 16]
  add rsp, 8
  jmp r11
2:
  pop r10
  mov r11, \selreg
  jmp \nilret
.endm

NC_MSGSEND nc_objc_msgSend, rsi, rdi, nc_objc_slow_rdi
NC_MSGSEND nc_objc_msgSend_stret, rdx, rsi, nc_objc_slow_rsi
NC_MSGSEND_SUPER nc_objc_msgSendSuper2, rdi, rsi, nc_objc_slow_rdi
NC_MSGSEND_SUPER nc_objc_msgSendSuper2_stret, rsi, rdx, nc_objc_slow_rsi

.att_syntax prefix
)");

extern "C" nightcap::darwin::objc::Imp nc_objc_lookup_slow(nightcap::darwin::objc::Class cls,
                                                            nightcap::darwin::objc::Sel sel,
                                                            nightcap::darwin::objc::Id receiver, int stret) {
  return nightcap::darwin::objc::lookup_imp(cls, sel, receiver, stret != 0);
}
