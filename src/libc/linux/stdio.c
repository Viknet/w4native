// SPDX-License-Identifier: ISC
// Linux streams: stdout/stderr unbuffered (each printf is one write), files
// with a read buffer. Enough for cart, save and palette files.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../internal.h"
#include "w4sys.h"

#define BUF 4096

struct w4libc_FILE {
    int            fd;
    int            eof, err;
    unsigned char* buf;      // read buffer (files only)
    size_t         pos, len; // unread bytes: buf[pos..len)
};

static struct w4libc_FILE stdinFile = { 0 }, stdoutFile = { 1 }, stderrFile = { 2 };
FILE* const stdin = &stdinFile;
FILE* const stdout = &stdoutFile;
FILE* const stderr = &stderrFile;

static int writeAll (int fd, const void* data, size_t n) {
    const char* p = data;
    while (n > 0) {
        long w = w4sys_write(fd, p, n);
        if (w == -EINTR) continue;
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

void __w4libc_write (FILE* f, const char* data, size_t length) {
    if (length && writeAll(f->fd, data, length) < 0) f->err = 1;
}

FILE* fopen (const char* restrict path, const char* restrict mode) {
    int flags;
    switch (mode[0]) {
        case 'r': flags = strchr(mode, '+') ? O_RDWR : O_RDONLY; break;
        case 'w': flags = (strchr(mode, '+') ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC; break;
        case 'a': flags = (strchr(mode, '+') ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND; break;
        default: return NULL;
    }
    long fd = w4sys_open(path, flags | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    FILE* f = calloc(1, sizeof(FILE));
    if (!f) {
        w4sys_close((int)fd);
        return NULL;
    }
    f->fd = (int)fd;
    return f;
}

int fclose (FILE* f) {
    if (!f) return EOF;
    int r = w4sys_close(f->fd) < 0 ? EOF : 0;
    free(f->buf);
    free(f);
    return r;
}

int fflush (FILE* f) {
    (void)f;                 // nothing is buffered for writing
    return 0;
}

static int fill (FILE* f) {
    if (!f->buf && !(f->buf = malloc(BUF))) return f->err = 1, -1;
    long r;
    do r = w4sys_read(f->fd, f->buf, BUF); while (r == -EINTR);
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
            long r = w4sys_read(f->fd, out + got, want - got);
            if (r == -EINTR) continue;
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
    if (writeAll(f->fd, ptr, size * count) < 0) {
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
    if (whence == SEEK_CUR) offset -= (long)(f->len - f->pos);
    f->pos = f->len = 0;
    f->eof = 0;
    return w4sys_lseek(f->fd, offset, whence) < 0 ? -1 : 0;
}

long ftell (FILE* f) {
    long r = w4sys_lseek(f->fd, 0, SEEK_CUR);
    return r < 0 ? -1 : r - (long)(f->len - f->pos);
}

int feof (FILE* f)   { return f->eof; }
int ferror (FILE* f) { return f->err; }
