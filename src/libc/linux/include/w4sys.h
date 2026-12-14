// SPDX-License-Identifier: ISC
// Raw Linux system calls (x86-64 and AArch64), without any C library.
// Return values follow the kernel: -errno on failure.
#pragma once
#include <stddef.h>
#include <stdint.h>

#if defined(__x86_64__)
enum {
    SYS_read = 0, SYS_write = 1, SYS_close = 3, SYS_lseek = 8, SYS_mmap = 9, SYS_munmap = 11,
    SYS_ioctl = 16, SYS_getpid = 39, SYS_socket = 41, SYS_connect = 42, SYS_sendmsg = 46,
    SYS_recvmsg = 47, SYS_fcntl = 72, SYS_ftruncate = 77, SYS_getuid = 102, SYS_getdents64 = 217,
    SYS_clock_gettime = 228, SYS_clock_nanosleep = 230, SYS_exit_group = 231,
    SYS_inotify_add_watch = 254, SYS_openat = 257, SYS_mkdirat = 258, SYS_unlinkat = 263,
    SYS_renameat = 264, SYS_readlinkat = 267, SYS_ppoll = 271, SYS_inotify_init1 = 294,
    SYS_memfd_create = 319, SYS_getcwd = 79,
};

static inline long __w4sys (long n, long a, long b, long c, long d, long e, long f) {
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                      : "rcx", "r11", "memory");
    return ret;
}
#elif defined(__aarch64__)
enum {
    SYS_inotify_init1 = 26, SYS_inotify_add_watch = 27, SYS_fcntl = 25, SYS_ioctl = 29,
    SYS_mkdirat = 34, SYS_unlinkat = 35, SYS_renameat = 38, SYS_ftruncate = 46, SYS_openat = 56,
    SYS_close = 57, SYS_getdents64 = 61, SYS_lseek = 62, SYS_read = 63, SYS_write = 64,
    SYS_ppoll = 73, SYS_readlinkat = 78, SYS_exit_group = 94, SYS_clock_gettime = 113,
    SYS_clock_nanosleep = 115, SYS_getpid = 172, SYS_getuid = 174, SYS_socket = 198,
    SYS_connect = 203, SYS_sendmsg = 211, SYS_recvmsg = 212, SYS_munmap = 215, SYS_mmap = 222,
    SYS_memfd_create = 279, SYS_getcwd = 17,
};

static inline long __w4sys (long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile ("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
#else
#error "w4sys.h: unsupported architecture"
#endif

#define w4sys0(n)                   __w4sys((n), 0, 0, 0, 0, 0, 0)
#define w4sys1(n, a)                __w4sys((n), (long)(a), 0, 0, 0, 0, 0)
#define w4sys2(n, a, b)             __w4sys((n), (long)(a), (long)(b), 0, 0, 0, 0)
#define w4sys3(n, a, b, c)          __w4sys((n), (long)(a), (long)(b), (long)(c), 0, 0, 0)
#define w4sys4(n, a, b, c, d)       __w4sys((n), (long)(a), (long)(b), (long)(c), (long)(d), 0, 0)
#define w4sys5(n, a, b, c, d, e)    __w4sys((n), (long)(a), (long)(b), (long)(c), (long)(d), (long)(e), 0)
#define w4sys6(n, a, b, c, d, e, f) __w4sys((n), (long)(a), (long)(b), (long)(c), (long)(d), (long)(e), (long)(f))

// Constants (from the kernel UAPI; identical on both architectures).
#define AT_FDCWD       (-100)
#define AT_REMOVEDIR   0x200
#define O_RDONLY       0
#define O_WRONLY       1
#define O_RDWR         2
#define O_CREAT        0100
#define O_TRUNC        01000
#define O_APPEND       02000
#define O_NONBLOCK     04000
#if defined(__aarch64__)
#define O_DIRECTORY    040000
#else
#define O_DIRECTORY    0200000
#endif
#define O_CLOEXEC      02000000
#define PROT_READ      1
#define PROT_WRITE     2
#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20
#define CLOCK_MONOTONIC 1
#define TIMER_ABSTIME  1
#define EINTR          4
#define EAGAIN         11

struct w4sys_timespec { long tv_sec; long tv_nsec; };

static inline long w4sys_read (int fd, void* buf, size_t n)        { return w4sys3(SYS_read, fd, buf, n); }
static inline long w4sys_write (int fd, const void* buf, size_t n) { return w4sys3(SYS_write, fd, buf, n); }
static inline long w4sys_open (const char* path, int flags, int mode) { return w4sys4(SYS_openat, AT_FDCWD, path, flags, mode); }
static inline long w4sys_close (int fd)                            { return w4sys1(SYS_close, fd); }
static inline long w4sys_lseek (int fd, long off, int whence)      { return w4sys3(SYS_lseek, fd, off, whence); }
static inline void* w4sys_mmap (void* addr, size_t len, int prot, int flags, int fd, long off) {
    return (void*)w4sys6(SYS_mmap, addr, len, prot, flags, fd, off);
}
static inline long w4sys_munmap (void* addr, size_t len)           { return w4sys2(SYS_munmap, addr, len); }
static inline long w4sys_clock_gettime (int clock, struct w4sys_timespec* ts) { return w4sys2(SYS_clock_gettime, clock, ts); }

// Monotonic time in nanoseconds.
static inline uint64_t w4sys_nanotime (void) {
    struct w4sys_timespec ts;
    w4sys_clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

// Sleep until an absolute monotonic time (nanoseconds).
static inline void w4sys_sleep_until (uint64_t ns) {
    struct w4sys_timespec ts = { (long)(ns / 1000000000u), (long)(ns % 1000000000u) };
    while (w4sys4(SYS_clock_nanosleep, CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0) == -EINTR) {}
}
