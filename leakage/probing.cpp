// Statistical probing test of masked_decoder, in the glitch- and
// transition-extended model.
//
// A probe on the input of a register sees every register and input port in its
// logic cone, in the current and the previous cycle. Any wire inside the cone
// sees a subset, so these probes cover every wire. Probes whose cone contains
// only one share cannot depend on the secret and are skipped. For the others,
// the joint distribution of everything seen is compared between a fixed secret
// and a random secret with a G-test. A probe leaks if -log10(p) > 5.
//
// This is a sampled test at first order. It is evidence, not a proof.
#include <algorithm>
#include <cmath>
#include <set>
#include "netsim.h"

static const int Q = 3329, BITS = 16;
struct Probe { std::string name; std::vector<int> cone; };

static double neglog10p(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b, double na, double nb) {
    double g = 0; long df = -1; double ra = 0, rb = 0;
    auto add = [&](double x, double y) {
        double t = x + y, ex = t * na / (na + nb), ey = t * nb / (na + nb);
        if (x > 0) g += 2 * x * log(x / ex);
        if (y > 0) g += 2 * y * log(y / ey);
        df++;
    };
    for (size_t i = 0; i < a.size(); i++) {         // pool rare cells
        if (a[i] + b[i] >= 20) add(a[i], b[i]); else { ra += a[i]; rb += b[i]; }
    }
    if (ra + rb >= 20) add(ra, rb);
    if (df < 1) return 0;
    // Wilson-Hilferty: (G/df)^(1/3) is close to normal
    double z = (cbrt(g / df) - (1 - 2.0 / (9 * df))) / sqrt(2.0 / (9 * df));
    if (z <= 0) return 0;
    double p = 0.5 * erfc(z / M_SQRT2);
    return p > 0 ? -log10(p) : 300;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    Netlist n(argv[1]);
    const long batches = atol(argv[2]);             // each is LANES simulations
    // Labels: 1 = share 0, 2 = share 1, 4 = randomness; fixed point over registers
    std::vector<uint8_t> lab(n.nets, 0);
    for (int x : n.port.at("w0")) lab[x] = 1;
    for (int x : n.port.at("w1")) lab[x] = 2;
    for (int x : n.port.at("rnd")) lab[x] = 4;
    for (size_t it = 0; it <= n.dffs.size(); it++) {
        for (auto &g : n.gates) lab[g.y] = lab[g.a] | (g.op != 'N' ? lab[g.b] : 0) | (g.op == 'M' ? lab[g.c] : 0);
        bool change = false;
        for (auto &d : n.dffs) if (lab[d.d] & ~lab[d.q]) { lab[d.q] |= lab[d.d]; change = true; }
        if (!change) break;
    }
    std::set<int> src;
    for (auto &d : n.dffs) src.insert(d.q);
    for (auto &p : n.port) if (std::find(n.outputs.begin(), n.outputs.end(), p.first) == n.outputs.end())
        for (int x : p.second) src.insert(x);
    std::vector<int> drv(n.nets, -1);
    for (size_t i = 0; i < n.gates.size(); i++) drv[n.gates[i].y] = i;
    auto cone = [&](int root) {
        std::set<int> c, seen; std::vector<int> st{root};
        while (!st.empty()) {
            int x = st.back(); st.pop_back();
            if (x < 2 || !seen.insert(x).second) continue;
            if (src.count(x)) { if (lab[x]) c.insert(x); continue; }      // drop public control
            const Gate &g = n.gates[drv[x]];
            st.push_back(g.a); if (g.op != 'N') st.push_back(g.b); if (g.op == 'M') st.push_back(g.c);
        }
        return std::vector<int>(c.begin(), c.end());
    };
    std::vector<Probe> probes; int skipped = 0;
    auto consider = [&](const std::string &name, int net) {
        Probe p{name, cone(net)}; int l = 0;
        for (int x : p.cone) l |= lab[x];
        if ((l & 3) == 3) probes.push_back(p); else skipped++;
    };
    for (auto &d : n.dffs) consider(d.name, d.d);
    for (auto &o : n.outputs) for (int x : n.port.at(o)) consider(o, x);
    if (probes.empty()) { puts("no probes"); return 2; }

    // Two coefficients in a row; the second decode is observed, first included as history.
    const int FIRST = 28, CYC = 29, FIXED[] = {0, 833, 1700, 3000};
    size_t widest = 0; for (auto &p : probes) widest = std::max(widest, p.cone.size());
    double worst = 0; int leaks = 0; long tests = 0; std::set<std::string> leaky;
    std::string worst_name; int worst_cycle = 0;
    for (int fx : FIXED) {
        std::vector<std::vector<uint32_t>> h[2];
        for (auto &t : h) t.assign(probes.size() * CYC, std::vector<uint32_t>(1 << BITS, 0));
        for (int grp = 0; grp < 2; grp++) {
            Rng r(1000 * fx + grp + 1);
            for (long b = 0; b < batches; b++) {
                Sim s(n);
                std::vector<V> prev;
                V w0[2][12], w1[2][12];
                memset(w0, 0, sizeof w0); memset(w1, 0, sizeof w1);
                for (int c = 0; c < 2; c++) for (int l = 0; l < LANES; l++) {
                    int x = grp ? r.modq() : fx, m = r.modq();
                    int w = (Q - x) % Q, o = (w - m + Q) % Q;             // v = 0, so v - w = x
                    for (int i = 0; i < 12; i++) {
                        w0[c][i][l / 64] |= (uint64_t)(m >> i & 1) << (l % 64);
                        w1[c][i][l / 64] |= (uint64_t)(o >> i & 1) << (l % 64);
                    }
                }
                s.set("v", 0);
                // Same schedule as poly_core: cnt 24..27 loads, 0..27 runs
                for (int t = 0; t < 4 + 28 + 29; t++) {
                    int cnt = (t + 24) % 28, c = t < 28 ? 0 : 1;
                    bool load = t < 32;
                    s.set("run", t >= 4 && t < 60); s.set("phase", cnt & 1); s.set("bit_idx", cnt >> 1);
                    s.set("ld_w0", load && cnt == 25); s.set("ld_a", load && cnt == 26); s.set("ld_w1", load && cnt == 27);
                    auto &pw0 = n.port.at("w0"), &pw1 = n.port.at("w1");
                    for (int i = 0; i < 12; i++) {
                        s.v[pw0[i]] = load && cnt == 25 ? w0[c][i] : all(0);
                        s.v[pw1[i]] = load && cnt == 27 ? w1[c][i] : all(0);
                    }
                    for (int x : n.port.at("rnd")) s.v[x] = r.vec();
                    s.settle();
                    int k = t - 4 - FIRST;
                    if (k >= 0 && k < CYC) for (size_t p = 0; p < probes.size(); p++) {
                        uint32_t id[LANES] = {0};
                        int bit = 0;
                        for (auto *when : {&s.v, &prev}) for (int x : probes[p].cone) {
                            const V &v = (*when)[x];
                            // Cones wider than BITS fold together by rotation.
                            for (int l = 0; l < LANES; l++) id[l] ^= (uint32_t)(v[l / 64] >> (l % 64) & 1) << (bit % BITS);
                            bit++;
                        }
                        auto &tab = h[grp][p * CYC + k];
                        for (int l = 0; l < LANES; l++) tab[id[l]]++;
                    }
                    prev = s.v;
                    s.edge();
                }
            }
        }
        double N = (double)batches * LANES;
        for (size_t p = 0; p < probes.size(); p++) for (int k = 0; k < CYC; k++) {
            double x = neglog10p(h[0][p * CYC + k], h[1][p * CYC + k], N, N);
            tests++;
            if (x > worst) { worst = x; worst_name = probes[p].name; worst_cycle = k; }
            if (x > 5) { leaks++; leaky.insert(probes[p].name); }
        }
    }
    printf("probing: %zu probes see both shares (widest cone %zu bits per cycle), %d single-share probes skipped\n",
           probes.size(), widest, skipped);
    printf("  %ld simulations per group, %ld tests, worst -log10(p) = %.2f (%s, cycle %d)\n",
           batches * LANES, tests, worst, worst_name.c_str(), worst_cycle);
    for (auto &x : leaky) printf("  leaks: %s\n", x.c_str());
    printf("PROBING %s leaks=%d worst=%.2f sims=%ld\n", leaks ? "FAIL" : "PASS", leaks, worst, batches * LANES);
    return leaks != 0;
}
