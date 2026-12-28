// Bit-sliced simulator for the netlists written by scripts/netlist.py.
// Each net holds LANES independent simulations, one per bit.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

typedef uint64_t V __attribute__((vector_size(32)));
static const int LANES = 256;
static inline V all(bool b) { uint64_t x = b ? ~0ull : 0; return V{x, x, x, x}; }
static inline bool lane0(const V &v) { return v[0] & 1; }

struct Gate { char op; int a, b, c, y; };           // op: A O X N M
struct Dff { int d, q, reset; std::string name; };
struct Bank { int re, we, ra[7], rd[12], wa[7], wd[12], wipe; };
struct BoxPort { std::string name; bool input; std::vector<int> nets; };

struct Netlist {
    int nets = 0;
    std::vector<Gate> gates;
    std::vector<Dff> dffs;
    std::vector<Bank> banks;
    std::vector<BoxPort> boxes;
    std::map<std::string, std::vector<int>> port;
    std::vector<std::string> outputs;

    explicit Netlist(const std::string &path) {
        std::ifstream f(path);
        if (!f) { fprintf(stderr, "cannot open %s\n", path.c_str()); exit(2); }
        std::string line, kind;
        while (std::getline(f, line)) {
            std::istringstream s(line);
            s >> kind;
            if (kind == "nets") s >> nets;
            else if (kind == "gate") {
                std::string t; Gate g; s >> t >> g.a >> g.b >> g.c >> g.y; g.op = t[0];
                gates.push_back(g);
            } else if (kind == "dff") {
                Dff d; s >> d.d >> d.q >> d.reset >> d.name; dffs.push_back(d);
            } else if (kind == "bank") {
                Bank b; s >> b.re >> b.we;
                for (int &x : b.ra) s >> x;
                for (int &x : b.rd) s >> x;
                for (int &x : b.wa) s >> x;
                for (int &x : b.wd) s >> x;
                s >> b.wipe; banks.push_back(b);
            } else {
                std::string name, dir; s >> name;
                if (kind == "box") s >> dir;
                std::vector<int> v; int n;
                while (s >> n) v.push_back(n);
                if (kind == "box") boxes.push_back({name, dir == "input", v});
                else { port[name] = v; if (kind == "out") outputs.push_back(name); }
            }
        }
        if (!nets || gates.empty()) { fprintf(stderr, "empty netlist %s\n", path.c_str()); exit(2); }
    }
};

struct Sim {
    const Netlist &n;
    std::vector<V> v;                               // settled value of every net
    std::vector<V> mem;                             // banks x 128 x 12
    explicit Sim(const Netlist &nl) : n(nl), v(nl.nets, all(0)), mem(nl.banks.size() * 1536, all(0)) {
        v[1] = all(1);
        for (auto &d : n.dffs) v[d.q] = all(d.reset);
    }
    // Inputs driven identically in all lanes
    void set(const char *p, uint64_t x) {
        auto &b = n.port.at(p);
        for (size_t i = 0; i < b.size(); i++) v[b[i]] = all(x >> i & 1);
    }
    uint64_t get(const char *p) const {              // lane 0
        auto &b = n.port.at(p); uint64_t x = 0;
        for (size_t i = 0; i < b.size(); i++) x |= (uint64_t)lane0(v[b[i]]) << i;
        return x;
    }
    void settle() {
        V *w = v.data();
        for (const Gate &g : n.gates) switch (g.op) {
            case 'A': w[g.y] = w[g.a] & w[g.b]; break;
            case 'O': w[g.y] = w[g.a] | w[g.b]; break;
            case 'X': w[g.y] = w[g.a] ^ w[g.b]; break;
            case 'N': w[g.y] = ~w[g.a]; break;
            default:  w[g.y] = (w[g.a] & ~w[g.c]) | (w[g.b] & w[g.c]);
        }
    }
    // Memory control and addresses are public and equal in all lanes.
    int addr(const int *a) const { int x = 0; for (int i = 0; i < 7; i++) x |= lane0(v[a[i]]) << i; return x; }
    void edge() {
        static thread_local std::vector<V> nd, nb;
        nd.resize(n.dffs.size()); nb.resize(n.banks.size() * 12);
        for (size_t i = 0; i < n.dffs.size(); i++) nd[i] = v[n.dffs[i].d];
        for (size_t i = 0; i < n.banks.size(); i++) {
            const Bank &b = n.banks[i];
            V *row = &mem[(i * 128 + addr(b.ra)) * 12];
            bool clear = b.wipe && !lane0(v[b.re]);
            for (int j = 0; j < 12; j++) nb[i * 12 + j] = clear ? all(0) : row[j];
            if (lane0(v[b.we])) {
                V *w = &mem[(i * 128 + addr(b.wa)) * 12];
                for (int j = 0; j < 12; j++) w[j] = v[b.wd[j]];
            }
        }
        for (size_t i = 0; i < n.dffs.size(); i++) v[n.dffs[i].q] = nd[i];
        for (size_t i = 0; i < n.banks.size(); i++)
            for (int j = 0; j < 12; j++) v[n.banks[i].rd[j]] = nb[i * 12 + j];
    }
};

struct Rng {                                        // xoshiro256**, simulation only
    uint64_t s[4];
    explicit Rng(uint64_t seed) { for (auto &x : s) { seed += 0x9e3779b97f4a7c15ull; uint64_t z = seed;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull; z = (z ^ z >> 27) * 0x94d049bb133111ebull; x = z ^ z >> 31; } }
    uint64_t next() {
        uint64_t r = s[1] * 5; r = (r << 7 | r >> 57) * 9;
        uint64_t t = s[1] << 17; s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t;
        s[3] = s[3] << 45 | s[3] >> 19; return r;
    }
    V vec() { return V{next(), next(), next(), next()}; }
    int modq() { return (int)((unsigned __int128)next() * 3329 >> 64); }
};
