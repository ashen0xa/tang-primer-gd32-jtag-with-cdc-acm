// SPDX-License-Identifier: MIT
// Freestanding build. libopencm3 needs only these byte operations.
#include <string.h>

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *out = dst;
    const unsigned char *in = src;
    while (n--)
        *out++ = *in++;
    return dst;
}

void *memset(void *dst, int value, size_t n) {
    unsigned char *out = dst;
    while (n--)
        *out++ = value;
    return dst;
}

size_t strlen(const char *p) {
    const char *end = p;
    while (*end)
        ++end;
    return end - p;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return x[i] - y[i];
    return 0;
}
