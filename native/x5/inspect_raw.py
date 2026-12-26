from pathlib import Path
from collections import defaultdict
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

# symbols by name / addr
by_addr = defaultdict(list)
sym_addr = {}
for tree in ("main", "rockx5"):
    for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
        line = line.split("//")[0].strip()
        m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            name, addr = m.group(1), int(m.group(2), 16)
            sym_addr[name] = addr
            by_addr[addr].append(name)

# raw numeric words in non-text data files
raw = defaultdict(list)
for tree, files in (("main", sorted((REF / "asm/us/main/data").glob("*.s"))),
                    ("rockx5", sorted((REF / "asm/us/rockx5/data").rglob("*.s")))):
    for p in files:
        txt = p.read_text(errors="replace")
        if re.search(r"^\.section\s+\.text", txt, re.M):
            continue
        lab = None
        for line in txt.splitlines():
            sm = re.match(r"\s*dlabel\s+(\S+)", line)
            if sm:
                lab = sm.group(1)
            m = re.match(r"\s*/\*\s*([0-9A-Fa-f]+)\s+(?:[0-9A-Fa-f]+\s+)?[0-9A-Fa-f ]*\*/\s*\.word\s+(0x[0-9A-Fa-f]+)\s*$", line)
            if m:
                off = int(m.group(1), 16)
                val = int(m.group(2), 16)
                if 0x80000000 <= val <= 0x807FFFFF or 0x1F800000 <= val <= 0x1F800FFF:
                    raw[(tree, val)].append((str(p.relative_to(REF)), hex(off), lab))

for (tree, val), locs in sorted(raw.items(), key=lambda kv: (kv[0][0], -len(kv[1]), kv[0][1])):
    names = by_addr.get(val, [])
    print(f"=== {tree} {val:#010x} count={len(locs)} candidates={names}")
    for rel, off, lab in locs[:12]:
        print(f"    {rel} off={off} label={lab}")
    if len(locs) > 12:
        print(f"    ... {len(locs)-12} more")
