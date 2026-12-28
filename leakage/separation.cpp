// Share-separation check for the linear part of poly_core.
//
// Control in this design never depends on data, so one run covers every key.
// Each stored bit carries a label: which shares its value may depend on. For
// every net in every cycle the check collects the labels of ALL registers that
// feed it, in the current and the previous cycle. That covers glitches and
// register transitions in any gate-level arrangement of the same logic. The net
// fails if both shares appear together.
//
// The masked decoder is a black box here (its inputs are checked); it mixes the
// shares on purpose and is analysed separately by probing.cpp.
#include <map>
#include "netsim.h"

int main(int argc, char **argv) {
    Netlist n(argc > 1 ? argv[1] : "");
    if (argc != 2 || n.boxes.empty() || n.banks.empty()) return 2;
    Sim s(n);
    typedef uint8_t L;                              // bit 0: share 0, bit 1: share 1
    std::vector<L> st(n.nets, 0), prev(n.nets, 0), gl(n.nets, 0), mem(n.banks.size() * 1536, 0);
    std::vector<L> host(n.nets, 0);
    std::map<std::string, long> where;              // operation -> failing (net, cycle) pairs
    std::vector<std::string> example;
    std::string phase = "load";
    long cycles = 0, bad = 0, seen[4] = {0, 0, 0, 0};
    L bus = 0;

    auto fail = [&](const std::string &what) {
        bad++; where[phase]++;
        if (example.size() < 6 && (example.empty() || example.back() != what)) example.push_back(what);
    };
    auto tick = [&]() {
        s.settle();
        for (int x : n.port.at("host_wdata")) st[x] = bus;
        // gl: labels of the whole input cone; st: labels of the settled value
        auto src = [&](int x) { gl[x] = st[x] | prev[x]; };
        for (auto &d : n.dffs) src(d.q);
        for (auto &b : n.banks) for (int x : b.rd) src(x);
        for (int x : n.port.at("host_wdata")) src(x);
        for (auto &b : n.boxes) if (!b.input) for (int x : b.nets) src(x);
        for (const Gate &g : n.gates) {
            L a = st[g.a], b = st[g.b], c = st[g.c];
            bool va = lane0(s.v[g.a]), vb = lane0(s.v[g.b]), vc = lane0(s.v[g.c]);
            switch (g.op) {
                case 'A': st[g.y] = (!a && !va) || (!b && !vb) ? 0 : a | b; break;
                case 'O': st[g.y] = (!a && va) || (!b && vb) ? 0 : a | b; break;
                case 'X': st[g.y] = a | b; break;
                case 'N': st[g.y] = a; break;
                default:  st[g.y] = c ? a | b | c : vc ? b : a;
            }
            gl[g.y] = gl[g.a] | (g.op != 'N' ? gl[g.b] : 0) | (g.op == 'M' ? gl[g.c] : 0);
            seen[gl[g.y]]++;
            if (gl[g.y] == 3) fail("logic net");
        }
        for (auto &d : n.dffs) if (gl[d.d] == 3) fail("input of " + d.name);
        for (auto &b : n.boxes) if (b.input) {
            L sum = 0; for (int x : b.nets) sum |= gl[x];
            bool w0 = b.name.size() > 3 && b.name.substr(b.name.size() - 3) == ".w0";
            bool w1 = b.name.size() > 3 && b.name.substr(b.name.size() - 3) == ".w1";
            if (sum & ~(w0 ? 1 : w1 ? 2 : 0)) fail("decoder port " + b.name);
        }
        // Clock edge for the labels
        std::vector<L> nd(n.dffs.size()), nb(n.banks.size() * 12);
        for (size_t i = 0; i < n.dffs.size(); i++) nd[i] = st[n.dffs[i].d];
        for (size_t i = 0; i < n.banks.size(); i++) {
            const Bank &b = n.banks[i];
            bool clear = b.wipe && !lane0(s.v[b.re]);
            for (int j = 0; j < 12; j++) nb[i*12+j] = clear ? 0 : mem[(i*128 + s.addr(b.ra))*12 + j];
            if (lane0(s.v[b.we])) for (int j = 0; j < 12; j++) {
                L &m = mem[(i*128 + s.addr(b.wa))*12 + j];
                if ((m | st[b.wd[j]]) == 3) fail("memory overwrite");
                m = st[b.wd[j]];
            }
        }
        prev = st;
        s.edge();
        for (size_t i = 0; i < n.dffs.size(); i++) st[n.dffs[i].q] = nd[i];
        for (size_t i = 0; i < n.banks.size(); i++) for (int j = 0; j < 12; j++) st[n.banks[i].rd[j]] = nb[i*12+j];
        for (auto &b : n.boxes) if (!b.input)       // message shares, labelled by domain
            for (int x : b.nets) st[x] = b.name.substr(b.name.size() - 3) == ".m1" ? 2 : 1;
        cycles++;
    };
    Rng r(1);
    auto load = [&](int slot, L label) {
        bus = label; s.set("host_we", 1); s.set("host_slot", slot);
        for (int i = 0; i < 128; i++) {
            s.set("host_pair", i); s.set("host_wdata", r.modq() | r.modq() << 12); tick();
        }
        s.set("host_we", 0); s.set("host_wdata", 0); bus = 0;
        tick();                                     // host rule: one idle cycle between shares
    };
    auto run = [&](const char *name, int op, int slot, int share, int first) {
        phase = name;
        s.set("op", op); s.set("slot", slot); s.set("share", share); s.set("first", first);
        s.set("start", 1); tick(); s.set("start", 0);
        int guard = 0;
        while (s.settle(), !s.get("done")) { tick(); if (++guard > 9999) { puts("timeout"); exit(2); } }
    };
    s.set("rst_n", 1);
    tick();
    load(0, 1); load(1, 2); load(2, 0);
    // Operations start in the cycle done is high: the tightest legal schedule.
    run("NTT U", 0, 2, 0, 0);
    run("MAC share 0", 2, 0, 0, 1); run("MAC share 1", 2, 0, 1, 1);
    run("MAC share 0", 2, 0, 0, 0); run("MAC share 1", 2, 0, 1, 0);
    run("INTT W0", 1, 3, 0, 0);     run("INTT W1", 1, 4, 0, 0);
    run("NTT S0", 0, 0, 0, 0);      run("NTT S1", 0, 1, 0, 0);
    phase = "load"; load(2, 0);
    run("DECODE", 3, 0, 0, 0);
    phase = "message read";
    for (int sh = 0; sh < 2; sh++) {
        s.set("msg_re", 1);
        for (int w = 0; w < 8; w++) { s.set("msg_share", sh); s.set("msg_word", w); tick(); }
        s.set("msg_re", 0); tick();
    }
    tick();

    if (!seen[1] || !seen[2]) { puts("labels did not propagate"); return 2; }
    printf("separation: %ld cycles, %zu gates, %zu registers; nets with share 0 %ld, share 1 %ld, both %ld\n",
           cycles, n.gates.size(), n.dffs.size(), seen[1], seen[2], seen[3]);
    for (auto &w : where) printf("  %-13s %ld violations\n", w.first.c_str(), w.second);
    for (auto &e : example) printf("  e.g. %s\n", e.c_str());
    printf("SEPARATION %s violations=%ld\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
