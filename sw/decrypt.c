// K-PKE.Decrypt (FIPS 203, Algorithm 15) three ways on the RISC-V core: in
// software, and on the accelerator with or without masking, depending on which
// hardware was built. Results must match the expected messages in vectors.h.
//
// The software version is plain C for comparison. It is not tuned assembly, and
// it uses the unmasked key.
#include "mlkem.h"
#include "vectors.h"            // generated: K, DU, DV, ciphertexts, key and shares

#define Q 3329u
#define REPORT(i) (*(volatile uint32_t *)(0x50000000u + 4 * (i)))   // read by the testbench
// The compiler may call memset even in freestanding code.
void *memset(void *d, int c, unsigned long n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }

static uint16_t u[K][256], v[256], acc[256];

static inline uint32_t cycles(void) { uint32_t c; __asm__ volatile("csrr %0, cycle" : "=r"(c)); return c; }
static inline uint32_t mulhu(uint32_t a, uint32_t b) { uint32_t r; __asm__("mulhu %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
// x < 2^24: the same Barrett constant as the hardware, shifted into a mulhu
static inline uint32_t red(uint32_t x) { x -= mulhu(x, 5039u << 8) * Q; return x >= Q ? x - Q : x; }
static inline uint32_t addq(uint32_t a, uint32_t b) { a += b; return a >= Q ? a - Q : a; }
static inline uint32_t subq(uint32_t a, uint32_t b) { return a >= b ? a - b : a + Q - b; }

// Unpack 256 d-bit values and apply Decompress_d.
static const uint8_t *unpack(uint16_t *p, const uint8_t *c, int d) {
    uint32_t buf = 0; int n = 0;
    for (int i = 0; i < 256; i++) {
        while (n < d) { buf |= (uint32_t)*c++ << n; n += 8; }
        p[i] = ((buf & ((1u << d) - 1)) * Q + (1u << (d - 1))) >> d;
        buf >>= d; n -= d;
    }
    return c;
}
static void ntt(uint16_t *f) {
    int i = 1;
    for (int len = 128; len >= 2; len >>= 1)
        for (int st = 0; st < 256; st += 2 * len) {
            uint32_t z = zetas[i++];
            for (int j = st; j < st + len; j++) {
                uint32_t t = red(z * f[j + len]), a = f[j];
                f[j + len] = subq(a, t); f[j] = addq(a, t);
            }
        }
}
static void intt(uint16_t *f) {
    int i = 127;
    for (int len = 2; len <= 128; len <<= 1)
        for (int st = 0; st < 256; st += 2 * len) {
            uint32_t z = zetas[i--];
            for (int j = st; j < st + len; j++) {
                uint32_t a = f[j], b = f[j + len];
                f[j] = addq(a, b); f[j + len] = red(z * subq(b, a));
            }
        }
    for (int j = 0; j < 256; j++) f[j] = red(3303u * f[j]);     // 1/128
}
static void mac(uint16_t *w, const uint16_t *a, const uint16_t *b) {
    for (int i = 0; i < 128; i++, a += 2, b += 2, w += 2) {
        uint32_t g = zetas[64 + i / 2];
        if (i & 1) g = Q - g;
        w[0] = addq(w[0], addq(red((uint32_t)a[0] * b[0]), red(red((uint32_t)a[1] * b[1]) * g)));
        w[1] = addq(w[1], addq(red((uint32_t)a[0] * b[1]), red((uint32_t)a[1] * b[0])));
    }
}
static void software(uint32_t m[8]) {
    for (int i = 0; i < 256; i++) acc[i] = 0;
    for (int k = 0; k < K; k++) { ntt(u[k]); mac(acc, key[k], u[k]); }
    intt(acc);
    for (int w = 0; w < 8; w++) {
        uint32_t x = 0;
        for (int b = 0; b < 32; b++) x |= (uint32_t)(subq(subq(v[32*w + b], acc[32*w + b]), 833) < 1664) << b;
        m[w] = x;
    }
}
static void accelerated(uint32_t shares, uint32_t m[2][8]) {
    for (int k = 0; k < K; k++) {
        for (uint32_t s = 0; s < shares; s++) hw_load(SLOT_S0 + s, shares == 1 ? key[k] : key_share[s][k]);
        hw_load(SLOT_U, u[k]);
        hw_run(OP_NTT, SLOT_U, 0, 0);
        for (uint32_t s = 0; s < shares; s++) hw_run(OP_MAC, 0, s, k == 0);
    }
    for (uint32_t s = 0; s < shares; s++) hw_run(OP_INTT, SLOT_W0 + s, 0, 0);
    hw_load(SLOT_U, v);
    hw_run(OP_DECODE, 0, 0, 0);
    for (uint32_t s = 0; s < shares; s++) hw_message(s, m[s]);
}

int main(void) {
    static const uint32_t seed[5] = {0x243f6a88, 0x85a308d3, 0x13198a2e, 0x03707344, 0xa4093822};
    uint32_t masked = hw_masked(), t0, t1, t2;
    if (masked) hw_seed(seed);                  // fixed seed: simulation only
    // Register check: a pair written must read back
    ADDR = SLOT_U << 8 | 77; DATA = 0x0abc0123; ADDR = SLOT_U << 8 | 77;
    if (DATA != 0x0abc0123) return 90;
    for (int c = 0; c < NCT; c++) {
        uint32_t m[2][8] = {{0}}, sw[8], diff = 0;
        t0 = cycles();
        const uint8_t *p = ct[c];
        for (int k = 0; k < K; k++) p = unpack(u[k], p, DU);
        unpack(v, p, DV);
        t1 = cycles();
        accelerated(1 + masked, m);
        t2 = cycles();
        REPORT(0) = t1 - t0; REPORT(1) = t2 - t1;
        for (int w = 0; w < 8; w++) if ((m[0][w] ^ m[1][w]) != msg[c][w]) return 10 + c;
        for (int w = 0; w < 8; w++) diff |= m[0][w] ^ msg[c][w];
        if (masked && !diff) return 30 + c;     // share 0 alone must not be the message
        t0 = cycles();
        software(sw);                           // destroys u, so it runs last
        t1 = cycles();
        REPORT(2) = t1 - t0;
        for (int w = 0; w < 8; w++) if (sw[w] != msg[c][w]) return 50 + c;
    }
    return 0;
}
