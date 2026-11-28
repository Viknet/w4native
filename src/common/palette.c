// SPDX-License-Identifier: ISC
#include "palette.h"

static int hexDigit (char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int w4n_paletteParse (const char* text, size_t length, uint32_t out[4]) {
    uint32_t colours[4];
    int count = 0;
    size_t i = 0;

    while (i < length) {
        char c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#') {
            i++;
            continue;
        }
        // A token must be exactly 6 hex digits followed by whitespace/end.
        uint32_t value = 0;
        int digits = 0;
        while (i < length && hexDigit(text[i]) >= 0) {
            value = (value << 4) | (uint32_t)hexDigit(text[i]);
            digits++;
            i++;
        }
        if (digits != 6 || (i < length && text[i] != ' ' && text[i] != '\t' && text[i] != '\r' && text[i] != '\n')) {
            return -1;
        }
        if (count == 4) {
            return -1;                       // more than 4 colours
        }
        colours[count++] = value;
    }
    if (count != 4) {
        return -1;
    }

    for (int k = 0; k < 4; k++) {
        out[k] = colours[k];
    }
    return 0;
}
