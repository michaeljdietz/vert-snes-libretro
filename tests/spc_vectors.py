#!/usr/bin/env python3
"""Fetches the SingleStepTests SPC700 vectors and packs them for spc_test.

usage: spc_vectors.py DIR    (DIR should be outside the repository)

Packed line: opcode, 7 initial values, 7 final values (pc a x y sp psw count), the RAM
pairs of both, then the bus steps as kind, address, value (-1 = not given)."""
import json, os, sys, urllib.request

URL = "https://raw.githubusercontent.com/SingleStepTests/spc700/main/v1/%02x.json"
KIND = {"read": 0, "write": 1, "wait": 2}
REGS = ("pc", "a", "x", "y", "sp", "psw")


def num(v):
    return -1 if v is None else v


def main(where):
    os.makedirs(where, exist_ok=True)
    with open(os.path.join(where, "vectors.txt"), "w") as out:
        for op in range(256):
            path = os.path.join(where, "%02x.json" % op)
            if not os.path.exists(path):
                with urllib.request.urlopen(URL % op, timeout=60) as r, open(path, "wb") as f:
                    f.write(r.read())
            with open(path) as f:
                cases = json.load(f)
            for c in cases:
                row = [op]
                for s in (c["initial"], c["final"]):
                    row += [s[r] for r in REGS] + [len(s["ram"])]
                for s in (c["initial"], c["final"]):
                    row += [v for pair in s["ram"] for v in pair]
                row.append(len(c["cycles"]))
                for addr, value, kind in c["cycles"]:
                    row += [KIND[kind], num(addr), num(value)]
                out.write(" ".join(map(str, row)) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
