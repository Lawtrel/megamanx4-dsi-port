import re
from pathlib import Path
REF = Path(__file__).resolve().parents[2] / "referencias/mmx5-decomp"
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()

def block(label):
    m = re.search(r"^dlabel\s+" + re.escape(label) + r"\s*$(.*?)^enddlabel", txt, re.M | re.S)
    return m.group(1) if m else ""

def vals(label):
    out = []
    for line in block(label).splitlines():
        s = line.strip()
        if s.startswith(".byte "):
            out.append(int(s.split()[1], 16))
        elif s.startswith(".short "):
            out.append(int(s.split()[1], 16))
        elif s.startswith(".word "):
            v = s.split()[1]
            if v.startswith("0x"):
                out.append(int(v, 16))
            else:
                out.append(v)
    return out

for lab in ("g_ovl_idx_stage_b", "g_ovl_idx_stage_c", "g_ovl_idx_stage_sub", "D_8006FC54"):
    v = vals(lab)
    print("===", lab, len(v))
    print(v)
