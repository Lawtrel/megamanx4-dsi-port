"""Compare handler tables across overlays and resolve raw values against ovl00."""
from pathlib import Path
from collections import defaultdict
import re, bisect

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

# all symbols by overlay sorted
ovl_syms = defaultdict(list)
for n, a in sym_rx.items():
    m = re.match(r"(.+)_(ovl\d\d)$", n)
    if m:
        ovl_syms[m.group(2)].append((a, m.group(1)))
for k in ovl_syms:
    ovl_syms[k].sort()


def resolve(ovl, addr):
    lst = ovl_syms.get(ovl, [])
    addrs = [a for a, _ in lst]
    i = bisect.bisect_right(addrs, addr) - 1
    if i >= 0 and addr - lst[i][0] < 0x10000:
        a, n = lst[i]
        return n + (f"+0x{addr-a:X}" if addr != a else "")
    return None


# main tables
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
tables = {}
for m in re.finditer(r"^dlabel (D_8006FD94|D_8006FE4C|D_8006FF04|D_8006FFBC|D_8007012C|D_80070074|D_800701E4)\s*\n(.*?)^enddlabel", txt, re.M | re.S):
    tables[m.group(1)] = re.findall(r"\.word\s+(\S+)", m.group(2))

# data words by overlay
COMMENT = re.compile(r"/\*.*?\*/", re.S)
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

# print comparison for D_8006FFBC (table 4) index 20 and D_8006FD94 index 34 across overlays
for tname, idxs in (("D_8006FD94", [34, 35]), ("D_8006FE4C", [19, 30]), ("D_8006FFBC", [20, 21, 22])):
    print("===", tname)
    entries = tables[tname]
    for c in range(11):
        name = entries[c * 2]
        if not name.endswith(tuple(f"_ovl{i:02d}" for i in range(30))):
            continue
        ovl = name.rsplit("_", 1)[-1]
        base = sym_rx[name]
        vals = []
        for idx in idxs:
            a = base + idx * 4
            expr = words.get(ovl, {}).get(a, "?")
            vals.append(f"[{idx}]@{a:#x}={expr}")
        print(f"c={c:2d} {ovl} {' '.join(vals)}")
