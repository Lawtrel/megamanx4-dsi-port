"""Classify all .word pointers in X5 split data by active-overlay context."""
from pathlib import Path
from collections import defaultdict, Counter
import re, json, bisect

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
IDX = json.load(open(ROOT / "private/x5-disc/archive-index.json"))
MEMBERS = IDX["overlay_archive"]["members"]

OVL_BASE = {}
OVL_SIZE = {}
for i, m in enumerate(MEMBERS):
    OVL_BASE[i] = 0x800EE970 if i < 30 else 0x800FA000
    OVL_SIZE[i] = m["size"]

DATA_PARTNER = {13: 12, 15: 14, 17: 16, 19: 18}
A_OVLS = list(range(0, 30))
B_OVLS = list(range(30, 59))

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
ALL_SYMS = {}
ALL_SYMS.update(SYM_MAIN)
ALL_SYMS.update(SYM_RX)

MAIN_SYMS = sorted((a, n) for n, a in SYM_MAIN.items())
MAIN_ADDRS = [a for a, _ in MAIN_SYMS]
MAIN_END = 0x800EE970

OVL_SYMS = defaultdict(list)
for n, a in SYM_RX.items():
    m = re.match(r"(.+)_(ovl\d\d)\Z", n)
    if m:
        OVL_SYMS[int(m.group(2)[3:])].append((a, m.group(1)))
for k in OVL_SYMS:
    OVL_SYMS[k].sort()
OVL_ADDRS = {k: [a for a, _ in v] for k, v in OVL_SYMS.items()}

OVL_EXACT = {}
for k, v in OVL_SYMS.items():
    d = defaultdict(list)
    for a, n in v:
        d[a].append(n)
    OVL_EXACT[k] = d
MAIN_EXACT = defaultdict(list)
for a, n in MAIN_SYMS:
    MAIN_EXACT[a].append(n)

def main_sym_at(addr):
    i = bisect.bisect_right(MAIN_ADDRS, addr) - 1
    if i < 0:
        return None
    a, n = MAIN_SYMS[i]
    return (n, addr - a, a)

def ovl_sym_at(ovl, addr):
    lst = OVL_SYMS.get(ovl)
    if not lst:
        return None
    base = OVL_BASE[ovl]
    if not (base <= addr < base + OVL_SIZE[ovl]):
        return None
    i = bisect.bisect_right(OVL_ADDRS[ovl], addr) - 1
    if i < 0:
        return None
    a, n = lst[i]
    return (n, addr - a, a)

def ovl_contains(ovl, addr):
    base = OVL_BASE[ovl]
    return base <= addr < base + OVL_SIZE[ovl]

def owners(addr):
    out = []
    for o in range(59):
        if ovl_contains(o, addr):
            out.append(o)
    return out

ld = (REF / "build/us/rockx5/ROCK_X5.BIN.ld").read_text()
file_to_ovl = {}
cur = None
for line in ld.splitlines():
    m = re.match(r"\s*\.(ovl\d+)\s", line)
    if m:
        cur = int(m.group(1)[3:])
        continue
    m = re.search(r"asm/us/rockx5/data/([^\s(]+)\.o\(", line)
    if m and cur is not None:
        file_to_ovl[m.group(1)] = cur
extra = {"9E800.data": 13, "A2800.data": 15, "A7000.data": 17, "B1000.data": 19}

def data_files():
    for p in sorted((REF / "asm/us/main/data").rglob("*.s")):
        yield p, "main"
    for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
        rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
        ovl = file_to_ovl.get(rel, extra.get(rel))
        if ovl is None:
            print("UNMAPPED", rel)
            continue
        yield p, ovl

WORD_RE = re.compile(r"\.word\s+(.+?)\s*\Z")
EXPR_RE = re.compile(r"^([A-Za-z_.][\w.]*)(?:\s*\+\s*(0x[0-9A-Fa-f]+|\d+))?\Z")
NUM_RE = re.compile(r"^(0x[0-9A-Fa-f]+|-?\d+)\Z")

records = []
for p, ovl in data_files():
    txt = p.read_text(errors="replace")
    if not re.search(r"^\s*\.section\s+\.(data|rodata|bss)", txt, re.M):
        continue
    for lineno, line in enumerate(txt.splitlines(), 1):
        m = WORD_RE.search(line)
        if not m:
            continue
        expr = m.group(1).strip()
        expr = re.sub(r"/\*.*?\*/", "", expr).strip()
        nm = NUM_RE.match(expr)
        if nm:
            val = int(expr, 0) & 0xFFFFFFFF
            kind = "raw"
            sym = None
            off = 0
        else:
            em = EXPR_RE.match(expr)
            if not em:
                records.append((p, ovl, lineno, expr, None, "unparsed", None, 0))
                continue
            sym = em.group(1)
            off = int(em.group(2), 0) if em.group(2) else 0
            if sym not in ALL_SYMS:
                records.append((p, ovl, lineno, expr, None, "unknown_sym", sym, off))
                continue
            val = (ALL_SYMS[sym] + off) & 0xFFFFFFFF
            kind = "sym"
        records.append((p, ovl, lineno, expr, val, kind, sym, off))

print("total word records:", len(records))
print("unparsed:", sum(1 for r in records if r[5] == "unparsed"))
print("unknown_sym:", sum(1 for r in records if r[5] == "unknown_sym"))

def classify(rec):
    p, ovl, lineno, expr, val, kind, sym, off = rec
    if val is None:
        return "bad"
    if 0x1F800000 <= val < 0x1F800400:
        return "scratchpad"
    if 0x80010000 <= val < MAIN_END:
        return "main"
    if 0x800EE970 <= val < 0x80105000:
        if ovl == "main":
            return "overlay_from_main"
        ctxs = [ovl]
        if ovl in DATA_PARTNER:
            ctxs.append(DATA_PARTNER[ovl])
        for c in ctxs:
            if ovl_contains(c, val):
                ex = OVL_EXACT.get(c, {}).get(val)
                if ex:
                    return f"ctx{c}_exact"
                s = ovl_sym_at(c, val)
                return f"ctx{c}_inside"
        ow = owners(val)
        if any(o >= 30 for o in ow) and ovl < 30:
            return "b_region"
        return "outside"
    return "const"

counts = Counter()
by_ctx = defaultdict(Counter)
dead = []
bregion = []
consts = []
mainrefs = []
for rec in records:
    p, ovl, lineno, expr, val, kind, sym, off = rec
    c = classify(rec)
    counts[c] += 1
    by_ctx[ovl][c] += 1
    if c == "outside":
        dead.append(rec)
    elif c == "b_region":
        bregion.append(rec)
    elif c == "const" and kind == "raw" and (0x80000000 <= val <= 0x807FFFFF or 0x1F800000 <= val <= 0x1F8003FF):
        consts.append(rec)
    elif c == "main" and ovl != "main":
        mainrefs.append(rec)

print("\noverall classification:")
for k, v in counts.most_common():
    print(f"  {k:20s} {v}")

print("\nby overlay:")
for ovl in sorted(by_ctx, key=lambda x: (x == "main", x if x != "main" else 0)):
    c = by_ctx[ovl]
    print(f"  {str(ovl):>4s}: {dict(c)}")

print("\nB-region refs from A overlays:", len(bregion))
bvals = Counter(r[4] for r in bregion)
for val, n in bvals.most_common(40):
    ow = owners(val)
    cands = []
    for o in ow:
        ex = OVL_EXACT.get(o, {}).get(val)
        if ex:
            cands.append((o, ex))
    sample = next(r for r in bregion if r[4] == val)
    print(f"  {val:#010x} x{n} owners={ow} exact={cands[:3]} sample={sample[0].name}:{sample[2]}")

print("\noutside refs:", len(dead), "unique:", len(set(r[4] for r in dead)))
dead_by_val = defaultdict(list)
for r in dead:
    dead_by_val[r[4]].append(r)
for val, rs in sorted(dead_by_val.items(), key=lambda kv: -len(kv[1]))[:80]:
    ow = owners(val)
    cands = []
    for o in ow:
        ex = OVL_EXACT.get(o, {}).get(val)
        if ex:
            cands.append((o, ex[:2]))
    print(f"  {val:#010x} x{len(rs):3d} ovl={rs[0][1]} sample={rs[0][0].name}:{rs[0][2]} owners={ow} exact={cands[:3]}")

print("\nraw PS1-looking constants not classified as ptr:", len(consts))
for r in consts[:100]:
    print(f"  {r[1]} {r[0].name}:{r[2]} {r[3]}")

print("\nmain refs from overlays:", len(mainrefs))
for r in mainrefs[:60]:
    print(f"  {r[1]} {r[0].name}:{r[2]} {r[3]} -> main {main_sym_at(r[4])}")
