"""Classify all .word pointers in X5 split data using SymbolDB."""
from pathlib import Path
from collections import defaultdict, Counter
import re, sys, bisect
sys.path.insert(0, str(Path(__file__).resolve().parent))
from x5_symbols import SymbolDB, DATA_FILES, DATA_PARTNER, OVL_BASE, OVL_SIZE, MAIN_END, OVL_COUNT

db = SymbolDB()
WORD_RE = re.compile(r"\.word\s+(.+?)\s*\Z")
EXPR_RE = re.compile(r"^([A-Za-z_.][\w.]*)(?:\s*\+\s*(0x[0-9A-Fa-f]+|\d+))?\Z")
NUM_RE = re.compile(r"^(0x[0-9A-Fa-f]+|-?\d+)\Z")

def parse_expr(line):
    m = WORD_RE.search(line)
    if not m:
        return None
    expr = re.sub(r"/\*.*?\*/", "", m.group(1)).strip()
    nm = NUM_RE.match(expr)
    if nm:
        return ("raw", int(expr, 0) & 0xFFFFFFFF, None, 0)
    em = EXPR_RE.match(expr)
    if not em:
        return ("unparsed", expr, None, 0)
    sym = em.group(1)
    off = int(em.group(2), 0) if em.group(2) else 0
    if sym not in db.all_syms:
        return ("unknown", None, sym, off)
    return ("sym", (db.all_syms[sym] + off) & 0xFFFFFFFF, sym, off)

recs = []
for p, ovl in DATA_FILES.items():
    txt = p.read_text(errors="replace")
    if re.search(r"^\s*\.section\s+\.text", txt, re.M):
        continue
    for lineno, line in enumerate(txt.splitlines(), 1):
        r = parse_expr(line)
        if r is None:
            continue
        kind, val, sym, off = r
        recs.append((p, ovl, lineno, kind, val, sym, off))

print("records", len(recs), "kinds", Counter(r[3] for r in recs))
unk = Counter(r[5] for r in recs if r[3] == "unknown")
print("unknown unique", len(unk), "top", unk.most_common(15))

def ctx_list(ovl):
    if ovl == "main":
        return []
    c = [ovl]
    if ovl in DATA_PARTNER:
        c.append(DATA_PARTNER[ovl])
    return c

def classify(rec):
    p, ovl, lineno, kind, val, sym, off = rec
    if kind != "sym" and kind != "raw":
        return "bad"
    if 0x1F800000 <= val < 0x1F800400:
        return "scratchpad"
    if 0x80010000 <= val < MAIN_END:
        if kind == "raw":
            if db.main_func_at(val): return "main_func"
            if db.main_data_at(val): return "main_data"
            s = db.main_sym_containing(val)
            return "main_inside" if s else "main_unknown"
        if sym.startswith("func_"):
            return "main_func" if db.main_func_at(val) else ("main_func_mid" if db.main_sym_containing(val) else "main_unknown")
        return "main_data" if db.main_data_at(val) else ("main_inside" if db.main_sym_containing(val) else "main_unknown")
    if 0x800EE970 <= val < 0x80105000:
        if ovl == "main":
            if kind == "sym":
                if sym.startswith("func_"):
                    return "ovl_from_main_func"
                return "ovl_from_main_data"
            # raw
            if db.ovl_func_at_any(val): return "ovl_from_main_raw_func"
            return "ovl_from_main_raw_other"
        ctxs = ctx_list(ovl)
        if kind == "sym" and sym.startswith("func_"):
            for c in ctxs:
                if db.ovl_contains(c, val):
                    if db.ovl_func_at(c, val): return f"ctx{c}_func_exact"
                    return f"ctx{c}_func_mid"
            ow = db.ovl_owners(val)
            if any(o >= 30 for o in ow) and ovl < 30:
                return "b_func"
            return "outside_func"
        # data expr or raw pointer
        for c in ctxs:
            if db.ovl_contains(c, val):
                if db.ovl_data_at(c, val): return f"ctx{c}_data_exact"
                if db.ovl_func_at(c, val): return f"ctx{c}_raw_func"
                s = db.ovl_sym_containing(c, val)
                if s:
                    return f"ctx{c}_inside_{"func" if s[2] else "data"}"
                return f"ctx{c}_unknown"
        ow = db.ovl_owners(val)
        if any(o >= 30 for o in ow) and ovl < 30:
            return "b_data"
        return "outside_data"
    return "const"

counts = Counter()
by_ovl = defaultdict(Counter)
details = defaultdict(list)
for rec in recs:
    c = classify(rec)
    counts[c] += 1
    by_ovl[rec[1]][c] += 1
    details[c].append(rec)

print("\nclassification totals:")
for k, v in counts.most_common():
    print(f"  {k:28s} {v}")

print("\nby overlay (non-const/bad only):")
for ovl in sorted(by_ovl, key=lambda x: (x == "main", x if x != "main" else 0)):
    d = {k: v for k, v in by_ovl[ovl].items() if k not in ("const",)}
    print(f"  {str(ovl):>4s}: {d}")

# function pointer mismatches
print("\nfunc exact vs mid/outside:")
for k in sorted(counts):
    if k.endswith("_func_mid") or k == "outside_func" or k == "b_func":
        print(f"  {k}: {counts[k]}")
        for rec in details[k][:10]:
            p, ovl, lineno, kind, val, sym, off = rec
            ow = db.ovl_owners(val)
            ex = [(o, db.ovl_func_at(o, val)) for o in ow if db.ovl_func_at(o, val)]
            print(f"    {ovl} {p.name}:{lineno} {sym}+{off:#x} -> {val:#x} owners={ow} funcs={ex[:4]}")

print("\noutside_data + b_data unique:")
for k in ("outside_data", "b_data"):
    vals = Counter(r[4] for r in details[k])
    print(f"  {k}: {len(details[k])} occ {len(vals)} unique")
    for val, n in vals.most_common(60):
        ow = db.ovl_owners(val)
        ex = []
        for o in ow:
            f = db.ovl_func_at(o, val)
            d = db.ovl_data_at(o, val)
            if f or d: ex.append((o, f or d))
        sample = next(r for r in details[k] if r[4] == val)
        print(f"    {val:#010x} x{n:3d} sample={sample[1]} {sample[0].name}:{sample[2]} owners={ow} exact={ex[:3]}")

print("\nconst raw PS1-looking:")
cr = [r for r in details["const"] if r[3] == "raw" and (0x80000000 <= r[4] <= 0x807FFFFF or 0x1F800000 <= r[4] <= 0x1F8003FF or 0x801F0000 <= r[4] <= 0x801FFFFF)]
print("count", len(cr))
for r in cr[:120]:
    print(f"  {r[1]} {r[0].name}:{r[2]} {r[4]:#010x}")

print("\nmain_unknown / main_func_mid / main_inside:")
for k in ("main_unknown", "main_func_mid", "main_inside", "ovl_from_main_raw_func", "ovl_from_main_raw_other", "ovl_from_main_func", "ovl_from_main_data"):
    if counts[k]:
        print(f"  {k}: {counts[k]}")
        for rec in details[k][:40]:
            p, ovl, lineno, kind, val, sym, off = rec
            if k.startswith("ovl_from_main"):
                ow = db.ovl_owners(val)
                ex = [(o, db.ovl_func_at(o, val)) for o in ow if db.ovl_func_at(o, val)]
                print(f"    {ovl} {p.name}:{lineno} {kind} {val:#010x} sym={sym} owners={ow} funcs={ex[:4]}")
            else:
                print(f"    {ovl} {p.name}:{lineno} {kind} {val:#010x} sym={sym} containing={db.main_sym_containing(val) if val<MAIN_END else None}")
