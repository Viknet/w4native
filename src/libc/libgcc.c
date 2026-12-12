// SPDX-License-Identifier: ISC
// libgcc helpers GCC emits calls to on baseline x86-64 (no POPCNT), which
// a -nostdlib link leaves out when there is no libgcc (UEFI, clang).
int __popcountdi2 (unsigned long long x) {
    x = x - ((x >> 1) & 0x5555555555555555ull);
    x = (x & 0x3333333333333333ull) + ((x >> 2) & 0x3333333333333333ull);
    x = (x + (x >> 4)) & 0x0f0f0f0f0f0f0f0full;
    return (int)((x * 0x0101010101010101ull) >> 56);
}

int __popcountsi2 (unsigned x) {
    return __popcountdi2(x);
}
