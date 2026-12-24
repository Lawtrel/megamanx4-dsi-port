"""Inspect main-data raw function pointers and candidates."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

# find files defining candidate functions
names = ["func_800EEA88_ovl07", "func_800EEBB8_ovl21", "func_800EECC0_ovl28",
         "func_800EECC0_ovl03", "func_800F2E38_ovl06", "func_800F2E38_ovl08",
         "func_800F33A8_ovl06"]
for n in names:
    hits = []
    for p in (REF / "src").rglob("*.c"):
        if p.stem == n or n in p.read_text(errors="replace")[:2000]:
            if p.stem == n:
                hits.append(p)
    print("===", n, [str(h.relative_to(REF)) for h in hits])
    for h in hits:
        print(h.read_text(errors="replace")[:1500])

# print D_800745F0 and D_80071168 tables from 602B8.data.s
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
for label in ("D_800745F0", "D_80071168", "g_playthrough_state_handlers", "D_80070308", "D_800703D4"):
    m = re.search(r"^dlabel " + label + r"\s*\n(.*?)^enddlabel", txt, re.M | re.S)
    print("===", label, "found", bool(m))
    if m:
        words = re.findall(r"/\* ([0-9A-F]+) ([0-9A-F]{8}) [0-9A-F]+ \*/ \.word (.+)", m.group(1))
        for i, (off, addr, expr) in enumerate(words):
            if "0x800" in expr or "0x1F8" in expr or "ovl" in expr:
                print(f"  [{i:2d}] {addr} {expr}")
