// SPDX-License-Identifier: ISC
// Windows streams: stdout/stderr unbuffered (each printf is one write; on a
// console as UTF-16, so UTF-8 text shows right in any code page), files with
// a read buffer. Enough for cart, save and palette files.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../internal.h"
#include "w4libc.h"
#include "w4sys.h"

#define BUF 4096

struct w4libc_FILE {
    HANDLE         h;        // NULL: a standard stream not looked up yet
    DWORD          std;      // STD_*_HANDLE for the standard streams, else 0
    int            eof, err;
    unsigned char* buf;      // read buffer
    size_t         pos, len; // unread bytes: buf[pos..len)
};

static struct w4libc_FILE stdinFile = { NULL, STD_INPUT_HANDLE }, stdoutFile = { NULL, STD_OUTPUT_HANDLE },
                          stderrFile = { NULL, STD_ERROR_HANDLE };
FILE* const stdin = &stdinFile;
FILE* const stdout = &stdoutFile;
FILE* const stderr = &stderrFile;

// The standard handles are looked up at each use: a GUI program gets them
// only after AttachConsole.
static HANDLE handleOf (FILE* f) {
    return f->std ? GetStdHandle(f->std) : f->h;
}

static int writeAll (HANDLE h, const void* data, size_t n) {
    if (!h || h == INVALID_HANDLE_VALUE) return -1;
    const char* p = data;
    while (n > 0) {
        DWORD w = 0;
        if (!WriteFile(h, p, n > 0x40000000 ? 0x40000000 : (DWORD)n, &w, NULL) || w == 0) return -1;
        p += w;
        n -= w;
    }
    return 0;
}

static int writeConsole (HANDLE h, const char* data, size_t length) {
    WCHAR small[1024];
    int n = MultiByteToWideChar(CP_UTF8, 0, data, (int)length, NULL, 0);
    if (n <= 0) return -1;
    WCHAR* w = n <= 1024 ? small : malloc(sizeof(WCHAR) * (size_t)n);
    if (!w) return -1;
    MultiByteToWideChar(CP_UTF8, 0, data, (int)length, w, n);
    DWORD done;
    BOOL ok = WriteConsoleW(h, w, (DWORD)n, &done, NULL);
    if (w != small) free(w);
    return ok ? 0 : -1;
}

// Where stdout/stderr text goes when there is no console or file for it (a
// GUI program started from Explorer): see w4libc.h.
static w4libc_OutputFn output;

void w4libc_setOutput (w4libc_OutputFn fn) {
    output = fn;
}

void __w4libc_write (FILE* f, const char* data, size_t length) {
    if (!length) return;
    HANDLE h = handleOf(f);
    DWORD mode;
    if (f->std && (!h || h == INVALID_HANDLE_VALUE)) {
        if (output) output(f == stderr ? 2 : 1, data, length);
        return;
    }
    if (f->std && length < 0x10000000 && GetConsoleMode(h, &mode)) {
        if (writeConsole(h, data, length) < 0) f->err = 1;
    } else if (writeAll(h, data, length) < 0) {
        f->err = 1;
    }
}

FILE* fopen (const char* restrict path, const char* restrict mode) {
    DWORD access, disposition;
    bool plus = strchr(mode, '+') != NULL, append = false;
    switch (mode[0]) {
        case 'r': access = GENERIC_READ | (plus ? GENERIC_WRITE : 0); disposition = OPEN_EXISTING; break;
        case 'w': access = GENERIC_WRITE | (plus ? GENERIC_READ : 0); disposition = CREATE_ALWAYS; break;
        case 'a': access = GENERIC_WRITE | (plus ? GENERIC_READ : 0); disposition = OPEN_ALWAYS; append = true; break;
        default: return NULL;
    }
    WCHAR* w = w4sys_wide(path);
    if (!w) return NULL;
    HANDLE h = CreateFileW(w, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, disposition,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    if (append) SetFilePointerEx(h, 0, NULL, FILE_END);
    FILE* f = calloc(1, sizeof(FILE));
    if (!f) {
        CloseHandle(h);
        return NULL;
    }
    f->h = h;
    return f;
}

int fclose (FILE* f) {
    if (!f) return EOF;
    int r = f->std ? 0 : (CloseHandle(f->h) ? 0 : EOF);
    free(f->buf);
    if (!f->std) free(f);
    return r;
}

int fflush (FILE* f) {
    (void)f;                 // nothing is buffered for writing
    return 0;
}

// One read; 0 at the end (a closed pipe is the end too), -1 on an error.
static long readSome (FILE* f, void* data, size_t n) {
    HANDLE h = handleOf(f);
    if (!h || h == INVALID_HANDLE_VALUE) return -1;
    DWORD got = 0;
    if (!ReadFile(h, data, n > 0x40000000 ? 0x40000000 : (DWORD)n, &got, NULL)) {
        return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
    }
    return (long)got;
}

static int fill (FILE* f) {
    if (!f->buf && !(f->buf = malloc(BUF))) return f->err = 1, -1;
    long r = readSome(f, f->buf, BUF);
    if (r < 0) return f->err = 1, -1;
    if (r == 0) return f->eof = 1, -1;
    f->pos = 0;
    f->len = (size_t)r;
    return 0;
}

size_t fread (void* restrict ptr, size_t size, size_t count, FILE* restrict f) {
    size_t want = size * count, got = 0;
    unsigned char* out = ptr;
    if (size == 0 || count == 0) return 0;
    while (got < want) {
        if (f->pos < f->len) {
            size_t n = f->len - f->pos;
            if (n > want - got) n = want - got;
            memcpy(out + got, f->buf + f->pos, n);
            f->pos += n;
            got += n;
        } else if (want - got >= BUF) {          // large read: straight into the caller's buffer
            long r = readSome(f, out + got, want - got);
            if (r < 0) { f->err = 1; break; }
            if (r == 0) { f->eof = 1; break; }
            got += (size_t)r;
        } else if (fill(f) < 0) {
            break;
        }
    }
    return got / size;
}

size_t fwrite (const void* restrict ptr, size_t size, size_t count, FILE* restrict f) {
    if (size == 0 || count == 0) return 0;
    if (f->std) {
        __w4libc_write(f, ptr, size * count);
        return f->err ? 0 : count;
    }
    if (writeAll(f->h, ptr, size * count) < 0) {
        f->err = 1;
        return 0;
    }
    return count;
}

int fgetc (FILE* f) {
    if (f->pos >= f->len && fill(f) < 0) return EOF;
    return f->buf[f->pos++];
}

int getc (FILE* f) {
    return fgetc(f);
}

char* fgets (char* restrict s, int size, FILE* restrict f) {
    int i = 0, c = 0;
    if (size <= 0) return NULL;
    while (i < size - 1 && (c = fgetc(f)) != EOF) {
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (i == 0 && c == EOF) return NULL;
    s[i] = 0;
    return s;
}

int fseek (FILE* f, long offset, int whence) {
    LONGLONG off = offset;
    if (whence == SEEK_CUR) off -= (LONGLONG)(f->len - f->pos);
    f->pos = f->len = 0;
    f->eof = 0;
    DWORD method = whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END;
    return SetFilePointerEx(handleOf(f), off, NULL, method) ? 0 : -1;
}

long ftell (FILE* f) {
    LONGLONG pos;
    if (!SetFilePointerEx(handleOf(f), 0, &pos, FILE_CURRENT)) return -1;
    return (long)(pos - (LONGLONG)(f->len - f->pos));
}

int feof (FILE* f)   { return f->eof; }
int ferror (FILE* f) { return f->err; }
