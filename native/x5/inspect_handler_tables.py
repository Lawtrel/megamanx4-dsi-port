"""Print main handler tables with entries."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
txt = (REF / "asm/us/main/data/602B8.data.s").read_text()
for label in ("D_800745F0", "D_80071168", "g_playthrough_state_handlers"):
    m = re.search(r"^dlabel " + label + r"\s*\n(.*?)^enddlabel", txt, re.M | re.S)
    print("===", label)
    words = re.findall(r"/\* ([0-9A-F]+) ([0-9A-F]{8}) [0-9A-F]+ \*/ \.word (.+)", m.group(1))
    for i, (off, addr, expr) in enumerate(words):
        print(f"  [{i:3d}] {addr} {expr}")
