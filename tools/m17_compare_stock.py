#!/usr/bin/env python3
"""Strict stock-release gate: never expose stock PPMA if firmware differs."""
import hashlib
import pathlib
import shutil
import sys

official, candidate, appdir, output = map(pathlib.Path, sys.argv[1:])
a, b = official.read_bytes(), candidate.read_bytes()
print("Official HPro SHA256:", hashlib.sha256(a).hexdigest())
print("Candidate HPro SHA256:", hashlib.sha256(b).hexdigest())
print("Sizes:", len(a), len(b))
if a == b:
    print("Exact firmware match; stock apps can be considered for device testing.")
    (output / "APPS").mkdir(exist_ok=True)
    for name in ("ble_rx_plus", "wifi_analyzer", "looking_glass_plus"):
        shutil.copy2(appdir / (name + ".ppma"), output / "APPS")
else:
    changed = sum(x != y for x,y in zip(a,b)) + abs(len(a)-len(b))
    first = next((i for i,(x,y) in enumerate(zip(a,b)) if x != y), min(len(a),len(b)))
    print(f"NOT VERIFIED: {changed} different bytes; first difference 0x{first:x}.")
    print("No stock-version apps released. Build timestamps may differ, but ABI is not proven.")
    print("Use only the separately identified matched firmware/app package after reviewing risks.")
