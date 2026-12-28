// Exhaustive check of the butterfly against plain integer arithmetic.
//   1. all q^2 products       (forward, a = 0)
//   2. all q^2 sums/differences (forward, z = 1)
//   3. all q^2 inverse add/sub/halve (inverse, z = 1)
//   4. random a, b, z in both modes, mode changing every cycle
#include <cstdint>
#include <cstdio>
#include <random>
#include "Vbutterfly.h"
#include "verilated.h"

static const int64_t Q = 3329, HALF = 1665, LAT = 5;
struct Exp { int u, v; };
static Vbutterfly dut;
static Exp pipe_[8];
static uint64_t n = 0, errors = 0;

static void step(int inv, int a, int b, int z) {
    Exp e;
    if (inv) {
        e.u = (int)((a + b) * HALF % Q);
        e.v = (int)(((b - a + Q) % Q) * z % Q * HALF % Q);
    } else {
        int64_t m = (int64_t)b * z % Q;
        e.u = (int)((a + m) % Q);
        e.v = (int)((a - m + Q) % Q);
    }
    dut.inverse = inv; dut.a = a; dut.b = b; dut.z = z;
    dut.clk = 0; dut.eval();
    dut.clk = 1; dut.eval();
    pipe_[n % 8] = e;
    n++;
    if (n >= (uint64_t)LAT) {
        Exp x = pipe_[(n - LAT) % 8];
        if (dut.u != x.u || dut.v != x.v) {
            if (errors++ < 5) printf("mismatch: got %d,%d want %d,%d\n", dut.u, dut.v, x.u, x.v);
        }
    }
}

int main() {
    for (int b = 0; b < Q; b++) for (int z = 0; z < Q; z++) step(0, 0, b, z);
    for (int a = 0; a < Q; a++) for (int b = 0; b < Q; b++) step(0, a, b, 1);
    for (int a = 0; a < Q; a++) for (int b = 0; b < Q; b++) step(1, a, b, 1);
    std::mt19937 r(1);
    for (int i = 0; i < 2000000; i++) step(r() & 1, r() % Q, r() % Q, r() % Q);
    for (int i = 0; i < LAT; i++) step(0, 0, 0, 0);
    printf("butterfly: %llu operations, %llu errors\n", (unsigned long long)n, (unsigned long long)errors);
    return errors != 0;
}
