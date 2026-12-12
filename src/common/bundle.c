// SPDX-License-Identifier: ISC
#include "bundle.h"

static uint32_t le32 (const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int w4n_bundleParse (const uint8_t* footer, uint64_t fileSize,
                     uint64_t* cartOffset, uint32_t* cartLength, char title[W4N_BUNDLE_TITLE_MAX]) {
    if (fileSize < W4N_BUNDLE_FOOTER_SIZE || le32(footer) != W4N_BUNDLE_MAGIC) {
        return -1;
    }
    uint32_t length = le32(footer + 4 + 128);
    if (length == 0 || length > W4N_CART_MAX || length > fileSize - W4N_BUNDLE_FOOTER_SIZE) {
        return -1;
    }
    for (int i = 0; i < W4N_BUNDLE_TITLE_MAX; i++) {
        title[i] = (char)footer[4 + i];
    }
    title[W4N_BUNDLE_TITLE_MAX - 1] = 0;
    *cartLength = length;
    *cartOffset = fileSize - W4N_BUNDLE_FOOTER_SIZE - length;
    return 0;
}
