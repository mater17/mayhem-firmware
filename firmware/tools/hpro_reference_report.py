#!/usr/bin/env python3
"""Compare unmodified upstream reference build metadata to supplied vendor sample measurements."""
import hashlib
import pathlib
import struct
import sys

root = pathlib.Path(sys.argv[1])
vendor = {
    "calculator.ppma": (10172, "020695be7a5c4d7dd5e7ea26d5b9437bcae37683372d266118524595236a3c7b", 0x10018000, 0x10018055, 0),
    "adsbrx.ppma": (27628, "5970d285b4fd7203fbaa4057cb5230ffe441f13db48b4506fc0226b22be7587c", 0x10018000, 0x10018055, 0x40bc),
}
print("REFERENCE ONLY — DO NOT FLASH OR INSTALL")
print("Vendor: PROv2.4.0.4; version ID 0xd9f7497c; header 3")
print("Upstream base: a88ba6d9a8423cc72668344b7f8aef51d401ab19")
for name, (vsize, vhash, vload, ventry, vm4) in vendor.items():
    data = (root / name).read_bytes()
    load, entry, header, version = struct.unpack_from("<4I", data)
    m4 = struct.unpack_from("<I", data, 80)[0]
    checksum = sum(x[0] for x in struct.iter_unpack("<I", data)) & 0xffffffff
    digest = hashlib.sha256(data).hexdigest()
    print("\n" + name)
    for label, actual, expected in [
        ("size", len(data), vsize),
        ("load", hex(load), hex(vload)),
        ("entry", hex(entry), hex(ventry)),
        ("header", header, 3),
        ("version", hex(version), "0xd9f7497c"),
        ("m4 offset", hex(m4), hex(vm4)),
        ("checksum", hex(checksum), "0x0"),
        ("SHA256", digest, vhash),
    ]:
        print(f"  {label}: {actual} | vendor: {expected} | {'MATCH' if actual == expected else 'DIFFERENT'}")
fw = (root / "firmware_hpro.bin").read_bytes()
digest = hashlib.sha256(fw).hexdigest()
print("\nFirmware image")
print(f"  size: {len(fw)} | vendor: 4194304")
print(f"  SHA256: {digest}")
print("  vendor SHA256: 3d944af55e50c68c82ceca3fcf505191d4f4d6984ff884a71b4903346c986802")
print("\nMatching header fields alone do not establish ABI compatibility.")
