// Compares trivium.sv with a bit-serial model written from the specification,
// and with a published eSTREAM vector (set 1, vector 0).
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include "Vtrivium.h"
#include "verilated.h"

struct Ref {
    std::vector<int> s = std::vector<int>(289, 0);
    int step() {
        int t1 = s[66]^s[93], t2 = s[162]^s[177], t3 = s[243]^s[288], z = t1^t2^t3;
        t1 ^= (s[91]&s[92])^s[171]; t2 ^= (s[175]&s[176])^s[264]; t3 ^= (s[286]&s[287])^s[69];
        for (int i = 288; i > 1; i--) s[i] = s[i-1];
        s[1] = t3; s[94] = t1; s[178] = t2;
        return z;
    }
    void init(const int *k, const int *v) {
        s.assign(289, 0);
        for (int i = 0; i < 80; i++) { s[1+i] = k[i]; s[94+i] = v[i]; }
        s[286] = s[287] = s[288] = 1;
        for (int i = 0; i < 1152; i++) step();
    }
};

int main() {
    Vtrivium d; Ref r; std::mt19937 rng(5);
    int errors = 0;
    d.rst_n = 0; d.clk = 0; d.eval(); d.clk = 1; d.eval(); d.rst_n = 1;
    for (int t = 0; t < 20; t++) {
        int k[80], v[80];
        // Case 0 is the published vector: key 80 00 .. 00, IV 0. eSTREAM numbers key
        // bytes from the top, most significant bit first, so that bit is k[72].
        for (int i = 0; i < 80; i++) { k[i] = t ? rng() & 1 : i == 72; v[i] = t ? rng() & 1 : 0; }
        for (int w = 0; w < 3; w++) { d.key[w] = 0; d.iv[w] = 0; }
        for (int i = 0; i < 80; i++) { d.key[i/32] |= (uint32_t)k[i] << i%32; d.iv[i/32] |= (uint32_t)v[i] << i%32; }
        r.init(k, v);
        d.init = 1; d.clk = 0; d.eval(); d.clk = 1; d.eval(); d.init = 0;
        int c = 0;
        while (!d.ready) { d.clk = 0; d.eval(); d.clk = 1; d.eval(); c++; }
        errors += (c != 72);
        std::vector<uint8_t> bytes(8, 0);
        for (int n = 0; n < 4000; n++) {
            int z = r.step();
            errors += ((d.z >> (n % 16)) & 1) != z;
            if (n < 64) bytes[n/8] |= z << (n%8);
            if (n % 16 == 15) { d.clk = 0; d.eval(); d.clk = 1; d.eval(); }
        }
        static const std::vector<uint8_t> want = {0x38, 0xEB, 0x86, 0xFF, 0x73, 0x0D, 0x7A, 0x9C};
        if (t == 0 && bytes != want) { errors++; printf("FAIL published vector\n"); }
    }
    printf("trivium: %d errors\n", errors);
    return errors != 0;
}
