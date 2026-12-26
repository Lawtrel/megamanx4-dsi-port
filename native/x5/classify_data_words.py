"""Classify every .word in X5 split data and decide native resolution action."""
from pathlib import Path
from collections import defaultdict, Counter
import re, sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from x5_symbols import (SymbolDB, DATA_FILES, DATA_PARTNER, OVL_BASE, OVL_SIZE,
                        MAIN_END, MAIN_START, OVL_COUNT, SYM_OVL)

db = SymbolDB()
WORD_RE = re.compile(r"\.word\s+(.+?)\s*\Z")
EXPR_RE = re.compile(r"^([A-Za-z_.][\w.]*)(?:\s*\+\s*(0x[0-9A-Fa-f]+|\d+))?\Z")
NUM_RE = re.compile(r"^(0x[0-9A-Fa-f]+|-?\d+)\Z")

def is_ps1_ptr(val):
    return (MAIN_START <= val < MAIN_END) or (0x800EE970 <= val < 0x80105000)

def parse_word(line):
    m = WORD_RE.search(line)
    if not m:
        return None
    expr = re.sub(r"/\*.*?\*/", "", m.group(1)).strip()
    nm = NUM_RE.match(expr)
    if nm:
        return ("raw", int(expr, 0) & 0xFFFFFFFF, None, 0, expr)
    em = EXPR_RE.match(expr)
    if not em:
        return ("unparsed", 0, None, 0, expr)
    sym = em.group(1)
    off = int(em.group(2), 0) if em.group(2) else 0
    if sym not in db.all_syms:
        return ("unknown", 0, sym, off, expr)
    return ("sym", (db.all_syms[sym] + off) & 0xFFFFFFFF, sym, off, expr)

def ctx_list(ovl):
    if ovl == "main":
        return []
    c = [ovl]
    if ovl in DATA_PARTNER:
        c.append(DATA_PARTNER[ovl])
    return c

def classify_overlay(ovl, kind, val, sym, off):
    """Return (action, detail) for a .word in an overlay data file."""
    if not is_ps1_ptr(val):
        if 0x1F800000 <= val < 0x1F800400:
            return ("scratchpad", val - 0x1F800000)
        if 0x801F0000 <= val < 0x80200000:
            return ("highram", val - 0x801F0000)
        return ("keep_num", val)
    if MAIN_START <= val < MAIN_END:
        ex = db.main_exact.get(val, [])
        if ex:
            # prefer func for func names, data otherwise
            pick = None
            if kind == "sym":
                if sym in [n for n, _ in ex]:
                    pick = sym
            if pick is None:
                for n, f in ex:
                    if (kind == "sym" and sym.startswith("func_") and f) or (kind == "sym" and not sym.startswith("func_") and not f):
                        pick = n; break
            if pick is None:
                pick = ex[0][0]
            return ("main_sym", pick)
        s = db.main_sym_containing(val)
        if s:
            return ("main_sym_plus", (s[0], s[1], s[2]))
        return ("main_unknown", val)
    # overlay range
    ctxs = ctx_list(ovl)
    for c in ctxs:
        if db.ovl_contains(c, val):
            ex = db.ovl_exact.get(c, {}).get(val, [])
            if ex:
                # exact symbol in active context
                pick = None
                if kind == "sym":
                    for n, f in ex:
                        if n == sym:
                            pick = n; break
                if pick is None:
                    for n, f in ex:
                        if kind == "sym" and sym.startswith("func_") and f:
                            pick = n; break
                if pick is None:
                    pick = ex[0][0]
                return (f"ctx{c}_exact", pick)
            s = db.ovl_sym_containing(c, val)
            if s:
                n, delta, isf = s
                if isf:
                    return ("dead_func_mid", (n, delta, c))
                return ("ctx_data_plus", (n, delta, c))
            return (f"ctx{c}_unknown", val)
    # outside active context
    ow = db.ovl_owners(val)
    if not ow:
        return ("outside_unknown", val)
    # B slot address referenced from an A overlay (own overlay A does not cover val)
    if ovl < 30 and val >= 0x800FA000:
        if kind == "sym" and sym.startswith("func_") and SYM_OVL.search(sym):
            so = int(SYM_OVL.search(sym).group(1))
            if so >= 30 and db.ovl_func_at(so, val):
                return ("b_dispatch", (so, sym))
            return ("b_dispatch_missing", (so, sym))
        return ("b_dead", val)
    # other overlay in same region / non-resident -> dead
    if kind == "sym" and sym.startswith("func_"):
        return ("dead_other_func", (sym, val))
    if kind == "raw":
        # raw pointer outside active context
        anyf = db.ovl_func_at_any(val)
        if anyf:
            return ("dead_other_func", ("raw", val))
        return ("dead_other_data", ("raw", val))
    return ("dead_other_data", (sym, val))

def classify_main(kind, val, sym, off):
    if not is_ps1_ptr(val):
        if 0x1F800000 <= val < 0x1F800400:
            return ("scratchpad", val - 0x1F800000)
        if 0x801F0000 <= val < 0x80200000:
            return ("highram", val - 0x801F0000)
        return ("keep_num", val)
    ex_main = db.main_exact.get(val, [])
    if ex_main:
        if kind == "sym" and sym in [n for n, _ in ex_main]:
            return ("main_sym", sym)
        return ("main_sym", ex_main[0][0])
    if MAIN_START <= val < MAIN_END:
        s = db.main_sym_containing(val)
        if s:
            return ("main_sym_plus", (s[0], s[1], s[2]))
        return ("main_unknown", val)
    # overlay range referenced from main data
    ow = db.ovl_owners(val)
    if not ow:
        return ("ovl_unknown", val)
    if kind == "sym":
        mo = SYM_OVL.search(sym)
        if mo:
            so = int(mo.group(1))
            if so in ow:
                if db.sym_is_func.get(sym, False):
                    return ("ovl_sym_func", (so, sym))
                return ("ovl_sym_data", (so, sym))
        # symbol name has no suffix or different overlay
        exacts = []
        for o in ow:
            n = db.ovl_any_at(o, val)
            if n:
                exacts.append((o, n))
        return ("ovl_ambiguous", (sym, ow, exacts))
    # raw
    funcs = db.ovl_func_at_any(val)
    datas = [(o, db.ovl_data_at(o, val)) for o in ow if db.ovl_data_at(o, val)]
    return ("ovl_raw", (val, ow, funcs, datas))

def main():
    counts = Counter()
    by_ovl = defaultdict(Counter)
    samples = defaultdict(list)
    bad = []
    for p, ovl in DATA_FILES.items():
        txt = p.read_text(errors="replace")
        if re.search(r"^\s*\.section\s+\.text", txt, re.M):
            continue
        for lineno, line in enumerate(txt.splitlines(), 1):
            r = parse_word(line)
            if r is None:
                continue
            kind, val, sym, off, expr = r
            if kind in ("unparsed", "unknown"):
                counts["bad_" + kind] += 1
                by_ovl[ovl]["bad_" + kind] += 1
                bad.append((p, ovl, lineno, expr, kind))
                continue
            if ovl == "main":
                action, detail = classify_main(kind, val, sym, off)
            else:
                action, detail = classify_overlay(ovl, kind, val, sym, off)
            counts[action] += 1
            by_ovl[ovl][action] += 1
            if len(samples[action]) < 12:
                samples[action].append((ovl, p.name, lineno, expr, val, detail))
    print("TOTAL", sum(counts.values()))
    for k, v in counts.most_common():
        print(f"  {k:28s} {v}")
    print("\nBAD:", len(bad))
    for b in bad[:40]:
        print("  ", b)
    print("\nSAMPLES of non-trivial actions:")
    for k in sorted(samples):
        if k in ("keep_num", "main_sym", "scratchpad"):
            continue
        print("===", k, counts[k])
        for s in samples[k][:12]:
            print("   ", s)

if __name__ == "__main__":
    main()
