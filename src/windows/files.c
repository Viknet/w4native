// SPDX-License-Identifier: ISC
// Files and folders for the player (w4n_Host): folder listing (with the
// drives as the folder "/"), the working directory, mkdir -p, the clock.
// Also used by tests/menu.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "w4win.h"

void wn_slashes (char* path) {
    for (; *path; path++) if (*path == '\\') *path = '/';
}

void wn_pathFromWide (const WCHAR* w, char* out, size_t size) {
    // \\?\C:\x (a long-path form) is C:\x
    if (w[0] == '\\' && w[1] == '\\' && w[2] == '?' && w[3] == '\\' && w[4] && w[5] == ':') w += 4;
    if (w4sys_utf8(w, out, size) < 0) out[0] = 0;
    wn_slashes(out);
}

int wn_listDir (const char* dir, void (*fn) (const char*, bool, void*), void* user) {
    if (!strcmp(dir, "/")) {                       // the drives
        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; i++) {
            if (!(drives & (1u << i))) continue;
            char name[3] = { (char)('A' + i), ':', 0 };
            fn(name, true, user);
        }
        return 0;
    }
    char pattern[4200];
    size_t n = strlen(dir);
    snprintf(pattern, sizeof(pattern), "%s%s*", dir, n && (dir[n - 1] == '/' || dir[n - 1] == '\\') ? "" : "/");
    WCHAR* w = w4sys_wide(pattern);
    if (!w) return -1;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(w, &d);
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        // An empty folder (or a drive without a disc) has no entries at all.
        WCHAR* wd = w4sys_wide(dir);
        DWORD a = wd ? GetFileAttributesW(wd) : INVALID_FILE_ATTRIBUTES;
        free(wd);
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1;
    }
    do {
        char name[1024];
        if (w4sys_utf8(d.fileName, name, sizeof(name)) < 0) continue;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (d.attributes & FILE_ATTRIBUTE_HIDDEN) continue;    // like dot files elsewhere: $Recycle.Bin...
        // Links to folders (junctions, symbolic links) carry the directory attribute too.
        fn(name, (d.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0, user);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return 0;
}

bool wn_currentDir (char* out, size_t size) {
    WCHAR w[4096];
    DWORD n = GetCurrentDirectoryW(4096, w);
    if (n == 0 || n >= 4096) return false;
    wn_pathFromWide(w, out, size);
    return out[0] != 0;
}

void wn_makeDirs (const char* path) {
    char p[4096];
    snprintf(p, sizeof(p), "%s", path);
    wn_slashes(p);
    // Skip a drive ("C:/") or a share's name ("//server/share/").
    char* s = p;
    if (s[0] && s[1] == ':') s += 2;
    else if (s[0] == '/' && s[1] == '/') {
        s += 2;
        for (int parts = 0; *s && parts < 2; s++) if (*s == '/') parts++;
    }
    for (s = s + (*s == '/'); *s; s++) {
        if (*s == '/') {
            *s = 0;
            WCHAR* w = w4sys_wide(p);
            if (w) CreateDirectoryW(w, NULL);
            free(w);
            *s = '/';
        }
    }
    WCHAR* w = w4sys_wide(p);
    if (w) CreateDirectoryW(w, NULL);
    free(w);
}

long long wn_unixTime (void) {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    uint64_t ticks = ((uint64_t)t.high << 32) | t.low;    // 100 ns since 1601
    return (long long)(ticks / 10000000u) - 11644473600LL;
}
