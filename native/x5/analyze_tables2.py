"""Dump X5 stage handler tables across overlays to compare shared entries."""
from pathlib import Path
from collections import defaultdict
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
COMMENT = re.compile(r"/\*.*?\*/", re.S)


def load_symbols(tree):
    syms = {}
    for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
        line = line.split("//")[0].strip()
        m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            syms[m.group(1)] = int(m.group(2), 16)
    return syms


sym_main = load_symbols("main")
sym_rx = load_symbols("rockx5")
by_addr = defaultdict(list)
for n, a in {**sym_main, **sym_rx}.items():
    by_addr[a].append(n)


def parse_data_words(path):
    """Return list of (addr, text) for .word directives in a data .s file."""
    txt = COMMENT.sub("", path.read_text(errors="replace"))
    out = []
    for line in txt.splitlines():
        s = line.strip()
        if s.startswith(".word "):
            out.append(s[6:].strip())
    return out


# Build map: file -> dict addr->word expr, using comment addresses lost after COMMENT sub.
def parse_data_file(path):
    raw = path.read_text(errors="replace")
    words = []
    for line in raw.splitlines():
        m = re.search(r"/\* ([0-9A-Fa-f]+) ([0-9A-Fa-f]{8}) [0-9A-Fa-f]+ \*/ \.word (.+)", line)
        if m:
            words.append((int(m.group(2), 16), m.group(3).strip()))
        else:
            m = re.search(r"/\* ([0-9A-Fa-f]+) ([0-9A-Fa-f]{8}) \*/ \.word (.+)", line)
            if m:
                words.append((int(m.group(2), 16), m.group(3).strip()))
    return words


# Map overlay -> list of data files (from splat config + ld)
import yaml
cfg = yaml.safe_load((REF / "config/us/splat.rockx5.yaml").read_text())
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

words_by_ovl = defaultdict(list)
for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
    rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
    ovl = file_to_ovl.get(rel)
    if not ovl:
        # root data overlays 9E800 etc.
        stem = p.name
        ovl = {"9E800.data.s": "ovl13", "A2800.data.s": "ovl15",
               "A7000.data.s": "ovl17", "B1000.data.s": "ovl19"}.get(stem)
    if not ovl:
        continue
    for addr, expr in parse_data_file(p):
        words_by_ovl[ovl].append((addr, expr, rel))

words_by_ovl = {k: dict((a, (e, r)) for a, e, r in v) for k, v in words_by_ovl.items()}

# main tables
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
tables = {}
for m in re.finditer(r"^dlabel (D_8006FD94|D_8006FE4C|D_8006FF04|D_8006FFBC|D_8007012C|D_80070074|D_800701E4)\s*\n(.*?)^enddlabel", txt, re.M | re.S):
    tables[m.group(1)] = re.findall(r"\.word\s+(\S+)", m.group(2))

for tname, entries in tables.items():
    print("===", tname, len(entries))
    for c in range(23):
        for d in range(2):
            name = entries[c * 2 + d] if c * 2 + d < len(entries) else "?"
            if name == "0x00000000":
                continue
            # resolve to overlay and addr
            if name in sym_rx:
                base = sym_rx[name]
                ovl = name.rsplit("_", 1)[-1]
            else:
                continue
            print(f"c={c:2d} d={d} {name} @{base:#x}")
