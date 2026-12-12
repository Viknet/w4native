// SPDX-License-Identifier: ISC
// x86-64 instructions and 64-bit arithmetic under EDK2's BaseLib names.
#include "efi.h"

UINT64 DivU64x32 (UINT64 a, UINT32 b)          { return a / b; }
UINT64 MultU64x32 (UINT64 a, UINT32 b)         { return a * b; }
UINT64 MultU64x64 (UINT64 a, UINT64 b)         { return a * b; }
UINT64 LShiftU64 (UINT64 a, UINTN n)           { return a << n; }
UINT64 RShiftU64 (UINT64 a, UINTN n)           { return a >> n; }

UINT64 DivU64x64Remainder (UINT64 a, UINT64 b, UINT64* r) {
    if (r) *r = a % b;
    return a / b;
}

UINT64 GetPowerOfTwo64 (UINT64 v) {
    return v ? 1ull << (63 - __builtin_clzll(v)) : 0;
}

UINT32 AsmCpuidEx (UINT32 index, UINT32 sub, UINT32* a, UINT32* b, UINT32* c, UINT32* d) {
    UINT32 ra, rb, rc, rd;
    __asm__ volatile ("cpuid" : "=a"(ra), "=b"(rb), "=c"(rc), "=d"(rd) : "a"(index), "c"(sub));
    if (a) *a = ra;
    if (b) *b = rb;
    if (c) *c = rc;
    if (d) *d = rd;
    return index;
}

UINT32 AsmCpuid (UINT32 index, UINT32* a, UINT32* b, UINT32* c, UINT32* d) {
    return AsmCpuidEx(index, 0, a, b, c, d);
}

UINTN AsmReadCr0 (VOID) { UINTN v; __asm__ volatile ("mov %%cr0, %0" : "=r"(v)); return v; }
UINTN AsmReadCr3 (VOID) { UINTN v; __asm__ volatile ("mov %%cr3, %0" : "=r"(v)); return v; }
UINTN AsmReadCr4 (VOID) { UINTN v; __asm__ volatile ("mov %%cr4, %0" : "=r"(v)); return v; }
UINTN AsmWriteCr0 (UINTN v) { __asm__ volatile ("mov %0, %%cr0" :: "r"(v) : "memory"); return v; }
UINTN AsmWriteCr3 (UINTN v) { __asm__ volatile ("mov %0, %%cr3" :: "r"(v) : "memory"); return v; }
UINTN AsmWriteCr4 (UINTN v) { __asm__ volatile ("mov %0, %%cr4" :: "r"(v) : "memory"); return v; }

UINT64 AsmReadMsr64 (UINT32 index) {
    UINT32 lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(index));
    return (UINT64)hi << 32 | lo;
}

UINT64 AsmWriteMsr64 (UINT32 index, UINT64 v) {
    __asm__ volatile ("wrmsr" :: "c"(index), "a"((UINT32)v), "d"((UINT32)(v >> 32)) : "memory");
    return v;
}

UINT64 AsmReadTsc (VOID) {
    UINT32 lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return (UINT64)hi << 32 | lo;
}

VOID AsmWbinvd (VOID) { __asm__ volatile ("wbinvd" ::: "memory"); }
VOID CpuPause (VOID)  { __asm__ volatile ("pause"); }

UINT8 IoRead8 (UINTN port) {
    UINT8 v;
    __asm__ volatile ("inb %w1, %0" : "=a"(v) : "Nd"((UINT16)port));
    return v;
}

UINT8 IoWrite8 (UINTN port, UINT8 v) {
    __asm__ volatile ("outb %0, %w1" :: "a"(v), "Nd"((UINT16)port));
    return v;
}

BOOLEAN SaveAndDisableInterrupts (VOID) {
    UINTN flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    return (flags & 0x200) != 0;
}

BOOLEAN SetInterruptState (BOOLEAN on) {
    if (on) __asm__ volatile ("sti" ::: "memory");
    else __asm__ volatile ("cli" ::: "memory");
    return on;
}
