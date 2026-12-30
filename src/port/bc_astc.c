/* bc_astc.c - the game's DXT blocks for GPUs without DXT: to RGBA8, or straight
 * to ASTC 4x4, block by block. No GL here: the texture tool uses it too. */
#include <string.h>
#include "bc_astc.h"

/* ------------------------------------------------------------- to RGBA8 */
static void bc_color(const uint8_t *s, uint8_t (*o)[4], int one)
{
    unsigned a = s[0] | s[1] << 8, b = s[2] | s[3] << 8, bits = s[4] | s[5] << 8 | s[6] << 16 | (unsigned)s[7] << 24;
    int c[4][4];
    for (int k = 0; k < 2; k++) {
        unsigned v = k ? b : a;
        c[k][0] = (int)((v >> 11) * 255 / 31); c[k][1] = (int)((v >> 5 & 63) * 255 / 63); c[k][2] = (int)((v & 31) * 255 / 31); c[k][3] = 255;
    }
    for (int i = 0; i < 4; i++) {
        if (a > b || !one) { c[2][i] = (2 * c[0][i] + c[1][i]) / 3; c[3][i] = (c[0][i] + 2 * c[1][i]) / 3; }
        else { c[2][i] = (c[0][i] + c[1][i]) / 2; c[3][i] = 0; }
    }
    c[2][3] = 255; c[3][3] = a > b || !one ? 255 : 0;
    for (int i = 0; i < 16; i++, bits >>= 2) for (int k = 0; k < 4; k++) o[i][k] = (uint8_t)c[bits & 3][k];
}
void pgl_bc_block(uint32_t f, const uint8_t *s, uint8_t (*o)[4])
{
    if (f == 0x83F0 || f == 0x83F1) { bc_color(s, o, 1); if (f == 0x83F0) for (int i = 0; i < 16; i++) o[i][3] = 255; return; }
    bc_color(s + 8, o, 0);
    if (f == 0x83F2) { for (int i = 0; i < 16; i++) o[i][3] = (uint8_t)((s[i / 2] >> (i & 1) * 4 & 15) * 17); return; }
    int a = s[0], b = s[1], p[8] = { a, b };
    for (int i = 1; i < 7; i++) p[i + 1] = a > b ? ((7 - i) * a + i * b) / 7 : i < 5 ? ((5 - i) * a + i * b) / 5 : i == 5 ? 0 : 255;
    uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= (uint64_t)s[2 + i] << 8 * i;
    for (int i = 0; i < 16; i++, bits >>= 3) o[i][3] = (uint8_t)p[bits & 7];
}

/* -------------------------------------------------------------- to ASTC */
/* Both formats keep two end colours and a weight per pixel, so a block is
 * rewritten, not searched for. An opaque block and a block of one colour with
 * soft alpha come out as good as exact; one with both keeps four steps of alpha. */
static uint8_t trit_of[243];            /* five trits -> their eight bits */
static uint8_t q48[256], q192[256];     /* colour value -> its code */
static uint8_t u48[48], u192[192];
static int ready;
static int unq(int code, int bits, int c)
{
    int m = code & ((1 << bits) - 1), t = code >> bits, a = m & 1 ? 0x1FF : 0, hi = m >> 1, b;
    b = bits == 4 ? hi << 6 | hi : hi << 4 | hi >> 4;         /* dcb000dcb, fedcb000f */
    int v = (t * c + b) ^ a;
    return (a & 0x80) | v >> 2;
}
void bc_astc_init(void)
{
    if (ready) return;
    for (int T = 0; T < 256; T++) {
        int t0, t1, t2, t3, t4, C;
        if ((T >> 2 & 7) == 7) { C = (T >> 5 & 7) << 2 | (T & 3); t4 = t3 = 2; }
        else { C = T & 31; if ((T >> 5 & 3) == 3) { t4 = 2; t3 = T >> 7; } else { t4 = T >> 7; t3 = T >> 5 & 3; } }
        if ((C & 3) == 3) { t2 = 2; t1 = C >> 4 & 1; t0 = (C >> 3 & 1) << 1 | ((C >> 2 & 1) & ~(C >> 3 & 1)); }
        else if ((C >> 2 & 3) == 3) { t2 = 2; t1 = 2; t0 = C & 3; }
        else { t2 = C >> 4 & 1; t1 = C >> 2 & 3; t0 = (C >> 1 & 1) << 1 | ((C & 1) & ~(C >> 1 & 1)); }
        int i = t0 + 3 * t1 + 9 * t2 + 27 * t3 + 81 * t4;
        /* a short run needs the bits it leaves out to be zero */
        if (i < 243 && (!trit_of[i] || T < trit_of[i])) trit_of[i] = (uint8_t)T;
    }
    trit_of[0] = 0;
    for (int i = 0; i < 48; i++) u48[i] = (uint8_t)unq(i, 4, 22);
    for (int i = 0; i < 192; i++) u192[i] = (uint8_t)unq(i, 6, 5);
    for (int v = 0; v < 256; v++) {
        int best = 999;
        for (int i = 0; i < 48; i++) { int d = v > u48[i] ? v - u48[i] : u48[i] - v; if (d < best) { best = d; q48[v] = (uint8_t)i; } }
        best = 999;
        for (int i = 0; i < 192; i++) { int d = v > u192[i] ? v - u192[i] : u192[i] - v; if (d < best) { best = d; q192[v] = (uint8_t)i; } }
    }
    ready = 1;
}
typedef struct { uint64_t w[2]; } B128;
static inline void put(B128 *b, unsigned at, unsigned n, uint64_t v)
{
    if (at < 64) { b->w[0] |= v << at; if (at + n > 64) b->w[1] |= v >> (64 - at); } else b->w[1] |= v << (at - 64);
}
/* eight values of `bits` bits and a trit each */
static void put_trits(B128 *b, unsigned at, const uint8_t *c, unsigned bits)
{
    static const uint8_t sh[5] = { 0, 2, 4, 5, 7 }, n[5] = { 2, 2, 1, 2, 1 };
    for (int g = 0; g < 8; g += 5) {
        int k = g ? 3 : 5, i = 0;
        for (int j = k - 1; j >= 0; j--) i = i * 3 + (c[g + j] >> bits);
        unsigned T = trit_of[i];
        for (int j = 0; j < k; j++) {
            put(b, at, bits, c[g + j] & ((1u << bits) - 1)); at += bits;
            put(b, at, n[j], T >> sh[j] & ((1u << n[j]) - 1)); at += n[j];
        }
    }
}
static inline uint32_t rev2(uint32_t v) { return (v & 1) << 1 | (v >> 1 & 1); }
static inline uint32_t rev3(uint32_t v) { return (v & 1) << 2 | (v & 2) | (v >> 2 & 1); }
static void out(const B128 *b, uint8_t *o) { memcpy(o, b->w, 16); }

void bc_astc_block(uint32_t f, const uint8_t *s, uint8_t *o)
{
    const int dxt1 = f == 0x83F0 || f == 0x83F1;
    const uint8_t *q = dxt1 ? s : s + 8;
    unsigned a = q[0] | q[1] << 8, b = q[2] | q[3] << 8;
    uint32_t bits = q[4] | q[5] << 8 | q[6] << 16 | (uint32_t)q[7] << 24;
    const int four = !dxt1 || a > b;
    uint8_t e[2][4], ci[16], ai[16];
    for (int k = 0; k < 2; k++) {
        unsigned v = k ? b : a;
        e[k][0] = (uint8_t)((v >> 11) * 255 / 31); e[k][1] = (uint8_t)((v >> 5 & 63) * 255 / 63); e[k][2] = (uint8_t)((v & 31) * 255 / 31); e[k][3] = 255;
    }
    int used = 0;
    for (int i = 0; i < 16; i++) { ci[i] = bits >> 2 * i & 3; used |= 1 << ci[i]; }
    const int one_colour = a == b || used == 1 || used == 2;
    int soft = 0;
    if (dxt1) { if (!four && used & 8 && f == 0x83F1) { soft = 1; for (int i = 0; i < 16; i++) ai[i] = ci[i] == 3 ? 7 : 0; } }
    else {
        uint8_t px[16];
        int lo = 255, hi = 0;
        if (f == 0x83F2) for (int i = 0; i < 16; i++) px[i] = (uint8_t)((s[i / 2] >> (i & 1) * 4 & 15) * 17);
        else {
            int p0 = s[0], p1 = s[1], p[8] = { p0, p1 };
            for (int i = 1; i < 7; i++) p[i + 1] = p0 > p1 ? ((7 - i) * p0 + i * p1) / 7 : i < 5 ? ((5 - i) * p0 + i * p1) / 5 : i == 5 ? 0 : 255;
            uint64_t m = 0;
            for (int i = 0; i < 6; i++) m |= (uint64_t)s[2 + i] << 8 * i;
            for (int i = 0; i < 16; i++, m >>= 3) px[i] = (uint8_t)p[m & 7];
        }
        for (int i = 0; i < 16; i++) { if (px[i] < lo) lo = px[i]; if (px[i] > hi) hi = px[i]; }
        if (hi == 0) { memset(o, 0, 16); o[0] = 0xFC; o[1] = 0xFD; memset(o + 2, 0xFF, 6);      /* one colour for all, transparent */
            for (int i = 0; i < 3; i++) { int v = (e[0][i] + e[1][i]) / 2; o[8 + 2 * i] = o[9 + 2 * i] = (uint8_t)v; } return; }
        if (lo < 255) {
            soft = 1; e[0][3] = (uint8_t)hi; e[1][3] = (uint8_t)lo;
            int r = hi - lo; for (int i = 0; i < 16; i++) ai[i] = r ? (uint8_t)(((hi - px[i]) * 14 + r) / (2 * r)) : 0;
        }
    }
    if (dxt1 && soft) e[1][3] = 0;
    B128 w = { { 0, 0 } };
    uint8_t c[8];
    if (!soft) {                          /* RGB, eight bits an end */
        int sw = e[1][0] + e[1][1] + e[1][2] < e[0][0] + e[0][1] + e[0][2];
        for (int i = 0; i < 3; i++) { c[2 * i] = e[sw][i]; c[2 * i + 1] = e[!sw][i]; }
        for (int i = 0; i < 6; i++) put(&w, 17 + 8 * (unsigned)i, 8, c[i]);
        put(&w, 13, 4, 8);
        if (four) {
            static const uint8_t m[4] = { 0, 3, 1, 2 };
            put(&w, 0, 11, 0x42);
            for (unsigned i = 0; i < 16; i++) put(&w, 126 - 2 * i, 2, rev2(sw ? 3u - m[ci[i]] : m[ci[i]]));
        } else {
            static const uint8_t m[4] = { 0, 7, 3, 7 };
            put(&w, 0, 11, 0x53);
            for (unsigned i = 0; i < 16; i++) put(&w, 125 - 3 * i, 3, rev3(sw ? 7u - m[ci[i]] : m[ci[i]]));
        }
        out(&w, o); return;
    }
    put(&w, 13, 4, 12);
    const uint8_t *Q = one_colour ? q192 : q48, *U = one_colour ? u192 : u48;
    if (one_colour && a != b) memcpy(used == 1 ? e[1] : e[0], used == 1 ? e[0] : e[1], 3);
    int s0 = 0, s1 = 0;
    for (int i = 0; i < 3; i++) { s0 += U[Q[e[0][i]]]; s1 += U[Q[e[1][i]]]; }
    int sw = s1 < s0;
    for (int i = 0; i < 4; i++) { c[2 * i] = Q[e[sw][i]]; c[2 * i + 1] = Q[e[!sw][i]]; }
    if (one_colour) {
        put(&w, 0, 11, 0x53);
        put_trits(&w, 17, c, 6);
        for (unsigned i = 0; i < 16; i++) put(&w, 125 - 3 * i, 3, rev3(sw ? 7u - ai[i] : ai[i]));
    } else {
        static const uint8_t m4[4] = { 0, 3, 1, 2 }, m3[4] = { 0, 3, 1, 0 };
        put(&w, 0, 11, 0x442);
        put_trits(&w, 17, c, 4);
        put(&w, 62, 2, 3);                /* the second set of weights is alpha's */
        for (unsigned i = 0; i < 16; i++) {
            unsigned x = four ? m4[ci[i]] : m3[ci[i]], y = (ai[i] * 3u + 3) / 7;
            if (sw) { x = 3 - x; y = 3 - y; }
            put(&w, 126 - 4 * i, 2, rev2(x)); put(&w, 124 - 4 * i, 2, rev2(y));
        }
    }
    out(&w, o);
}

uint64_t bc_hash(const void *p, size_t n, uint32_t f, uint32_t w, uint32_t h)
{
    const uint8_t *s = p; uint64_t x = 0x9E3779B97F4A7C15ull ^ ((uint64_t)f << 32 | w << 16 | h), v;
    for (; n >= 8; n -= 8, s += 8) { memcpy(&v, s, 8); x = (x ^ v) * 0xD6E8FEB86659FD93ull; x ^= x >> 32; }
    return x ? x : 1;
}
