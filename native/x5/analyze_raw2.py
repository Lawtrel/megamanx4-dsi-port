"""Classify raw numeric .word occurrences in X5 split data with table context."""
from pathlib import Path
from collections import defaultdict
import re, json, bisect

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
IDX = json.load(open(ROOT / "private/x5-disc/archive-index.json"))
SIZES = {}
for m in IDX["overlay_archive"]["members"]:
    SIZES[f"ovl{int(m['name'].split('.')[0].split('_')[-1]) if False else 0}"] = 0

# Overlay sizes from archive index (names like ovl_00? inspect keys)
members = IDX["overlay_archive"]["members"]
sample = members[0]
print("sample member keys:", sample)

def ovl_size_map():
    out = {}
    for m in members:
        # find ovlNN in name or index
        name = m.get("name", "")
        mm = re.search(r"ovl[_-]?(\d+)", name)
        if mm:
            out[f"ovl{int(mm.group(1)):02d}"] = m["size"]
    return out

OVL_SIZE = ovl_size_map()
if not OVL_SIZE:
    # fallback: members have index matching archive entry order
    for m in members:
        if "index" in m:
            out = OVL_SIZE
            out[f"ovl{int(m['index']):02d}"] = m["size"]
print("overlays sized:", len(OVL_SIZE))

def load_symbols(tree):
    syms = {}
    for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
        line = line.split("//")[0].strip()
        m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            syms[m.group(1)] = int(m.group(2), 16)
    return syms

SYM_MAIN = load_symbols("main")
SYM_RX = load_symbols("rockx5")

OVL_SYMS = defaultdict(list)
for n, a in SYM_RX.items():
    m = re.match(r"(.+)_(ovl\d\d)$", n)
    if m:
        OVL_SYMS[m.group(2)].append((a, m.group(1)))
for k in OVL_SYMS:
    OVL_SYMS[k].sort()
OVL_ADDRS = {k: [a for a, _ in v] for k, v in OVL_SYMS.items()}

MAIN_SYMS = sorted((a, n) for n, a in SYM_MAIN.items())
MAIN_ADDRS = [a for a, _ in MAIN_SYMS]

def sym_in_ovl(ovl, addr):
    lst = OVL_SYMS.get(ovl)
    if not lst:
        return None
    i = bisect.bisect_right(OVL_ADDRS[ovl], addr) - 1
    if i < 0:
        return None
    a, n = lst[i]
    return (n, addr - a)

def sym_in_main(addr):
    i = bisect.bisect_right(MAIN_ADDRS, addr) - 1
    if i < 0:
        return None
    a, n = MAIN_SYMS[i]
    return (n, addr - a)

# main handler tables
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
TABLES = {}
for m in re.finditer(r"^dlabel (D_8006FD94|D_8006FE4C|D_8006FF04|D_8006FFBC|D_8007012C|D_80070074|D_800701E4)\s*\n(.*?)^enddlabel", txt, re.M | re.S):
    TABLES[m.group(1)] = re.findall(r"\.word\s+(\S+)", m.group(2))

# overlay table bases per stage/sub: table name -> list of 23x2 names
BASE_BY_OVL = defaultdict(dict)  # ovl -> table -> base
for tname, entries in TABLES.items():
    for c in range(23):
        for d in range(2):
            k = c * 2 + d
            if k < len(entries):
                name = entries[k]
                m = re.match(r"(.+)_(ovl\d\d)$", name)
                if m and name in SYM_RX:
                    BASE_BY_OVL[m.group(2)][tname] = SYM_RX[name]

# file -> overlay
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

RAW = []
for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
    rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
    ovl = file_to_ovl.get(rel)
    if not ovl:
        ovl = {"9E800.data": "ovl13", "A2800.data": "ovl15",
               "A7000.data": "ovl17", "B1000.data": "ovl19"}.get(rel)
    if not ovl:
        continue
    raw = p.read_text(errors="replace")
    if not re.search(r"^\s*\.section\s+\.(data|rodata)", raw, re.M):
        continue
    label = None
    for line in raw.splitlines():
        s = line.strip()
        if s.startswith("dlabel "):
            label = s.split()[1]
        m = re.search(r"/\* [0-9A-Fa-f]+ ([0-9A-Fa-f]{8}) [0-9A-Fa-f]+ \*/ \.word (0x[0-9A-Fa-f]{8})$", s)
        if m:
            site = int(m.group(1), 16)
            val = int(m.group(2), 16)
            if 0x80000000 <= val <= 0x807FFFFF:
                # table context
                tctx = None
                for tname, base in BASE_BY_OVL.get(ovl, {}).items():
                    n = len(TABLES[tname])
                    if base <= site < base + n * 4:
                        tctx = (tname, (site - base) // 4)
                        break
                RAW.append((rel, ovl, label, site, val, tctx))

print("raw occurrences:", len(RAW), "unique values:", len(set(r[4] for r in RAW)))

by_val = defaultdict(list)
for r in RAW:
    by_val[r[4]].append(r)

def owners(val):
    out = []
    for ovl in sorted(OVL_SYMS):
        start = 0x800EE970 if ovl not in [f"ovl{i}" for i in range(30, 59)] else 0x800FA000
        size = OVL_SIZE.get(ovl)
        if size is None:
            continue
        if start <= val < start + size:
            s = sym_in_ovl(ovl, val)
            out.append((ovl, s))
    return out

for val, occ in sorted(by_val.items(), key=lambda kv: (-len(kv[1]), kv[0])):
    print(f"\n=== {val:#010x} count={len(occ)}")
    if 0x80010000 <= val < 0x800EE970:
        print("   main:", sym_in_main(val))
    print("   owners:", owners(val))
    for rel, ovl, label, site, v, tctx in occ:
        extra = ""
        if tctx:
            tname, idx = tctx
            # same index values in other overlays
            same = []
            for o2, bases in BASE_BY_OVL.items():
                if tname in bases:
                    b2 = bases[tname]
                    same.append(o2)
            extra = f" table={tname}[{idx}]"
        print(f"   {ovl} {site:#010x} {rel} {label}{extra}")
