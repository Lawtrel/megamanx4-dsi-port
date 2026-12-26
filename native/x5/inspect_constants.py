"""Inspect raw constant candidates and main-range raw pointers."""
from pathlib import Path
import re, bisect

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"

main_syms = []
for line in (REF / "config/us/symbols.main.txt").read_text().splitlines():
    line = line.split("//")[0].strip()
    m = re.match(r"(\S+)\s*=\s*(0x[0-9A-Fa-f]+)", line)
    if m:
        main_syms.append((int(m.group(2), 16), m.group(1)))
main_syms.sort()
addrs = [a for a, _ in main_syms]

for v in (0x80030200, 0x80041514, 0x80010001, 0x80010002, 0x80000000, 0x8000003c, 0x80001101, 0x80004000):
    i = bisect.bisect_right(addrs, v) - 1
    print(hex(v), "nearest main syms:", [(hex(a), n) for a, n in main_syms[max(0, i-1):i+3]])

# print context around raw values in data files
targets = {
    "asm/us/rockx5/data/ovl07/6C9B8.data.s": 0x80041514,
    "asm/us/rockx5/data/ovl00/C08C.data.s": 0x80030200,
    "asm/us/rockx5/data/ovl01/1A9B8.data.s": 0x80030200,
    "asm/us/rockx5/data/ovl21/BAE78.data.s": 0x80010001,
    "asm/us/rockx5/data/ovl20/B7CA0.data.s": 0x8000003c,
    "asm/us/rockx5/data/ovl24/C44F0.data.s": 0x80001101,
    "asm/us/rockx5/data/ovl24/C44F0.data.s": 0x80004000,
    "asm/us/rockx5/data/ovl24/C44F0.data.s": 0x80000000,
}
for rel, val in targets.items():
    lines = (REF / rel).read_text(errors="replace").splitlines()
    print("===", rel, hex(val))
    for i, line in enumerate(lines):
        if re.search(r"\.word 0x%08X\b" % val, line, re.I):
            for j in range(max(0, i - 3), min(len(lines), i + 4)):
                print("   ", lines[j])
            print()
