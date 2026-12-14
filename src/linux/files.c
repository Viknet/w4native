// SPDX-License-Identifier: ISC
// Files and folders for the player (w4n_Host): folder listing, the working
// directory, mkdir -p, the clock. Also used by tests/menu.
#include <stdio.h>
#include <string.h>

#include "linux.h"

struct linux_dirent64 {
    uint64_t ino;
    int64_t  off;
    uint16_t reclen;
    uint8_t  type;
    char     name[];
};

int lx_listDir (const char* dir, void (*fn) (const char*, bool, void*), void* user) {
    long fd = w4sys_open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    if (fd < 0) return -1;
    char buf[8192];
    long n;
    while ((n = w4sys3(SYS_getdents64, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < n;) {
            struct linux_dirent64* d = (struct linux_dirent64*)(buf + off);
            off += d->reclen;
            if (!strcmp(d->name, ".") || !strcmp(d->name, "..")) continue;
            bool isDir = d->type == 4;                              // DT_DIR
            if (d->type == 10 || d->type == 0) {                    // a link or unknown: a folder if it opens as one
                long sub = w4sys4(SYS_openat, fd, d->name, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
                if (sub >= 0) {
                    isDir = true;
                    w4sys_close((int)sub);
                }
            }
            if (isDir || d->type == 8 || d->type == 10 || d->type == 0) fn(d->name, isDir, user);
        }
    }
    w4sys_close((int)fd);
    return 0;
}

bool lx_currentDir (char* out, size_t size) {
    return w4sys3(SYS_getcwd, out, size, 0) > 0;
}

void lx_makeDirs (const char* path) {
    char p[4096];
    snprintf(p, sizeof(p), "%s", path);
    for (char* s = p + 1; *s; s++) {
        if (*s == '/') {
            *s = 0;
            w4sys3(SYS_mkdirat, AT_FDCWD, p, 0755);
            *s = '/';
        }
    }
    w4sys3(SYS_mkdirat, AT_FDCWD, p, 0755);
}

long long lx_unixTime (void) {
    struct w4sys_timespec ts;
    w4sys_clock_gettime(0, &ts);         // CLOCK_REALTIME
    return ts.tv_sec;
}
