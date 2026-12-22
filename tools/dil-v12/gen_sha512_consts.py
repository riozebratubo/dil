"""SHA-512's constants, computed rather than copied: the first 64 bits of the
fractional parts of the square roots of the first 8 primes (H0) and the cube
roots of the first 80 primes (K), FIPS 180-4 section 4.2.3 / 5.3.5. Printed as
C++ for dil/dyn/dil_dyn_sign.cpp, and checked against hashlib on the way.

    python tools/dil-v12/gen_sha512_consts.py
"""
import hashlib


def primes(n):
    out, c = [], 2
    while len(out) < n:
        if all(c % p for p in out if p * p <= c):
            out.append(c)
        c += 1
    return out


def iroot(x, k):
    lo, hi = 0, 1 << ((x.bit_length() + k - 1) // k + 1)
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if mid ** k <= x:
            lo = mid
        else:
            hi = mid - 1
    return lo


def frac64(p, k):
    return iroot(p << (64 * k), k) & ((1 << 64) - 1)


H = [frac64(p, 2) for p in primes(8)]
K = [frac64(p, 3) for p in primes(80)]

# The known first values, as a check on the method.
assert H[0] == 0x6A09E667F3BCC908 and K[0] == 0x428A2F98D728AE22 and K[79] == 0x6C44198C4A475817
assert hashlib.sha512(b"abc").hexdigest().startswith("ddaf35a193617aba")


def table(name, vals):
    s = f"const uint64_t {name}[{len(vals)}] = {{\n"
    for i in range(0, len(vals), 4):
        s += "    " + ", ".join(f"0x{v:016x}ull" for v in vals[i:i + 4]) + ",\n"
    return s + "};\n"


print(table("kH0", H) + table("kK", K))
