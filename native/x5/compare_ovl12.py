"""Compare ovl12 table entries index-by-index with ovl00."""
from pathlib import Path
import re, json

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

sym_main = {}
for line in (REF / "config/us/symbols.main.txt").read_text().splitlines():
    line = line.split("//")[0].strip()
    m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
    if m:
        sym_main[m.group(1)] = int(m.group(2), 16)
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


def lookup(ovl, addr):
    return words.get(ovl, {}).get(addr)


for tname, entries in tables.items():
    a12 = entries[9 * 2]
    a00 = entries[0]
    base12 = sym_rx.get(a12)
    base00 = sym_rx.get(a00)
    print(f"=== {tname} ovl12={a12} base={base12:#x} ovl00={a00} base={base00:#x}")
    for i in range(0, 80):
        v12 = lookup("ovl12", base12 + i * 4) if base12 else None
        v00 = lookup("ovl00", base00 + i * 4) if base00 else None
        if v12 is None:
            break
        if re.fullmatch(r"0x8[0-9A-Fa-f]{7}", v12) or v12 != v00:
            print(f"  [{i:2d}] ovl12={v12:40s} ovl00={v00}")
