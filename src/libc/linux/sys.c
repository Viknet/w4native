// SPDX-License-Identifier: ISC
// Linux: environment, exit, file removal and renaming.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "w4sys.h"

extern char** __w4libc_environ;

char* getenv (const char* name) {
    size_t n = strlen(name);
    for (char** e = __w4libc_environ; e && *e; e++) {
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=') return *e + n + 1;
    }
    return NULL;
}

_Noreturn void exit (int status) {
    fflush(stdout);
    fflush(stderr);
    for (;;) w4sys1(SYS_exit_group, status);
}

_Noreturn void abort (void) {
    w4sys_write(2, "abort\n", 6);
    for (;;) w4sys1(SYS_exit_group, 134);
}

int remove (const char* path) {
    long r = w4sys3(SYS_unlinkat, AT_FDCWD, path, 0);
    if (r == -21) r = w4sys3(SYS_unlinkat, AT_FDCWD, path, AT_REMOVEDIR);   // EISDIR
    return r < 0 ? -1 : 0;
}

int rename (const char* from, const char* to) {
    return w4sys4(SYS_renameat, AT_FDCWD, from, AT_FDCWD, to) < 0 ? -1 : 0;
}
