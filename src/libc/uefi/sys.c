// SPDX-License-Identifier: ISC
// W4.efi platform layer: stdout/stderr go to the application's log, exit()
// long-jumps back into the application (hooks in w4libc.h).
#include <stdio.h>
#include <stdlib.h>

#include "../internal.h"
#include "w4libc.h"

struct w4libc_FILE {
    int stream;
};

static struct w4libc_FILE stdinFile = { 0 }, stdoutFile = { 1 }, stderrFile = { 2 };
FILE* const stdin = &stdinFile;
FILE* const stdout = &stdoutFile;
FILE* const stderr = &stderrFile;

static w4libc_OutputFn output;
static w4libc_ExitFn exitHook;

void w4libc_setOutput (w4libc_OutputFn fn) {
    output = fn;
}

void w4libc_setExit (w4libc_ExitFn fn) {
    exitHook = fn;
}

void __w4libc_write (FILE* f, const char* data, size_t length) {
    if (output && length) output(f->stream, data, length);
}

int fflush (FILE* f) {
    (void)f;
    return 0;
}

_Noreturn void exit (int status) {
    if (exitHook) exitHook(status);
    for (;;) __asm__ volatile ("cli; hlt");
}

_Noreturn void abort (void) {
    exit(134);
}
