// SPDX-License-Identifier: ISC
// Process entry for Windows without a C runtime: the command line as UTF-8
// argv (the CRT's quoting rules), then exit(main(argc, argv)).
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "w4sys.h"

int main (int argc, char** argv);

// The compiler references this when floating point is used (MSVC targets).
int _fltused = 0x9875;

// Split the command line the way the Microsoft C runtime does: whitespace
// separates arguments; "..." groups; 2n backslashes before a quote become n
// and the quote toggles; 2n+1 become n and a literal quote. argv[0] ends at
// the first whitespace outside quotes, with no backslash rules.
static int splitArgs (const WCHAR* cmd, WCHAR** argv, WCHAR* buf) {
    int argc = 0;
    const WCHAR* p = cmd;
    WCHAR* out = buf;
    // argv[0]
    if (argv) argv[argc] = out;
    bool quoted = false;
    for (; *p && (quoted || (*p != ' ' && *p != '\t')); p++) {
        if (*p == '"') quoted = !quoted;
        else if (out) *out++ = *p;
    }
    if (out) *out++ = 0;
    argc++;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argv) argv[argc] = out;
        quoted = false;
        for (;;) {
            size_t slashes = 0;
            while (*p == '\\') slashes++, p++;
            if (*p == '"') {
                for (size_t i = 0; i < slashes / 2; i++) if (out) *out++ = '\\';
                if (slashes % 2) {
                    if (out) *out++ = '"';
                    p++;
                } else if (quoted && p[1] == '"') {   // "" inside quotes: a literal quote
                    if (out) *out++ = '"';
                    p += 2;
                } else {
                    quoted = !quoted;
                    p++;
                }
                continue;
            }
            for (size_t i = 0; i < slashes; i++) if (out) *out++ = '\\';
            if (!*p || (!quoted && (*p == ' ' || *p == '\t'))) break;
            if (out) *out++ = *p;
            p++;
        }
        if (out) *out++ = 0;
        argc++;
    }
    return argc;
}

_Noreturn void __w4libc_start (void) {
    const WCHAR* cmd = GetCommandLineW();
    size_t len = 0;
    while (cmd[len]) len++;
    int argc = splitArgs(cmd, NULL, NULL);
    WCHAR** wargv = malloc(sizeof(WCHAR*) * (size_t)argc);
    WCHAR* wbuf = malloc(sizeof(WCHAR) * (len + 2));
    char** argv = malloc(sizeof(char*) * (size_t)(argc + 1));
    if (!wargv || !wbuf || !argv) ExitProcess(1);
    splitArgs(cmd, wargv, wbuf);
    for (int i = 0; i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = malloc(n > 0 ? (size_t)n : 1);
        if (!argv[i]) ExitProcess(1);
        argv[i][0] = 0;
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL);
    }
    argv[argc] = NULL;
    free(wbuf);
    free(wargv);
    exit(main(argc, argv));
}
