"""Pack trusted DER roots with a small index of case-folded subject common names."""
import base64
import hashlib
from pathlib import Path
import re
import struct
import sys


def element(data, start):
    length = data[start + 1]
    body = start + 2
    if length & 128:
        count = length & 127
        if not 1 <= count <= 4:
            raise ValueError("invalid DER length")
        length = int.from_bytes(data[body:body + count], "big")
        body += count
    end = body + length
    if end > len(data):
        raise ValueError("truncated DER")
    return body, end


def subject_common_name(der):
    tbs, _ = element(der, 0)
    field, _ = element(der, tbs)
    if der[field] == 0xa0:  # optional X.509 version
        _, field = element(der, field)
    for _ in range(4):  # serial, signature, issuer, validity
        _, field = element(der, field)
    if der[field] != 0x30:
        raise ValueError("invalid certificate subject")
    rdn, name_end = element(der, field)
    while rdn < name_end:
        attribute, rdn_end = element(der, rdn)
        while attribute < rdn_end:
            oid, attribute_end = element(der, attribute)
            oid_start, oid_end = element(der, oid)
            if der[oid_start:oid_end] == b"\x55\x04\x03":
                value, end = element(der, oid_end)
                return der[value:end].lower()
            attribute = attribute_end
        rdn = rdn_end
    return b""


def main():
    pem = Path(sys.argv[1]).read_bytes()
    blocks = re.findall(b"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S)
    roots = [base64.b64decode(block) for block in blocks]
    if not roots or len(roots) > 4096:
        raise ValueError("invalid root count")
    offset = 4 + len(roots) * 40
    with open(sys.argv[2], "wb") as out:
        out.write(struct.pack("<I", len(roots)))
        for der in roots:
            name_hash = hashlib.sha256(subject_common_name(der)).digest()
            out.write(struct.pack("<32sII", name_hash, offset, len(der)))
            offset += len(der)
        for der in roots:
            out.write(der)


if __name__ == "__main__":
    main()
