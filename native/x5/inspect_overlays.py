import re
from pathlib import Path
import yaml

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
COMMENT = re.compile(r"/\*.*?\*/", re.S)


def block(txt, label):
    m = re.search(r"^dlabel\s+" + re.escape(label) + r"\s*$(.*?)^enddlabel", txt, re.M | re.S)
    return m.group(1) if m else ""


def parse_bytes(txt, label, n):
    out = []
    for line in block(txt, label).splitlines():
        s = line.strip()
        if s.startswith(".byte "):
            out.append(int(s.split()[1], 16))
        elif s.startswith(".word "):
            v = int(s.split()[1], 16)
            out += [v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255]
    return out[:n]


def words(txt, label):
    return [s.strip().split()[1] for s in block(txt, label).splitlines()
            if s.strip().startswith(".word ")]


main_txt = COMMENT.sub("", (REF / "asm/us/main/data/602B8.data.s").read_text())
sub = parse_bytes(main_txt, "g_ovl_idx_stage_sub", 46)
print("sub", [hex(x) for x in sub])
for table in ("D_8006FD94", "D_8006FE4C", "D_8006FF04", "D_8006FFBC",
              "D_80070074", "D_8007012C", "D_800701E4"):
    t = words(main_txt, table)
    print("===", table, len(t))
    for i in range(23):
        print("c=%2d ovl=%2d/%2d %-28s %s" % (i, sub[2*i], sub[2*i+1], t[2*i], t[2*i+1]))
