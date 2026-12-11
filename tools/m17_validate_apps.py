#!/usr/bin/env python3
import hashlib
import pathlib
import struct
import sys

root = pathlib.Path(sys.argv[1])
version = sys.argv[2]
expected = int(hashlib.md5((version + "\n").encode()).hexdigest()[:8], 16)
apps = {"ble_rx_plus": b"PBTR", "wifi_analyzer": b"PSPE", "looking_glass_plus": b"PSPE"}
for name, tag in apps.items():
    data = (root / (name + ".ppma")).read_bytes()
    assert len(data) % 4 == 0
    load, entry, hdr, ident = struct.unpack_from("<IIII", data)
    offset = struct.unpack_from("<I", data, 80)[0]
    assert hdr == 3 and ident == expected, (name, hdr, hex(ident), hex(expected))
    assert data[76:80] == tag and 84 <= offset < len(data)-4, (name, offset, data[76:80])
    assert sum(x[0] for x in struct.iter_unpack("<I", data)) & 0xffffffff == 0, name
    assert 0x10080000 <= load < 0x10090000 and load <= (entry & ~1) < load+offset
    assert len(data) <= 65536, (name, len(data))
    print(f"{name}: {len(data)} bytes; load={load:#010x}; M4={tag.decode()}; M4 offset={offset}; version={ident:#010x}; checksum OK")
