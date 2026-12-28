#!/usr/bin/env python3
"""Writes a tiny but valid ISO-9660 image (PVD at sector 16) with a given volume label and random-looking payload."""
import hashlib, struct, sys

def build(label: str, total_mib: int) -> bytes:
    sector = 2048
    blocks = total_mib * 1024 * 1024 // sector
    data = bytearray(blocks * sector)
    # payload: deterministic pseudo-random so a byte-for-byte comparison is meaningful
    seed = b"muxos-test"
    pos = 17 * sector
    while pos < len(data):
        seed = hashlib.sha256(seed).digest()
        n = min(32, len(data) - pos)
        data[pos:pos + n] = seed[:n]
        pos += n
    pvd = bytearray(sector)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"LINUX".ljust(32)
    pvd[40:72] = label.encode("ascii").ljust(32)
    pvd[80:84] = struct.pack("<I", blocks)
    pvd[84:88] = struct.pack(">I", blocks)
    pvd[120:122] = struct.pack("<H", 1); pvd[122:124] = struct.pack(">H", 1)
    pvd[124:126] = struct.pack("<H", 1); pvd[126:128] = struct.pack(">H", 1)
    pvd[128:130] = struct.pack("<H", sector); pvd[130:132] = struct.pack(">H", sector)
    data[16 * sector:17 * sector] = pvd
    return bytes(data)

if __name__ == "__main__":
    out, label, mib = sys.argv[1], sys.argv[2], int(sys.argv[3])
    img = build(label, mib)
    open(out, "wb").write(img)
    open(out + ".sha256", "w").write(hashlib.sha256(img).hexdigest() + "  " + out.split("/")[-1].split("\\")[-1] + "\n")
