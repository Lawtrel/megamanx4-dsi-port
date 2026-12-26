"""Check whether candidate functions at raw-pointer addresses are shared copies."""
from pathlib import Path
import json
import re
from collections import defaultdict

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
idx = json.load(open(ROOT / "private/x5-disc/archive-index.json"))
members = idx["overlay_archive"]["members"]

syms = defaultdict(list)
for line in (REF / "config/us/symbols.rockx5.txt").read_text().splitlines():
    line = line.split("//")[0].strip()
    m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
    if m:
        syms[int(m.group(2), 16)].append(m.group(1))

# X6 twin mapping
twin = {}
for line in (REF / "docs/oracle/x6-systems.tsv").read_text(errors="replace").splitlines():
    parts = line.split("\t")
    if len(parts) >= 4 and parts[1].startswith("0x"):
        twin[(parts[0], int(parts[1], 16))] = parts[2:]

# Load raw report addresses
raw_addrs = []
for line in (ROOT / "build/native/x5-raw-report.txt").read_text().splitlines():
    m = re.match(r"=== (\w+) (0x[0-9a-f]+) count=(\d+)", line)
    if m:
        raw_addrs.append((m.group(1), int(m.group(2), 16), int(m.group(3))))

for tree, addr, count in raw_addrs:
    if addr < 0x80010000:
        continue
    print(f"=== {hex(addr)} count={count}")
    for tree in ("main", "rockx5"):
        for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
            pass
    names = syms.get(addr, [])
    for name in names:
        ovl = name.rsplit("_", 1)[-1]
        t = twin.get((ovl, addr))
        print(f"   {name:40s} twin={t[1] if t else None} src={t[3] if t else None}")
    if not names:
        print("   (no overlay symbol at exact address)")
