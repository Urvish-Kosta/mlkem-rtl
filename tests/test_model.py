"""Check the reference model itself, before trusting it to judge the RTL."""
import pathlib
import random
import sys

import pytest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "model"))
from mlkem_ntt import N, Q, ZETAS, basemul, intt, ntt, schoolbook  # noqa: E402

rng = random.Random(7)


def rnd():
    return [rng.randrange(Q) for _ in range(N)]


def test_known_zetas():  # first entries of the table in FIPS 203, Appendix A
    assert ZETAS[:8] == [1, 1729, 2580, 3289, 2642, 630, 1897, 848]


def test_round_trip():
    f = rnd()
    assert intt(ntt(f)) == f


def test_product_matches_schoolbook():
    for _ in range(5):
        a, b = rnd(), rnd()
        assert intt(basemul(ntt(a), ntt(b))) == schoolbook(a, b)


def test_against_kyber_py():
    """Third-party implementation, written by someone else."""
    pytest.importorskip("kyber_py")
    from kyber_py.polynomials.polynomials import PolynomialRing
    ring = PolynomialRing()
    a, b = rnd(), rnd()
    # kyber-py transforms its argument in place, so hand it copies.
    pa, pb = ring(list(a)).to_ntt(), ring(list(b)).to_ntt()
    assert pa.coeffs == ntt(a)
    assert (pa * pb).coeffs == basemul(ntt(a), ntt(b))
    assert (pa * pb).from_ntt().coeffs == schoolbook(a, b)
