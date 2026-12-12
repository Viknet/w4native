// SPDX-License-Identifier: ISC
// Process entry: _start -> main -> exit, for static binaries without a libc.
#include <stdlib.h>

#include "w4sys.h"

int main (int argc, char** argv);

char** __w4libc_environ;

__attribute__((used)) _Noreturn void __w4libc_start (long* sp) {
    int argc = (int)sp[0];
    char** argv = (char**)(sp + 1);
    __w4libc_environ = argv + argc + 1;
    exit(main(argc, argv));
}

// The kernel starts us with the stack pointer at argc; keep it 16-byte aligned for the call.
#if defined(__x86_64__)
__asm__ (".text\n.global _start\n_start:\n"
         "  xor %rbp, %rbp\n  mov %rsp, %rdi\n  and $-16, %rsp\n  call __w4libc_start\n  hlt\n");
#elif defined(__aarch64__)
__asm__ (".text\n.global _start\n_start:\n"
         "  mov x29, #0\n  mov x30, #0\n  mov x0, sp\n  and sp, x0, #-16\n  bl __w4libc_start\n  brk #0\n");
#endif
