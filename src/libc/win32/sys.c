// SPDX-License-Identifier: ISC
// Windows: environment (UTF-8), exit, file removal and renaming, UTF-8 and
// UTF-16 conversion, the clock.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "w4sys.h"

WCHAR* w4sys_wide (const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    WCHAR* w = malloc(sizeof(WCHAR) * (size_t)n);
    if (w && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

int w4sys_utf8 (const WCHAR* s, char* out, size_t size) {
    if (size == 0) return -1;
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, out, size > 0x7fffffff ? 0x7fffffff : (int)size, NULL, NULL);
    if (n <= 0) {
        out[0] = 0;
        return -1;
    }
    return n - 1;
}

uint64_t w4sys_nanotime (void) {
    static LONGLONG freq;
    if (!freq) QueryPerformanceFrequency(&freq);
    LONGLONG c;
    QueryPerformanceCounter(&c);
    uint64_t q = (uint64_t)c / (uint64_t)freq, r = (uint64_t)c % (uint64_t)freq;
    return q * 1000000000u + r * 1000000000u / (uint64_t)freq;
}

// getenv returns UTF-8 copies, kept for the life of the process (one per
// name; a later call for the same name refreshes it in place when it fits).
typedef struct Var { struct Var* next; char* name; char* value; size_t cap; } Var;
static Var* vars;

char* getenv (const char* name) {
    WCHAR* wname = w4sys_wide(name);
    if (!wname) return NULL;
    WCHAR small[256];
    WCHAR* w = small;
    DWORD n = GetEnvironmentVariableW(wname, small, 256);
    if (n > 256) {
        w = malloc(sizeof(WCHAR) * n);
        if (w) n = GetEnvironmentVariableW(wname, w, n);
    }
    free(wname);
    if (!w || n == 0) {
        if (w != small) free(w);
        return NULL;
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    Var* v = vars;
    while (v && strcmp(v->name, name) != 0) v = v->next;
    if (!v) {
        v = calloc(1, sizeof(Var));
        if (!v || !(v->name = malloc(strlen(name) + 1))) {
            if (w != small) free(w);
            return NULL;
        }
        strcpy(v->name, name);
        v->next = vars;
        vars = v;
    }
    if (len > 0 && (size_t)len > v->cap) {
        char* value = malloc((size_t)len);
        if (!value) {
            if (w != small) free(w);
            return NULL;
        }
        free(v->value);
        v->value = value;
        v->cap = (size_t)len;
    }
    if (len <= 0 || !v->value) {
        if (w != small) free(w);
        return NULL;
    }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, v->value, len, NULL, NULL);
    if (w != small) free(w);
    return v->value;
}

_Noreturn void exit (int status) {
    fflush(stdout);
    fflush(stderr);
    ExitProcess((UINT)status);
}

_Noreturn void abort (void) {
    fputs("abort\n", stderr);
    ExitProcess(134);
}

int remove (const char* path) {
    WCHAR* w = w4sys_wide(path);
    if (!w) return -1;
    BOOL ok = DeleteFileW(w) || RemoveDirectoryW(w);
    free(w);
    return ok ? 0 : -1;
}

int rename (const char* from, const char* to) {
    WCHAR* a = w4sys_wide(from);
    WCHAR* b = w4sys_wide(to);
    BOOL ok = a && b && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
    free(a);
    free(b);
    return ok ? 0 : -1;
}
