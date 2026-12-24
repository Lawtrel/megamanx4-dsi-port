from pathlib import Path
from collections import Counter
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

COMMENT = re.compile(r"/\*.*?\*/", re.S)

def clean(txt):
    return COMMENT.sub("", txt)

for tree in ("asm/us/main/data", "asm/us/rockx5/data"):
    print("===", tree)
    sec_counts = Counter()
    raw_ptrs = []
    symrefs = Counter()
    for p in sorted((REF / tree).rglob("*.s")):
        txt = clean(p.read_text(errors="replace"))
        m = re.search(r"^\.section\s+(\S+)", txt, re.M)
        sec = m.group(1).rstrip(",") if m else "?"
        sec_counts[sec] += 1
        if sec == ".text":
            continue
        for line in txt.splitlines():
            s = line.strip()
            if s.startswith(".word "):
                val = s[6:].strip()
                if re.fullmatch(r"0x[0-9A-Fa-f]+", val):
                    v = int(val, 16)
                    if 0x80000000 <= v <= 0x807FFFFF or 0x1F800000 <= v <= 0x1F8003FF:
                        raw_ptrs.append((str(p.relative_to(REF)), v, val))
                else:
                    symrefs[val] += 1
    print("sections", sec_counts)
    print("raw pointer .word count", len(raw_ptrs))
    print("sample raw", raw_ptrs[:20])
    print("symbol refs total", sum(symrefs.values()), "unique", len(symrefs), symrefs.most_common(10))
