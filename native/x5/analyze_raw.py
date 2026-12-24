from pathlib import Path
from collections import defaultdict, Counter
import re, yaml

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
COMMENT = re.compile(r"/\*.*?\*/", re.S)

cfg = yaml.safe_load((REF / "config/us/splat.rockx5.yaml").read_text())
segs = [s for s in cfg["segments"] if isinstance(s, dict) and "name" in s]
ovls = {}
order = []
for i, s in enumerate(segs):
    if s["name"].startswith("ovl"):
        # end = next segment start
        end = segs[i+1]["start"] if i+1 < len(segs) else s["start"]
        ovls[s["name"]] = (s["start"], end - s["start"], s["vram"])
        order.append(s["name"])

# symbol tables
sym_by_name = {}
by_addr = defaultdict(list)
for tree in ("main", "rockx5"):
    for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
        line = line.split("//")[0].strip()
        m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            name, addr = m.group(1), int(m.group(2), 16)
            sym_by_name[name] = (tree, addr)
            by_addr[addr].append(name)

# map data file path to overlay name via ld script order
ld = (REF / "build/us/rockx5/ROCK_X5.BIN.ld").read_text()
# parse section blocks .ovlNN ... entries asm/us/rockx5/data/...
cur = None
file_to_ovl = {}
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
print("file_to_ovl", len(file_to_ovl), list(file_to_ovl.items())[:5])
# root data files mapping
for name in ("9E800.data", "A2800.data", "A7000.data", "B1000.data"):
    print(name, file_to_ovl.get(name))

rows = []
for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
    rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
    ovl = file_to_ovl.get(rel)
    txt = COMMENT.sub("", p.read_text(errors="replace"))
    if not re.search(r"^\.section\s+\.(data|rodata)", txt, re.M):
        continue
    cur_label = None
    for line in txt.splitlines():
        s = line.strip()
        if s.startswith("dlabel "):
            cur_label = s.split()[1]
        if s.startswith(".word "):
            val = s[6:].strip()
            if re.fullmatch(r"0x[0-9A-Fa-f]+", val):
                v = int(val, 16)
                if 0x80000000 <= v <= 0x807FFFFF:
                    rows.append((rel, ovl, cur_label, v))

cats = Counter()
for rel, ovl, lab, v in rows:
    ostart, osize, ovram = ovls[ovl]
    in_own = ovram <= v < ovram + osize
    names = by_addr.get(v, [])
    same = [n for n in names if n.endswith("_" + ovl)]
    aligned = (v % 4 == 0)
    if not aligned:
        cat = "unaligned_const"
    elif in_own and same:
        cat = "own_symbol"
    elif in_own:
        cat = "in_own_no_sym"
    elif same:
        cat = "same_name_outside"
    elif names:
        cat = "other_overlay_symbol"
    elif 0x80010000 <= v < 0x80092800:
        cat = "main_range_no_sym"
    else:
        cat = "const_or_unknown"
    cats[cat] += 1
    if cat not in ("unaligned_const", "const_or_unknown"):
        print(cat, rel, ovl, lab, hex(v), names[:4], "in_own", in_own, "ownsize", hex(osize), "off", hex(v-ovram))
print(cats)
