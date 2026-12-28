// Fixed-versus-random t-test (TVLA) on simulated power for the whole core.
//
// Power model: the number of nets and memory cells that change value in each
// cycle of the synthesised netlist, with no added noise. The secret key is either
// one fixed polynomial or random; the ciphertext is the same in both groups.
// Glitches inside a cycle are not modelled here: separation.cpp and probing.cpp
// cover those.
//
// usage: tvla NETLIST VECTORS BATCHES MODE     (256 traces per batch)
//   MODE full    random shares, fresh randomness
//        norng   random shares, decoder randomness stuck at zero
//        plain   share 1 is zero, so share 0 is the key itself
#include <array>
#include <cmath>
#include <thread>
#include "netsim.h"

typedef std::array<int, 256> Poly;
static const int Q = 3329;

struct Counter {                                    // counts set bits per lane, carry-save
    V pend[16][2]; int cnt[16];
    void clear() { memset(cnt, 0, sizeof cnt); }
    void push(V x, int lv = 0) {
        while (cnt[lv] == 2) {
            V a = pend[lv][0], b = pend[lv][1], u = a ^ b;
            pend[lv][0] = u ^ x; cnt[lv] = 1;
            x = (a & b) | (u & x); lv++;
        }
        pend[lv][cnt[lv]++] = x;
    }
    void read(uint32_t *out) const {
        memset(out, 0, LANES * sizeof *out);
        for (int lv = 0; lv < 16; lv++) for (int i = 0; i < cnt[lv]; i++)
            for (int l = 0; l < LANES; l++) out[l] += (uint32_t)(pend[lv][i][l / 64] >> (l % 64) & 1) << lv;
    }
};
struct Stats {
    std::vector<double> sum[2], sq[2]; double n[2] = {0, 0}; long wrong = 0, messages = 0;
};

static void batch(const Netlist &n, const Poly *vec, const std::string &mode, uint64_t seed, Stats &st) {
    const Poly &s0 = vec[0], &s1 = vec[1], &u = vec[3], &vv = vec[11], &msg = vec[12];
    Rng r(seed);
    Sim s(n);
    std::vector<V> prev(n.nets, all(0)), mem_prev;
    Counter ctr; uint32_t hd[LANES];
    V fixed = r.vec();                              // lanes with bit set use the fixed key
    bool measure = false; size_t cyc = 0;
    static thread_local std::vector<int> a[2];
    a[0].resize(256 * LANES); a[1].resize(256 * LANES);
    for (int i = 0; i < 256; i++) for (int l = 0; l < LANES; l++) {
        bool fx = fixed[l / 64] >> (l % 64) & 1;
        int key = fx ? (s0[i] + s1[i]) % Q : r.modq(), m = mode == "plain" ? 0 : r.modq();
        a[1][i * LANES + l] = m; a[0][i * LANES + l] = (key - m + Q) % Q;
    }
    auto tick = [&]() {
        for (int x : n.port.at("rnd")) s.v[x] = mode == "norng" ? all(0) : r.vec();
        s.settle();
        if (measure) {
            ctr.clear();
            for (int x = 2; x < n.nets; x++) ctr.push(s.v[x] ^ prev[x]);
            for (size_t i = 0; i < n.banks.size(); i++) if (lane0(s.v[n.banks[i].we]))
                for (int j = 0; j < 12; j++)
                    ctr.push(s.mem[(i * 128 + s.addr(n.banks[i].wa)) * 12 + j] ^ s.v[n.banks[i].wd[j]]);
            ctr.read(hd);
            if (st.sum[0].size() <= cyc) for (int g = 0; g < 2; g++) { st.sum[g].resize(cyc + 1); st.sq[g].resize(cyc + 1); }
            for (int l = 0; l < LANES; l++) {
                int g = fixed[l / 64] >> (l % 64) & 1;
                double x = hd[l]; st.sum[g][cyc] += x; st.sq[g][cyc] += x * x;
            }
            cyc++;
        }
        prev = s.v;
        s.edge();
    };
    auto load = [&](int slot, const Poly *pub, const std::vector<int> *sec) {
        auto &wd = n.port.at("host_wdata");
        s.set("host_we", 1); s.set("host_slot", slot);
        for (int i = 0; i < 128; i++) {
            s.set("host_pair", i);
            if (pub) s.set("host_wdata", (*pub)[2*i] | (*pub)[2*i+1] << 12);
            else for (int b = 0; b < 24; b++) {
                V x = all(0);
                for (int l = 0; l < LANES; l++)
                    x[l / 64] |= (uint64_t)((*sec)[(2*i + b / 12) * LANES + l] >> (b % 12) & 1) << (l % 64);
                s.v[wd[b]] = x;
            }
            tick();
        }
        s.set("host_we", 0); s.set("host_wdata", 0); tick();
    };
    auto run = [&](int op, int slot, int share, int first) {
        s.set("op", op); s.set("slot", slot); s.set("share", share); s.set("first", first);
        s.set("start", 1); tick(); s.set("start", 0);
        for (int g = 0; s.settle(), !s.get("done"); g++) { tick(); if (g > 9999) { puts("timeout"); exit(2); } }
    };
    s.set("rst_n", 1); tick();
    load(0, nullptr, &a[0]); load(1, nullptr, &a[1]); load(2, &u, nullptr);
    measure = true;
    run(2, 0, 0, 1); run(2, 0, 1, 1); run(2, 0, 0, 0); run(2, 0, 1, 0);
    run(1, 3, 0, 0); run(1, 4, 0, 0);
    load(2, &vv, nullptr);
    run(3, 0, 0, 0);
    measure = false;
    // Gate-level functional check: every fixed-key lane must decode the message.
    for (int w = 0; w < 8; w++) {
        std::vector<V> got(32);
        for (int sh = 0; sh < 2; sh++) {
            s.set("msg_re", 1); s.set("msg_share", sh); s.set("msg_word", w); tick(); s.set("msg_re", 0); s.settle();
            for (int b = 0; b < 32; b++) got[b] ^= s.v[n.port.at("msg_rdata")[b]];
            tick();
        }
        for (int b = 0; b < 32; b++) {
            V e = (got[b] ^ all(msg[32 * w + b])) & fixed;
            for (int q = 0; q < 4; q++) st.wrong += __builtin_popcountll(e[q]);
        }
    }
    for (int q = 0; q < 4; q++) { int c = __builtin_popcountll(fixed[q]); st.n[1] += c; st.n[0] += 64 - c; }
}

int main(int argc, char **argv) {
    if (argc != 5) return 2;
    Netlist n(argv[1]);
    std::ifstream f(argv[2]);
    int batches = atoi(argv[3]), cases; std::string mode = argv[4];
    f >> cases;
    std::vector<Poly> v(cases * 13);
    for (auto &p : v) for (int &x : p) f >> x;
    if (!f || cases < 20) { puts("bad vectors"); return 2; }
    const Poly *vec = &v[13 * (cases - 1)];         // a case with random operands
    const int T = std::max(1u, std::thread::hardware_concurrency());
    std::vector<Stats> part(T);
    std::vector<std::thread> th;
    for (int t = 0; t < T; t++) th.emplace_back([&, t]() {
        for (int b = t; b < batches; b += T) batch(n, vec, mode, 7919ull * (b + 1), part[t]);
    });
    for (auto &t : th) t.join();
    Stats &s = part[0];
    for (int t = 1; t < T; t++) if (!part[t].sum[0].empty()) {
        for (int g = 0; g < 2; g++) {
            s.n[g] += part[t].n[g];
            for (size_t i = 0; i < s.sum[g].size(); i++) { s.sum[g][i] += part[t].sum[g][i]; s.sq[g][i] += part[t].sq[g][i]; }
        }
        s.wrong += part[t].wrong;
    }
    size_t C = s.sum[0].size(), arg = 0, over = 0;
    // Two-sided threshold for a 1% chance of any false alarm over all C cycles.
    double lo = 0, hi = 20;
    for (int i = 0; i < 60; i++) { double m = (lo + hi) / 2; (erfc(m / M_SQRT2) * C > 0.01 ? lo : hi) = m; }
    double limit = hi, worst = 0;
    for (size_t i = 0; i < C; i++) {
        double m[2], var[2];
        for (int g = 0; g < 2; g++) { m[g] = s.sum[g][i] / s.n[g]; var[g] = std::max(0.0, s.sq[g][i] / s.n[g] - m[g] * m[g]); }
        double d = var[0] / s.n[0] + var[1] / s.n[1];
        double t = d > 0 ? fabs(m[1] - m[0]) / sqrt(d) : (m[0] == m[1] ? 0 : 1e9);
        if (t > worst) { worst = t; arg = i; }
        over += t > limit;
    }
    if (s.wrong) printf("  gate-level message errors: %ld\n", s.wrong);
    bool bad = worst > limit;
    printf("TVLA %s mode=%s traces=%.0f cycles=%zu max_t=%.2f limit=%.2f over=%zu at=%zu\n", bad ? "FAIL" : "PASS",
           mode.c_str(), s.n[0] + s.n[1], C, worst, limit, over, arg);
    return s.wrong ? 2 : bad;
}
