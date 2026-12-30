#!/usr/bin/env python3
"""Fetch the SingleStepTests 65816 vectors and pack them for cpu_test.c.

    python3 -I tests/cpu_vectors.py                          first 1000 cases of every file
    python3 -I tests/cpu_vectors.py --ops 61,fc --count 10000 --out /tmp/some.bin

The download stops after --count cases, so a file costs about 0.5 MB, not 4.5.
Nothing is written inside the repo.

Packed format, little endian: "V816", number of cases (u32), then for each case
    opcode u8, emulation u8, case number u16
    registers before, registers after: pc s p a x y dbr d pbr e, as u16
    memory before, memory after: count u16, then address | value << 24 as u32
    cycles: count u16, then address | value << 24 as u32, kind u8 ('r', 'w' or 'i')
"""
import argparse
import concurrent.futures
import json
import os
import struct
import urllib.request

URL = "https://raw.githubusercontent.com/SingleStepTests/65816/main/v1/%s.json"
REGS = ("pc", "s", "p", "a", "x", "y", "dbr", "d", "pbr", "e")


def fetch(name, count, cache):
    """The first `count` cases as JSON lines (each file has one case per line)."""
    path = os.path.join(cache, name + ".jsonl")
    whole = path + ".whole"  # marks files that have no more cases than we hold
    if os.path.exists(path):
        with open(path) as f:
            lines = f.read().splitlines()
        if len(lines) >= count or os.path.exists(whole):
            return lines[:count]
    lines = []
    ended = True
    with urllib.request.urlopen(URL % name, timeout=60) as r:
        for raw in r:
            line = raw.decode().strip().lstrip("[").rstrip(",")
            if line.endswith("]]}]"):
                line = line[:-1]
            if line.startswith("{"):
                lines.append(line)
            if len(lines) == count:
                ended = False
                break
    with open(path + ".tmp", "w") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(path + ".tmp", path)
    if ended:
        open(whole, "w").close()
    return lines


def pack(name, number, case):
    def ram(state):
        cells = state["ram"]
        return struct.pack("<H%dI" % len(cells), len(cells), *(a | v << 24 for a, v in cells))

    def regs(state):
        return struct.pack("<10H", *(state[r] for r in REGS))

    op, mode = name.split(".")
    out = [struct.pack("<BBH", int(op, 16), mode == "e", number),
           regs(case["initial"]), regs(case["final"]),
           ram(case["initial"]), ram(case["final"]),
           struct.pack("<H", len(case["cycles"]))]
    for addr, value, pins in case["cycles"]:
        # No VDA and no VPA means no valid address: an internal cycle, whatever the
        # write line does (it is low in the modify cycle of RMW in emulation mode).
        if pins[0] == "-" and pins[1] == "-":
            out.append(struct.pack("<IB", 0, ord("i")))
        else:
            out.append(struct.pack("<IB", addr | value << 24, ord(pins[3])))
    return b"".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--count", type=int, default=1000)
    ap.add_argument("--ops", help="comma separated hex opcodes, default all")
    ap.add_argument("--cache", default="/home/claude/testdata/65816")
    ap.add_argument("--out", help="default: vectors.bin in the cache directory")
    args = ap.parse_args()

    ops = [int(o, 16) for o in args.ops.split(",")] if args.ops else range(256)
    names = ["%02x.%s" % (op, mode) for op in ops for mode in "ne"]
    os.makedirs(args.cache, exist_ok=True)
    out = args.out or os.path.join(args.cache, "vectors.bin")
    total = 0
    with open(out, "wb") as f, concurrent.futures.ThreadPoolExecutor(8) as pool:
        f.write(b"V816" + bytes(4))
        jobs = {n: pool.submit(fetch, n, args.count, args.cache) for n in names}
        for name in names:
            for i, line in enumerate(jobs.pop(name).result(), 1):
                f.write(pack(name, i, json.loads(line)))
                total += 1
        f.seek(4)
        f.write(struct.pack("<I", total))
    print("%d cases in %s" % (total, out))


if __name__ == "__main__":
    main()
