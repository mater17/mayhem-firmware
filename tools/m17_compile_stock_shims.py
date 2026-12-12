#!/usr/bin/env python3
"""Compile only stock compatibility translation units with the exact app CMake flags."""
import json
import pathlib
import shlex
import subprocess
import sys

root, dest = map(pathlib.Path, sys.argv[1:])
commands = json.loads((root / "build/compile_commands.json").read_text())
dest.mkdir(parents=True, exist_ok=True)
for app in ("ble_rx_plus", "wifi_analyzer", "looking_glass_plus"):
    suffix = f"/external/{app}/{app}.cpp"
    matches = [c for c in commands if c["file"].endswith(suffix)]
    if len(matches) != 1:
        raise RuntimeError(f"{app}: expected one compile command, got {len(matches)}")
    c = matches[0]
    args = c.get("arguments") or shlex.split(c["command"])
    source = root / "tools/stock_compat" / (app + ".cpp")
    target = dest / (app + ".obj")
    new = []
    i = 0
    replaced = False
    while i < len(args):
        arg = args[i]
        if arg == "-o":
            new += ["-o", str(target)]
            i += 2
            continue
        if arg == "-c":
            new += ["-c", str(source)]
            i += 2
            replaced = True
            continue
        new.append(arg)
        i += 1
    if not replaced or "-o" not in new:
        raise RuntimeError(f"Unexpected compile command for {app}: {args}")
    print("+", shlex.join(new), flush=True)
    subprocess.run(new, cwd=c["directory"], check=True)
    if not target.is_file():
        raise RuntimeError(f"No object produced: {target}")
