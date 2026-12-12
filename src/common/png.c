// SPDX-License-Identifier: ISC
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "png.h"

static uint32_t crcTable[256];

static uint32_t crc (uint32_t c, const uint8_t* data, size_t n) {
    if (!crcTable[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xedb88320u ^ (v >> 1) : v >> 1;
            crcTable[i] = v;
        }
    }
    c = ~c;
    while (n--) c = crcTable[(c ^ *data++) & 0xff] ^ (c >> 8);
    return ~c;
}

static void be32 (uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static int chunk (FILE* f, const char* type, const uint8_t* data, size_t n) {
    uint8_t head[8], tail[4];
    be32(head, (uint32_t)n);
    memcpy(head + 4, type, 4);
    be32(tail, crc(crc(0, head + 4, 4), data, n));
    return fwrite(head, 1, 8, f) == 8 && (n == 0 || fwrite(data, 1, n, f) == n) && fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}

int w4n_pngWrite (const char* path, const uint32_t* pixels, int width, int height) {
    size_t rowBytes = (size_t)width * 3 + 1;                // filter byte + RGB
    size_t raw = rowBytes * (size_t)height;
    size_t blocks = (raw + 65534) / 65535;
    size_t zlen = 2 + raw + blocks * 5 + 4;
    uint8_t* z = malloc(zlen);
    uint8_t* line = malloc(rowBytes);
    if (!z || !line) {
        free(z);
        free(line);
        return -1;
    }

    // zlib stream: header, stored blocks, adler32
    size_t pos = 0, left = raw, block = 0;
    uint32_t a = 1, b = 0;
    z[pos++] = 0x78;
    z[pos++] = 0x01;
    for (int y = 0; y < height; y++) {
        line[0] = 0;                                         // filter: none
        for (int x = 0; x < width; x++) {
            uint32_t c = pixels[(size_t)y * (size_t)width + (size_t)x];
            line[1 + x * 3] = (uint8_t)(c >> 16);
            line[2 + x * 3] = (uint8_t)(c >> 8);
            line[3 + x * 3] = (uint8_t)c;
        }
        for (size_t i = 0; i < rowBytes; i++) {
            if (block == 0) {                                // start a stored block
                size_t n = left < 65535 ? left : 65535;
                z[pos++] = left <= 65535 ? 1 : 0;            // final?
                z[pos++] = (uint8_t)n; z[pos++] = (uint8_t)(n >> 8);
                z[pos++] = (uint8_t)~n; z[pos++] = (uint8_t)(~n >> 8);
                block = n;
            }
            z[pos++] = line[i];
            a = (a + line[i]) % 65521;
            b = (b + a) % 65521;
            block--;
            left--;
        }
    }
    be32(z + pos, (b << 16) | a);
    pos += 4;

    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)width);
    be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;   // 8-bit RGB

    FILE* f = fopen(path, "wb");
    int rc = -1;
    if (f) {
        rc = (fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) == 8 && chunk(f, "IHDR", ihdr, 13) == 0 &&
              chunk(f, "IDAT", z, pos) == 0 && chunk(f, "IEND", NULL, 0) == 0) ? 0 : -1;
        if (fclose(f) != 0) rc = -1;
    }
    free(z);
    free(line);
    return rc;
}
