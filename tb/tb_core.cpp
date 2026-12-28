// Runs poly_core through the secret-key part of decryption and compares every
// slot after every step with the reference model. Also checks that operations
// leave other slots alone and that latency never depends on the data.
// Built twice: MASKED = 1, and MASKED = 0 (share 0 only).
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include "Vpoly_core.h"
#include "verilated.h"

#ifndef MASKED
#define MASKED 1
#endif
typedef std::array<int, 256> Poly;
enum { NTT, INTT, MAC, DEC };
enum { S0, S1, U, W0, W1 };
static const int Q = 3329;
static Vpoly_core d;
static std::mt19937 rng(1);
static int errors = 0, checks = 0, lat[4] = {0, 0, 0, 0};

static void tick() {
    d.rnd = rng() & 0x3fff;
    d.clk = 0; d.eval(); d.clk = 1; d.eval();
}
static void load(int slot, const Poly &p) {
    d.host_we = 1; d.host_slot = slot;
    for (int i = 0; i < 128; i++) { d.host_pair = i; d.host_wdata = p[2*i] | p[2*i+1] << 12; tick(); }
    d.host_we = 0;
}
static void result(int bad, const char *what) {
    checks++;
    if (bad) { if (errors++ < 10) printf("FAIL %s: %d wrong\n", what, bad); }
}
static void expect(int slot, const Poly &p, const char *what) {
    int bad = 0;
    d.host_slot = slot; d.host_re = 1;
    for (int i = 0; i < 128; i++) {
        d.host_pair = i; tick();
        bad += (d.host_rdata != (unsigned)(p[2*i] | p[2*i+1] << 12));
    }
    d.host_re = 0;
    result(bad, what);
}
static void run(int op, int slot, int share, int first) {
    d.op = op; d.slot = slot; d.share = share; d.first = first;
    d.start = 1; tick(); d.start = 0;
    int c = 1;                                  // cycles from start to done
    while (!d.done) { tick(); if (++c > 20000) { printf("FAIL timeout op %d\n", op); exit(1); } }
    if (!lat[op]) lat[op] = c;
    result(lat[op] != c, "constant latency");
}
static unsigned msg(int share, int word) {
    d.msg_re = 1; d.msg_share = share; d.msg_word = word; tick(); d.msg_re = 0;
    return d.msg_rdata;
}

int main(int argc, char **argv) {
    std::ifstream f(argv[1]);
    int n = 0, ones = 0;
    f >> n;
    d.rst_n = 0; tick(); tick(); d.rst_n = 1; tick();
    for (int t = 0; t < n; t++) {
        Poly s0, s1, a, ah, ia, x0, x1, y0, y1, w0, w1, v, m;
        for (Poly *p : {&s0, &s1, &a, &ah, &ia, &x0, &x1, &y0, &y1, &w0, &w1, &v, &m})
            for (int &x : *p) f >> x;
        if (!f) { printf("FAIL short vector file\n"); return 1; }
        load(S0, s0);
        if (MASKED) load(S1, s1);
        load(U, a); run(INTT, U, 0, 0); expect(U, ia, "INTT");
        load(U, a); run(NTT, U, 0, 0);  expect(U, ah, "NTT");
        run(MAC, 0, 0, 1);              expect(W0, x0, "MAC first, share 0");
        if (MASKED) { run(MAC, 0, 1, 1); expect(W1, x1, "MAC first, share 1"); }
        run(MAC, 0, 0, 0);              expect(W0, y0, "MAC accumulate, share 0");
        if (MASKED) { run(MAC, 0, 1, 0); expect(W1, y1, "MAC accumulate, share 1"); }
        expect(S0, s0, "S0 kept"); expect(U, ah, "U kept");
        if (MASKED) expect(S1, s1, "S1 kept");
        run(INTT, W0, 0, 0);            expect(W0, w0, "INTT W0");
        if (MASKED) { run(INTT, W1, 0, 0); expect(W1, w1, "INTT W1"); }
        else for (int i = 0; i < 256; i++) v[i] = (v[i] - w1[i] + Q) % Q;
        load(U, v);
        run(DEC, 0, 0, 0);
        int bad = 0;
        for (int w = 0; w < 8; w++) {
            unsigned r0 = msg(0, w), r1 = MASKED ? msg(1, w) : 0;
            ones += __builtin_popcount(r0);
            for (int b = 0; b < 32; b++) bad += (((r0 ^ r1) >> b & 1) != (unsigned)m[32*w+b]);
        }
        result(bad, "message");
    }
    if (n == 0) { printf("FAIL no vectors\n"); return 1; }
    double bias = ones / (256.0 * n);
    if (MASKED && (bias < 0.45 || bias > 0.55)) { errors++; printf("FAIL share 0 biased: %f\n", bias); }
    printf("poly_core MASKED=%d: %d vector sets, %d checks, %d errors\n", MASKED, n, checks, errors);
    printf("CYCLES masked=%d ntt=%d intt=%d mac=%d decode=%d\n", MASKED, lat[0], lat[1], lat[2], lat[3]);
    return errors != 0;
}
