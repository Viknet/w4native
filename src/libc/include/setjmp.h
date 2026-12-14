// SPDX-License-Identifier: ISC
// setjmp / longjmp (Linux x86-64 and AArch64: src/libc/linux/setjmp.c).
#pragma once

// x86-64: rbx rbp r12-r15 rsp rip; AArch64: x19-x30, sp, d8-d15.
typedef unsigned long long jmp_buf[22];

int setjmp (jmp_buf env) __attribute__((returns_twice));
_Noreturn void longjmp (jmp_buf env, int value);
