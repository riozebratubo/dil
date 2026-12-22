"""Signs DIL data layouts with Ed25519, as dil::dyn::fetch() and
build_signed() verify them. The same as the openssl commands in dil_dyn.h,
for a machine without openssl 3.

    python tools/dil-v12/sign-doc.py keygen key.pem       # prints the public key for set_trusted_key()
    python tools/dil-v12/sign-doc.py sign key.pem home.json          # writes home.json.sig (raw)
    python tools/dil-v12/sign-doc.py sign key.pem home.json --base64 # prints it for an X-Dil-Signature header
    python tools/dil-v12/sign-doc.py vectors              # C++ test vectors for dyn_dtest.cpp
"""
import base64
import hashlib
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey


def public_b64(priv):
    raw = priv.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return base64.b64encode(raw).decode()


def keygen(path):
    priv = Ed25519PrivateKey.generate()
    pem = priv.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                             serialization.NoEncryption())
    open(path, "wb").write(pem)
    print(public_b64(priv))


def load(path):
    return serialization.load_pem_private_key(open(path, "rb").read(), password=None)


def sign(key, doc, b64):
    sig = load(key).sign(open(doc, "rb").read())
    if b64:
        print(base64.b64encode(sig).decode())
    else:
        open(doc + ".sig", "wb").write(sig)


def cxx(b):
    return '"' + "".join(f"\\x{c:02x}" for c in b) + '"'


def vectors():
    # RFC 8032 7.1 tests 1-3 (the seeds), signed here and so checked against
    # an independent implementation rather than copied.
    seeds = ["9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
             "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
             "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7"]
    msgs = [b"", b"\x72", b"\xaf\x82"]
    print("const struct { const char* pk; const char* sig; const char* msg; size_t n; } kVectors[] = {")
    for s, m in zip(seeds, msgs):
        priv = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(s))
        pk = priv.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
        print(f"    {{ {cxx(pk)},\n      {cxx(priv.sign(m))},\n      {cxx(m)}, {len(m)} }},")
    print("};")
    # A longer message, so SHA-512 runs over several blocks.
    priv = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(seeds[0]))
    long_msg = bytes(range(256)) * 3
    print(f"const char* const kLongSig = {cxx(priv.sign(long_msg))};")
    for m in [b"abc", b"", bytes(range(256)) * 3]:
        print(f"// sha512({len(m)} bytes) = {hashlib.sha512(m).hexdigest()}")
    pem = priv.public_key().public_bytes(serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo)
    print("const char* const kPem = " + " ".join(f'"{l}\\n"' for l in pem.decode().strip().split("\n")) + ";")


def main():
    a = sys.argv[1:]
    if a[:1] == ["keygen"] and len(a) == 2:
        keygen(a[1])
    elif a[:1] == ["sign"] and len(a) >= 3:
        sign(a[1], a[2], "--base64" in a)
    elif a[:1] == ["vectors"]:
        vectors()
    else:
        print(__doc__)
        sys.exit(2)


if __name__ == "__main__":
    main()
