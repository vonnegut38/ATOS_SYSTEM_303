#!/usr/bin/env python3
"""Trust anchors (root certificates) for WebATOS HTTPS (31.12.2026, stage D).

    python3 tools/mk_web_cacerts.py [bundle.pem] [CACERTS.BIN]

Reads a PEM bundle (default: macOS /etc/ssl/cert.pem, Linux
/etc/ssl/certs/ca-certificates.crt) and writes the binary file WEB.APP loads
from \\SYSTEM\\WEB\\CACERTS.BIN - only what BearSSL's x509_minimal needs per
root: the subject name (DER) and the public key.  Plain Python, no packages:
a small DER reader.

Format (big endian):  "WTA1", u16 count, then per anchor:
  u8 key (1 RSA, 2 EC), u8 flags (1 = CA), u16 dn_len, dn,
  RSA: u16 n_len, n, u16 e_len, e     EC: u8 curve (BearSSL id), u16 q_len, q
"""
import base64, os, re, struct, sys

def der(b, i):
    """(tag, content start, content end, next) of the element at i"""
    tag = b[i]; i += 1
    ln = b[i]; i += 1
    if ln & 0x80:
        n = ln & 0x7f
        ln = int.from_bytes(b[i:i + n], "big"); i += n
    return tag, i, i + ln, i + ln

def children(b, s, e):
    out = []
    while s < e:
        t, cs, ce, s2 = der(b, s)
        out.append((t, cs, ce, s, s2))
        s = s2
    return out

OID_RSA = bytes.fromhex("2a864886f70d010101")
OID_EC = bytes.fromhex("2a8648ce3d0201")
CURVES = {bytes.fromhex("2a8648ce3d030107"): 23, bytes.fromhex("2b81040022"): 24, bytes.fromhex("2b81040023"): 25}

def anchor(cert):
    _, cs, ce, _ = der(cert, 0)
    tbs = children(cert, cs, ce)[0]
    f = children(cert, tbs[1], tbs[2])
    if f[0][0] == 0xa0: f = f[1:]                 # version
    subject, spki = f[4], f[5]
    dn = cert[subject[3]:subject[4]]
    alg, key = children(cert, spki[1], spki[2])
    algc = children(cert, alg[1], alg[2])
    oid = cert[algc[0][1]:algc[0][2]]
    bits = cert[key[1] + 1:key[2]]                 # BIT STRING without the unused-bits byte
    if oid == OID_RSA:
        _, s, e, _ = der(bits, 0)
        n, ex = children(bits, s, e)[:2]
        nb = bits[n[1]:n[2]].lstrip(b"\0"); eb = bits[ex[1]:ex[2]].lstrip(b"\0")
        return struct.pack(">BBH", 1, 1, len(dn)) + dn + struct.pack(">H", len(nb)) + nb + struct.pack(">H", len(eb)) + eb
    if oid == OID_EC and len(algc) > 1:
        curve = CURVES.get(cert[algc[1][1]:algc[1][2]])
        if not curve: return None
        return struct.pack(">BBH", 2, 1, len(dn)) + dn + struct.pack(">BH", curve, len(bits)) + bits
    return None

def main():
    src = sys.argv[1] if len(sys.argv) > 1 else next((p for p in ("/etc/ssl/cert.pem", "/etc/ssl/certs/ca-certificates.crt") if os.path.exists(p)), None)
    out = sys.argv[2] if len(sys.argv) > 2 else "CACERTS.BIN"
    pem = open(src).read()
    blobs, seen = [], set()
    for m in re.finditer(r"-----BEGIN CERTIFICATE-----(.+?)-----END CERTIFICATE-----", pem, re.S):
        try:
            a = anchor(base64.b64decode("".join(m.group(1).split())))
        except Exception:
            a = None
        if a and a not in seen:
            seen.add(a); blobs.append(a)
    data = b"WTA1" + struct.pack(">H", len(blobs)) + b"".join(blobs)
    open(out, "wb").write(data)
    print("%d root certificates, %d bytes -> %s" % (len(blobs), len(data), out))

if __name__ == "__main__":
    main()
