# w4native libc

A small freestanding C library: just what the WASM-4 core, wasm3 and
w4native's own code use. It lets every build be static without depending on
the system's C library (glibc, musl) or headers.

| Part | Files |
|---|---|
| Headers | `include/` (C11 subset) |
| Portable | `string.c` (memory, strings, number parsing), `printf.c` (printf family), `stdlib.c` (qsort), `math.c` (sqrt, fabs, fmin...), `libgcc.c` (popcount helpers) |
| musl math | `musl/`: `ceil`, `floor`, `trunc`, `rint` (+ `f` forms), `powf`; MIT, unmodified, see `musl/COPYRIGHT` |
| Linux | `linux/`: `_start`, raw system calls (`include/w4sys.h`, x86-64 and AArch64), file streams, an mmap allocator, `getenv`, `exit` |
| UEFI (W4.efi) | `uefi/`: stdout/stderr to the application log, `exit` long-jumps back into it, malloc on the boot-services pool |

Floating-point formatting in `printf` is approximate in the last digits; it
only formats trace and error text, never anything that is hashed.
