// Integer work whose results a microcontroller and the computer must agree on. SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdint.h>
#include <string.h>

static uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u + (h >> 13); }

static uint32_t next(uint32_t *s) {
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

// An insertion sort: the qsort of a C library is not the same everywhere, and that of XC8 fails here.
static void sort(int16_t *v, int n) {
    for (int i = 1; i < n; i++) {
        const int16_t x = v[i];
        int j = i;
        for (; j > 0 && v[j - 1] > x; j--)
            v[j] = v[j - 1];
        v[j] = x;
    }
}

// One call per statement: XC8 loses a temporary when both calls sit in one expression.
static uint16_t fib(uint8_t n) {
    if (n < 2)
        return n;
    const uint16_t a = fib(n - 1);
    return (uint16_t)(a + fib(n - 2));
}

// Each test returns a checksum.
static uint32_t test8(uint32_t seed) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 300; i++) {
        uint8_t a = (uint8_t)next(&seed), b = (uint8_t)next(&seed);
        int8_t sa = (int8_t)a, sb = (int8_t)b;
        h = mix(h, (uint8_t)(a + b));
        h = mix(h, (uint8_t)(a - b));
        h = mix(h, (uint16_t)((uint16_t)a * b));
        h = mix(h, (uint16_t)(sa * sb));
        h = mix(h, (uint16_t)(sa * b));
        if (b) h = mix(h, (uint8_t)(a / b)), h = mix(h, (uint8_t)(a % b));
        if (sb && !(sa == -128 && sb == -1)) h = mix(h, (uint8_t)(sa / sb)), h = mix(h, (uint8_t)(sa % sb));
        h = mix(h, (uint8_t)(a >> (b & 7))), h = mix(h, (uint8_t)(sa >> (b & 7))), h = mix(h, (uint8_t)(a << (b & 7)));
        h = mix(h, (uint8_t)((a << 4) | (a >> 4)));
        h = mix(h, a < b), h = mix(h, sa < sb), h = mix(h, a == b);
        h = mix(h, (uint8_t)(a & b)), h = mix(h, (uint8_t)(a | b)), h = mix(h, (uint8_t)(a ^ ~b));
    }
    return h;
}

static uint32_t test16(uint32_t seed) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 300; i++) {
        uint16_t a = (uint16_t)next(&seed), b = (uint16_t)next(&seed);
        int16_t sa = (int16_t)a, sb = (int16_t)b;
        h = mix(h, (uint16_t)(a + b)), h = mix(h, (uint16_t)(a - b)), h = mix(h, (uint32_t)a * b);
        h = mix(h, (uint32_t)((int32_t)sa * sb));
        if (b) h = mix(h, a / b), h = mix(h, a % b);
        if (sb && !(sa == -32768 && sb == -1)) h = mix(h, (uint16_t)(sa / sb)), h = mix(h, (uint16_t)(sa % sb));
        h = mix(h, (uint16_t)(a >> (b & 15))), h = mix(h, (uint16_t)(sa >> (b & 15)));
        h = mix(h, (uint16_t)(a << (b & 15)));
        h = mix(h, a < b), h = mix(h, sa < sb), h = mix(h, sa <= sb), h = mix(h, a >= b);
        h = mix(h, (uint16_t)(a + 63)), h = mix(h, (uint16_t)(a - 63));
    }
    return h;
}

static uint32_t test32(uint32_t seed) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 200; i++) {
        const uint32_t a = next(&seed), wide = next(&seed), b = wide >> (next(&seed) & 31); // one call after another
        int32_t sa = (int32_t)a, sb = (int32_t)b;
        h = mix(h, a + b), h = mix(h, a - b), h = mix(h, a * b), h = mix(h, (uint32_t)((int64_t)sa * sb));
        if (b) h = mix(h, a / b), h = mix(h, a % b);
        if (sb && !(sa == INT32_MIN && sb == -1)) h = mix(h, (uint32_t)(sa / sb)), h = mix(h, (uint32_t)(sa % sb));
        h = mix(h, a >> (b & 31)), h = mix(h, (uint32_t)(sa >> (b & 31))), h = mix(h, a << (b & 31));
        h = mix(h, a < b), h = mix(h, sa < sb);
        uint64_t p = (uint64_t)a * b;
        h = mix(h, (uint32_t)(p >> 32)), h = mix(h, (uint32_t)p);
    }
    return h;
}

static uint32_t test_memory(uint32_t seed) {
    static int16_t v[64];
    static char s[96];
    uint32_t h = 2166136261u;
    for (int i = 0; i < 64; i++)
        v[i] = (int16_t)next(&seed);
    sort(v, 64);
    for (int i = 0; i < 64; i++)
        h = mix(h, (uint16_t)v[i]);
    for (int i = 0; i < 95; i++)
        s[i] = (char)(' ' + next(&seed) % 90);
    s[95] = 0;
    h = mix(h, (uint32_t)strlen(s));
    h = mix(h, (uint32_t)(strchr(s, 'A') ? strchr(s, 'A') - s : 99));
    memmove(s + 3, s, 40);
    for (int i = 0; i < 95; i++)
        h = mix(h, (uint8_t)s[i]);
    h = mix(h, fib(18));
    return h;
}

// The same work as test_memory in less RAM, for chips with 128 or 256 bytes.
static uint32_t test_small(uint32_t seed) {
    static int16_t v[24];
    static char s[40];
    uint32_t h = 2166136261u;
    for (int i = 0; i < 24; i++)
        v[i] = (int16_t)next(&seed);
    sort(v, 24);
    for (int i = 0; i < 24; i++)
        h = mix(h, (uint16_t)v[i]);
    for (int i = 0; i < 39; i++)
        s[i] = (char)(' ' + next(&seed) % 90);
    s[39] = 0;
    h = mix(h, (uint32_t)strlen(s));
    h = mix(h, (uint32_t)(strchr(s, 'A') ? strchr(s, 'A') - s : 99));
    memmove(s + 3, s, 20);
    for (int i = 0; i < 39; i++)
        h = mix(h, (uint8_t)s[i]);
    h = mix(h, fib(14));
    return h;
}
