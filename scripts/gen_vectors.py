#!/usr/bin/env python3
"""Vectors for tb/tb_core.cpp: lines of 256 decimal values, seeded.

Per case: s0 s1 a | NTT(a) INTT(a) | acc0 acc1 after MAC(first), acc0 acc1 after
a second MAC | INTT(acc0) INTT(acc1) | v | message bits. `a` is public; the
secret is s0 + s1. In the first cases v is chosen so that v - w runs through
every residue, which tests the decoder on all 3329 possible inputs."""
import pathlib
import random
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "model"))
from mlkem_ntt import N, Q, basemul, decode_msg, intt, ntt  # noqa: E402

out, count = pathlib.Path(sys.argv[1]), int(sys.argv[2])
rng = random.Random(203)


def rnd():
    return [rng.randrange(Q) for _ in range(N)]


def add(a, b):
    return [(x + y) % Q for x, y in zip(a, b)]


def small():  # shaped like ML-KEM secrets and errors, eta = 2
    return [rng.choice([-2, -1, 0, 1, 2]) % Q for _ in range(N)]


special = [[0] * N, [Q - 1] * N, [int(i == 0) for i in range(N)],
           [int(i == 255) for i in range(N)], list(range(N)), small()]
SWEEP = Q // N + 1
assert count >= SWEEP, f"need at least {SWEEP} cases to cover every residue"
with out.open("w") as fh:
    fh.write(f"{count}\n")
    for c in range(count):
        a = special[c] if c < len(special) else rnd()
        s0 = [Q - 1] * N if c == 1 else [0] * N if c == 2 else rnd()
        s1 = [Q - 1] * N if c == 1 else rnd()
        ah = ntt(a)
        x0, x1 = basemul(s0, ah), basemul(s1, ah)
        y0, y1 = add(x0, x0), add(x1, x1)
        w0, w1 = intt(y0), intt(y1)
        w = add(w0, w1)
        if c < SWEEP:
            diff = [(c * N + i) % Q for i in range(N)]
        else:
            diff = rnd()
        v = add(w, diff)
        for p in (s0, s1, a, ah, intt(a), x0, x1, y0, y1, w0, w1, v, decode_msg(diff)):
            fh.write(" ".join(map(str, p)) + "\n")
