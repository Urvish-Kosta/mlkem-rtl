"""Reference model of the ML-KEM polynomial arithmetic (FIPS 203, section 4.3).

Written for readability, not speed. The RTL is compared against this model, and
the model is itself checked two independent ways in tests/test_model.py.
"""

Q = 3329
N = 256
ZETA = 17  # primitive 256th root of unity mod Q


def bitrev7(i: int) -> int:
    return int(f"{i:07b}"[::-1], 2)


ZETAS = [pow(ZETA, bitrev7(i), Q) for i in range(128)]


def ntt(f):
    """FIPS 203 Algorithm 9."""
    f = list(f)
    i, length = 1, 128
    while length >= 2:
        for start in range(0, N, 2 * length):
            z = ZETAS[i]
            i += 1
            for j in range(start, start + length):
                t = z * f[j + length] % Q
                f[j + length] = (f[j] - t) % Q
                f[j] = (f[j] + t) % Q
        length //= 2
    return f


def intt(f):
    """FIPS 203 Algorithm 10, including the final scaling by 128^-1."""
    f = list(f)
    i, length = 127, 2
    while length <= 128:
        for start in range(0, N, 2 * length):
            z = ZETAS[i]
            i -= 1
            for j in range(start, start + length):
                t = f[j]
                f[j] = (t + f[j + length]) % Q
                f[j + length] = z * (f[j + length] - t) % Q
        length *= 2
    return [x * pow(128, -1, Q) % Q for x in f]


def basemul(a, b):
    """FIPS 203 Algorithms 11 and 12: 128 products modulo (X^2 - gamma)."""
    c = [0] * N
    for i in range(128):
        gamma = pow(ZETA, 2 * bitrev7(i) + 1, Q)
        a0, a1, b0, b1 = a[2 * i], a[2 * i + 1], b[2 * i], b[2 * i + 1]
        c[2 * i] = (a0 * b0 + a1 * b1 * gamma) % Q
        c[2 * i + 1] = (a0 * b1 + a1 * b0) % Q
    return c


def schoolbook(a, b):
    """Direct product in Z_q[X]/(X^256 + 1). Shares nothing with the NTT."""
    c = [0] * N
    for i in range(N):
        for j in range(N):
            k = i + j
            if k < N:
                c[k] += a[i] * b[j]
            else:
                c[k - N] -= a[i] * b[j]
    return [x % Q for x in c]


def decode_msg(w):
    """ByteEncode_1(Compress_1(w)) as a list of 256 bits."""
    return [((4 * x + Q) // (2 * Q)) % 2 for x in w]
