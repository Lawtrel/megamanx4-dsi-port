"""Check specific table slots in several overlays."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

sym_rx = {}
for line in (REF / "config/us/symbols.rockx5.txt").read_text().splitlines():
    line = line.split("//")[0].strip()
    m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
    if m:
        sym_rx[m.group(1)] = int(m.group(2), 16)

txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
tables = {}
for m in re.finditer(r"^dlabel (D_8006FD94|D_8006FE4C|D_8006FF04|D_8006FFBC|D_8007012C|D_80070074|D_800701E4)\s*\n(.*?)^enddlabel", txt, re.M | re.S):
    tables[m.group(1)] = re.findall(r"\.word\s+(\S+)", m.group(2))

ld = (REF / "build/us/rockx5/ROCK_X5.BIN.ld").read_text()
file_to_ovl = {}
cur = None
for line in ld.splitlines():
    m = re.match(r"\s*\.(ovl\d+)\s", line)
    if m:
        cur = m.group(1)
        continue
    m = re.search(r"asm/us/rockx5/data/([^\s(]+)\.o\(", line)
    if m and cur:
        file_to_ovl[m.group(1)] = cur
    m = re.search(r"asm/us/rockx5/data/(ovl\d+/[^\s(]+)\.o\(", line)
    if m and cur:
        file_to_ovl[m.group(1)] = cur

words = {}
for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
    rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
    ovl = file_to_ovl.get(rel)
    if not ovl:
        ovl = {"9E800.data.s": "ovl13", "A2800.data.s": "ovl15",
               "A7000.data.s": "ovl17", "B1000.data.s": "ovl19"}.get(p.name)
    if not ovl:
        continue
    d = words.setdefault(ovl, {})
    for line in p.read_text(errors="replace").splitlines():
        m = re.search(r"/\* [0-9A-Fa-f]+ ([0-9A-Fa-f]{8}) [0-9A-Fa-f]+ \*/ \.word (.+)", line)
        if m:
            d[int(m.group(1), 16)] = m.group(2).strip()

targets = [("D_8006FFBC", 54), ("D_80070074", 43), ("D_80070074", 56),
           ("D_8007012C", 11), ("D_8007012C", 24), ("D_8007012C", 33),
           ("D_80070074", 52), ("D_80070074", 65)]
for tname, idx in targets:
    print("===", tname, "idx", idx)
    for c in range(23):
        for d in range(2):
            name = tables[tname][c * 2 + d]
            if name == "0x00000000" or not name.endswith(tuple(f"_ovl{i:02d}" for i in range(30))):
                continue
            ovl = name.rsplit("_", 1)[-1]
            base = sym_rx.get(name)
            if base is None:
                continue
            v = words.get(ovl, {}).get(base + idx * 4)
            if v and not v.startswith("func_8005"):
                print(f"  c={c:2d} d={d} {ovl} @{base+idx*4:#x} = {v}")
