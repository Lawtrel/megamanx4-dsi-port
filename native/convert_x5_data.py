"""Convert Mega Man X5 split data into ARM9 data objects per native module.

The converter never modifies the reference tree.  Every data directive is
placed at its original PS1 offset inside a native module image; absolute PS1
pointers are rewritten to native symbols (or to explicit dead-slot markers).
"""
from pathlib import Path
from collections import defaultdict, Counter
import json
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
REF = ROOT / "referencias/mmx5-decomp"
OUT = ROOT / "build/native/x5-data"
SDK = ROOT / "ambiente/sdk/devkitARM/bin"
AS = SDK / "arm-none-eabi-as"
NM = SDK / "arm-none-eabi-nm"
SIZE = SDK / "arm-none-eabi-size"

sys.path.insert(0, str(Path(__file__).resolve().parent / "x5"))
import x5_symbols as X
import classify_data_words as C

db = C.db

MAIN_BASE = 0x02400000
MAIN_IMAGE_SIZE = 0xDE970
MAIN_CODE_BASE = 0x024E0000
SLOT_A_BASE = 0x02600000
SLOT_B_BASE = 0x02620000
SLOT_SIZE = 0x20000
SLOT_B_SIZE = 0x10000

DATA_PARTNER = X.DATA_PARTNER
# These overlays have no split data (only a nonmatching textbin in the
# reference), so their native data image is empty and code starts at slot base.
NO_DATA_OVLS = frozenset((43, 44, 47, 48, 51))

# ---------------------------------------------------------------------------
# Parsing

ADDR_COMMENT = re.compile(r"/\*([^*]*)\*/")
HEX8 = re.compile(r"\b[0-9A-Fa-f]{8}\b")
DIRECTIVE = re.compile(r"\.(word|byte|short|space|asciz|incbin)\b(.*)$")


def comment_address(line):
    m = ADDR_COMMENT.search(line)
    if not m:
        return None
    toks = HEX8.findall(m.group(1))
    if not toks:
        return None
    return int(toks[0], 16)


def infer_label_address(name, ovl):
    m = re.match(r"D_([0-9A-Fa-f]{8})_ovl(\d\d)$", name)
    if m:
        return int(m.group(1), 16)
    m = re.match(r"__([0-9A-Fa-f]+)_rodatabin$", name)
    if m and isinstance(ovl, int):
        return X.OVL_BASE[ovl] + (int(m.group(1), 16) - X.OVL_ROM_START[ovl])
    m = re.match(r"D_([0-9A-Fa-f]{8})$", name)
    if m:
        return int(m.group(1), 16)
    return None


def decode_c_string(text):
    """Decode the quoted C string in an .asciz directive to bytes."""
    i = text.find('"')
    if i < 0:
        raise ValueError("asciz without quote: " + text)
    out = bytearray()
    i += 1
    while i < len(text):
        c = text[i]
        if c == '"':
            break
        if c != "\\":
            out.extend(c.encode("latin1"))
            i += 1
            continue
        i += 1
        if i >= len(text):
            break
        e = text[i]
        simple = {"n": 10, "r": 13, "t": 9, "0": 0, "\\": 92, '"': 34,
                  "a": 7, "b": 8, "f": 12, "v": 11, "'": 39}
        if e in simple:
            out.append(simple[e])
            i += 1
        elif e == "x":
            j = i + 1
            while j < len(text) and j < i + 3 and text[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(int(text[i + 1:j], 16) & 0xFF)
            i = j
        elif e in "01234567":
            j = i
            while j < len(text) and j < i + 3 and text[j] in "01234567":
                j += 1
            out.append(int(text[i:j], 8) & 0xFF)
            i = j
        else:
            out.append(ord(e) & 0xFF)
            i += 1
    return bytes(out)


class ParsedFile:
    def __init__(self, path, ovl):
        self.path = path
        self.ovl = ovl
        self.items = []          # (offset, size, kind, payload, file, line)
        self.labels = []         # (name, offset, file, line)
        self.errors = []
        self.textbin = False
        self._parse()

    def _parse(self):
        text = self.path.read_text(errors="replace")
        if re.search(r"^\s*\.section\s+\.text", text, re.M):
            self.textbin = True
            return
        pending = []
        cur_label = None
        for lineno, raw in enumerate(text.splitlines(), 1):
            line = raw.strip()
            if not line:
                continue
            m = re.match(r"\.section\s+(\S+)", line)
            if m:
                continue
            if line.startswith((".include", ".align", ".p2align", ".balign",
                                ".globl", ".global", ".set")):
                continue
            if line.startswith("nonmatching"):
                continue
            m = re.match(r"dlabel\s+(\S+)", line)
            if m:
                cur_label = m.group(1)
                pending.append((cur_label, lineno))
                continue
            m = re.match(r"enddlabel\s+(\S+)", line)
            if m:
                cur_label = None
                continue
            m = DIRECTIVE.search(line)
            if not m:
                continue
            kind, rest = m.group(1), m.group(2)
            rest = re.sub(r"/\*.*?\*/", "", rest).strip()
            addr = comment_address(line)
            if addr is None:
                if pending:
                    addr = infer_label_address(pending[-1][0], self.ovl)
                elif cur_label:
                    addr = infer_label_address(cur_label, self.ovl)
            if addr is None:
                self.errors.append((self.path.name, lineno, "no address", line[:80]))
                continue
            base = 0x80010000 if self.ovl == "main" else X.OVL_BASE[self.ovl]
            off = addr - base
            if off < 0:
                self.errors.append((self.path.name, lineno, "negative offset", hex(addr)))
                continue
            for name, lno in pending:
                self.labels.append((name, off, str(self.path), lno))
            pending = []
            if kind == "word":
                r = C.parse_word(line)
                if r is None:
                    self.errors.append((self.path.name, lineno, "bad word", line[:80]))
                    continue
                wkind, val, sym, woff, expr = r
                if wkind in ("unparsed", "unknown"):
                    self.errors.append((self.path.name, lineno, "unknown word", expr))
                    continue
                self.items.append((off, 4, "word", (wkind, val, sym, woff, expr),
                                   str(self.path), lineno))
            elif kind in ("byte", "short"):
                try:
                    val = int(rest.split()[0], 0)
                except Exception:
                    self.errors.append((self.path.name, lineno, "bad " + kind, rest))
                    continue
                size = 1 if kind == "byte" else 2
                self.items.append((off, size, kind, val & ((1 << (8 * size)) - 1),
                                   str(self.path), lineno))
            elif kind == "space":
                try:
                    n = int(rest.split()[0], 0)
                except Exception:
                    self.errors.append((self.path.name, lineno, "bad space", rest))
                    continue
                self.items.append((off, n, "space", None, str(self.path), lineno))
            elif kind == "asciz":
                try:
                    data = decode_c_string(rest) + b"\0"
                except Exception as exc:
                    self.errors.append((self.path.name, lineno, "bad asciz", str(exc)))
                    continue
                self.items.append((off, len(data), "bytes", data, str(self.path), lineno))
            elif kind == "incbin":
                m2 = re.search(r'"([^"]+)"', rest)
                if not m2:
                    self.errors.append((self.path.name, lineno, "bad incbin", rest))
                    continue
                inc = REF / m2.group(1)
                if not inc.is_file():
                    self.errors.append((self.path.name, lineno, "missing incbin", str(inc)))
                    continue
                data = inc.read_bytes()
                self.items.append((off, len(data), "bytes", data, str(self.path), lineno))
        for name, lno in pending:
            addr = infer_label_address(name, self.ovl)
            if addr is None:
                self.errors.append((self.path.name, lno, "label without address", name))
                continue
            base = 0x80010000 if self.ovl == "main" else X.OVL_BASE[self.ovl]
            self.labels.append((name, addr - base, str(self.path), lno))


def parse_all():
    cache = {}
    for path, ovl in X.DATA_FILES.items():
        pf = ParsedFile(path, ovl)
        if not pf.textbin:
            cache[path] = pf
    return cache


# ---------------------------------------------------------------------------
# Word resolution

DEAD = "x5_dead_data"
NOOP = "x5_noop_handler"
B_DISPATCH = {}


def is_local_code_label(name):
    return name.startswith(".L")


def exact_symbol_is_dead(name):
    return is_local_code_label(name)


def resolve_word(item, ovl, module_key):
    wkind, val, sym, off, expr = item
    if wkind == "sym" and is_local_code_label(sym):
        return "0", "local_label"
    if val in (0x80010001, 0x80010002):
        return "0x%08X" % val, "bit_pattern"
    # Raw numeric words in the animation tables can numerically equal the
    # start of the main data image (0x80010004).  They are frame/stride data,
    # not pointers; keep their original value.
    if wkind == "raw" and val == 0x80010004:
        return "0x%08X" % val, "bit_pattern"
    if val == 0x80030200:
        # ovl00 D_800FAC90 / ovl01 D_800FCC1C byte tables; not pointers
        # (config/us/shift/not_pointers.txt).
        return "0x%08X" % val, "bit_pattern"
    if val == 0x80041514:
        # ovl07 byte run at 800FFD7C; not a pointer (not_pointers.txt).
        return "0x%08X" % val, "bit_pattern"
    if expr == "D_80010004 + 0x1":
        return "D_80010004 + 1", "main_sym_plus"
    if ovl == "main":
        action, detail = C.classify_main(wkind, val, sym, off)
    else:
        action, detail = C.classify_overlay(ovl, wkind, val, sym, off)
    if action == "main_sym" or (isinstance(action, str) and action.endswith("_exact")):
        target = detail
        if exact_symbol_is_dead(target):
            return "0", "local_label"
        return target, action
    if action == "main_sym_plus":
        name, delta, is_func = detail
        if is_local_code_label(name):
            return "0", "local_label"
        if is_func:
            return NOOP, "dead_func_mid"
        return "%s + 0x%X" % (name, delta), action
    if action == "ctx_data_plus":
        name, delta, ctx = detail
        if is_local_code_label(name):
            return "0", "local_label"
        return "%s + 0x%X" % (name, delta), action
    if action == "dead_func_mid":
        return NOOP, action
    if action in ("dead_other_func", "b_dead", "b_dispatch_missing"):
        if action == "b_dead":
            funcs = db.ovl_func_at_any(val)
            return (NOOP if funcs else DEAD), action
        return NOOP, action
    if action == "dead_other_data":
        return DEAD, action
    if action == "b_dispatch":
        so, tsym = detail
        name = "x5_b_dispatch_ovl%02d_%08X" % (so, val)
        B_DISPATCH[name] = (so, tsym, val)
        return name, action
    if action == "ovl_sym_func":
        so, tsym = detail
        if exact_symbol_is_dead(tsym):
            return "0", "local_label"
        return tsym, action
    if action == "ovl_sym_data":
        so, tsym = detail
        return tsym, action
    if action == "ovl_raw":
        if val == 0x800EEBB8:
            return "func_800EEBB8_ovl21", action
        if val == 0x800F2E38:
            return "x5_dispatch_800F2E38", action
        if val == 0x800F33A8:
            return "func_800F33A8_ovl06", action
        if val == 0x800EEA88:
            return "func_800EEA88_ovl07", action
        if val == 0x800EECC0:
            return "x5_dispatch_800EECC0", action
        funcs = db.ovl_func_at_any(val)
        if len(funcs) == 1:
            return funcs[0][1], action
        if funcs:
            name = "x5_dispatch_%08X" % val
            B_DISPATCH.setdefault(name, ("multi", funcs, val))
            return name, action
        return DEAD, action
    if action == "scratchpad":
        return "x5_scratchpad + 0x%X" % detail, action
    if action == "highram":
        return "x5_highram + 0x%X" % detail, action
    if action == "keep_num":
        return "0x%08X" % (detail & 0xFFFFFFFF), action
    if action in ("main_unknown", "ovl_unknown", "outside_unknown") or action.endswith("_unknown"):
        return "0", action
    return "0", action

# ---------------------------------------------------------------------------
# Module plans

def object_map():
    objroot = ROOT / "build/native/x5-gamecore/obj"
    out = defaultdict(list)
    for p in sorted(objroot.rglob("*.o")):
        rel = p.relative_to(objroot).as_posix()
        m = re.match(r"main__(.+)\.o$", rel)
        if m:
            out["main"].append(p)
            continue
        m = re.match(r"rockx5__(ovl\d\d)__(.+)\.o$", rel)
        if m:
            out[int(m.group(1)[3:])].append(p)
    return out


def make_plans(parsed):
    objs = object_map()
    plans = []
    plans.append({
        "key": "main", "slot": "main", "ovl": None,
        "base": MAIN_BASE, "image_size": MAIN_IMAGE_SIZE,
        "code_base": MAIN_CODE_BASE,
        "sources": [(p, "main") for p, pf in parsed.items() if pf.ovl == "main"],
        "code_objects": objs["main"],
        "merged_partner": None,
    })
    for ovl in range(X.OVL_COUNT):
        if ovl in DATA_PARTNER:
            partner = DATA_PARTNER[ovl]
            sources = [(p, ovl) for p, pf in parsed.items() if pf.ovl == ovl]
            sources += [(p, partner) for p, pf in parsed.items() if pf.ovl == partner]
            plans.append({
                "key": "ovl%02d" % ovl, "slot": "A" if ovl < 30 else "B",
                "ovl": ovl, "base": SLOT_A_BASE if ovl < 30 else SLOT_B_BASE,
                "image_size": X.OVL_SIZE[partner],
                "code_base": (SLOT_A_BASE if ovl < 30 else SLOT_B_BASE) + X.OVL_SIZE[partner],
                "sources": sources,
                "code_objects": objs[partner],
                "merged_partner": partner,
            })
            continue
        if ovl in DATA_PARTNER.values():
            sources = [(p, ovl) for p, pf in parsed.items() if pf.ovl == ovl]
            plans.append({
                "key": "ovl%02d" % ovl, "slot": "A",
                "ovl": ovl, "base": SLOT_A_BASE,
                "image_size": X.OVL_SIZE[ovl],
                "code_base": (SLOT_A_BASE if ovl < 30 else SLOT_B_BASE) + X.OVL_SIZE[ovl],
                "sources": sources,
                "code_objects": objs[ovl],
                "merged_partner": None,
            })
            continue
        if ovl in NO_DATA_OVLS:
            base = SLOT_A_BASE if ovl < 30 else SLOT_B_BASE
            plans.append({
                "key": "ovl%02d" % ovl, "slot": "A" if ovl < 30 else "B",
                "ovl": ovl, "base": base,
                "image_size": 0,
                "code_base": base,
                "sources": [],
                "code_objects": objs[ovl],
                "merged_partner": None,
            })
            continue
        sources = [(p, ovl) for p, pf in parsed.items() if pf.ovl == ovl]
        plans.append({
            "key": "ovl%02d" % ovl, "slot": "A" if ovl < 30 else "B",
            "ovl": ovl, "base": SLOT_A_BASE if ovl < 30 else SLOT_B_BASE,
            "image_size": X.OVL_SIZE[ovl],
            "code_base": None,
            "sources": sources,
            "code_objects": objs[ovl],
            "merged_partner": None,
        })
    return plans


# ---------------------------------------------------------------------------
# Assembly generation

def build_module(plan, parsed):
    base = plan["base"]
    image_size = plan["image_size"]
    merged_partner = plan["merged_partner"]
    overlay_cut = 0x540 if merged_partner is not None else None
    segments = {}
    labels = defaultdict(list)
    aliases = []
    actions = Counter()
    externals = Counter()
    errors = []
    pointer_offsets = []
    segment_list = []

    def add_segment(off, size, kind, payload, file, line):
        if off < 0 or off + size > image_size:
            errors.append((file, line, "segment outside image", off, size))
            return
        old = segments.get(off)
        if old is not None:
            if old[0] == size and old[2] == payload:
                return
            errors.append((file, line, "overlap", off, old[0], size))
            return
        segments[off] = (size, kind, payload, file, line)

    def add_label(name, off, file, line):
        if off < 0 or off > image_size:
            errors.append((file, line, "label outside image", name, off))
            return
        if name not in labels[off]:
            labels[off].append(name)

    for path, src_ovl in plan["sources"]:
        pf = parsed.get(path)
        if pf is None:
            continue
        for off, size, kind, payload, file, line in pf.items:
            if merged_partner is not None:
                if src_ovl == merged_partner and off < overlay_cut:
                    continue
                if src_ovl == plan["ovl"] and off >= overlay_cut:
                    errors.append((file, line, "data overlay beyond cut", off))
                    continue
            add_segment(off, size, kind, payload, file, line)
        for name, off, file, line in pf.labels:
            if name in db.c_names:
                continue
            if re.match(r"ovl\d\d_(RODATA_START|TEXT_START|VRAM)$", name):
                continue
            if name == "g_ovl_a_vram":
                continue
            if merged_partner is not None:
                if src_ovl == merged_partner and off < overlay_cut:
                    aliases.append((name, None, off, file, line))
                    continue
                if src_ovl == plan["ovl"] and off >= overlay_cut:
                    errors.append((file, line, "data overlay label beyond cut", name, off))
                    continue
            add_label(name, off, file, line)

    # Resolve aliases against data-overlay labels now that all labels are known.
    fixed_aliases = []
    for name, target, off, file, line in aliases:
        if target is None:
            for cand in labels.get(off, []):
                if cand.endswith("_ovl%02d" % plan["ovl"]):
                    target = cand
                    break
        if target is None:
            target = "D_800EE970_ovl%02d + 0x%X" % (plan["ovl"], off)
        fixed_aliases.append((name, target, off, file, line))
    aliases = fixed_aliases

    # Split .space segments if a label falls inside them.
    for off in sorted(labels):
        if off in segments:
            continue
        for soff in list(segments):
            size, kind, payload, file, line = segments[soff]
            if soff < off < soff + size:
                if kind == "space":
                    del segments[soff]
                    segments[soff] = (off - soff, "space", None, file, line)
                    segments[off] = (size - (off - soff), "space", None, file, line)
                    break
                errors.append((file, line, "label inside non-space segment", off, kind))
                break

    lines = []
    lines.append('/* Generated by native/convert_x5_data.py -- do not edit. */')
    lines.append('.section .x5data_%s,"aw",%%progbits' % plan["key"])
    lines.append('.p2align 2')
    pos = 0
    for off in sorted(set(segments) | set(labels)):
        if off < pos:
            errors.append(("merge", 0, "backwards", off, pos))
            continue
        if off > pos:
            lines.append('    .space 0x%X' % (off - pos))
            pos = off
        for name in labels.get(off, []):
            lines.append('    .global %s' % name)
            lines.append('    .type %s, %%object' % name)
            lines.append('%s:' % name)
        seg = segments.get(off)
        if seg is None:
            continue
        size, kind, payload, file, line = seg
        if kind == "word":
            src_ovl = plan["ovl"] if plan["ovl"] is not None else "main"
            # For merged modules the source overlay of the word matters for
            # classification; it is stored per item, so recover it from file.
            for p, o in plan["sources"]:
                if str(p) == file:
                    src_ovl = o
                    break
            expr, action = resolve_word(payload, src_ovl, plan["key"])
            actions[action] += 1
            if action != "keep_num":
                pointer_offsets.append(off)
            if expr not in ("0", DEAD, NOOP) and re.match(r"^[A-Za-z_.][\w.]*", expr):
                externals[expr.split()[0]] += 1
            lines.append('    .word %s' % expr)
        elif kind in ("byte", "short"):
            lines.append('    .%s 0x%X' % (kind, payload))
        elif kind == "space":
            lines.append('    .space 0x%X' % size)
        elif kind == "bytes":
            for i in range(0, len(payload), 16):
                chunk = payload[i:i + 16]
                lines.append('    .byte ' + ",".join("0x%02X" % b for b in chunk))
        else:
            errors.append((file, line, "unknown kind", kind))
        pos = off + size
    if pos < image_size:
        lines.append('    .space 0x%X' % (image_size - pos))
    elif pos > image_size:
        errors.append(("merge", 0, "image overflow", pos, image_size))

    segment_list = [{"offset": so, "size": segments[so][0], "kind": segments[so][1]}
                    for so in sorted(segments)]

    for name, target, off, file, line in aliases:
        if name in db.c_names:
            continue
        lines.append('    .global %s' % name)
        lines.append('    .set %s, %s' % (name, target))
    lines.append('')

    manifest = {
        "module": plan["key"],
        "slot": plan["slot"],
        "ovl": plan["ovl"],
        "base": base,
        "image_size": image_size,
        "code_base": plan["code_base"],
        "merged_partner": merged_partner,
        "labels": {name: off for off, names in labels.items() for name in names},
        "aliases": [[name, target, off] for name, target, off, _, _ in aliases],
        "actions": dict(actions),
        "externals": dict(externals),
        "segments": segment_list,
        "pointer_offsets": sorted(set(pointer_offsets)),
        "errors": errors,
    }
    return lines, manifest


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    parsed = parse_all()
    perr = []
    for pf in parsed.values():
        perr.extend(pf.errors)
    if perr:
        print("PARSE ERRORS:", len(perr))
        for e in perr[:30]:
            print("  ", e)
    plans = make_plans(parsed)
    all_errors = []
    manifests = {}
    for plan in plans:
        if plan["image_size"] == 0:
            asm = OUT / ("x5data_%s.s" % plan["key"])
            obj = OUT / ("x5data_%s.o" % plan["key"])
            for stale in (asm, obj):
                if stale.exists():
                    stale.unlink()
            manifests[plan["key"]] = {
                "module": plan["key"], "slot": plan["slot"], "ovl": plan["ovl"],
                "base": plan["base"], "image_size": 0,
                "code_base": plan["code_base"], "merged_partner": None,
                "labels": {}, "aliases": [], "actions": {}, "externals": {},
                "segments": [], "pointer_offsets": [], "errors": [],
            }
            print("%-8s image=0x000000 C-only (no data object)" % plan["key"])
            continue
        lines, manifest = build_module(plan, parsed)
        asm = OUT / ("x5data_%s.s" % plan["key"])
        asm.write_text("\n".join(lines) + "\n")
        manifests[plan["key"]] = manifest
        all_errors.extend((plan["key"],) + tuple(e) for e in manifest["errors"])
        print("%-8s image=0x%06X labels=%4d aliases=%3d actions=%s" % (
            plan["key"], plan["image_size"], len(manifest["labels"]),
            len(manifest["aliases"]), manifest["actions"]))
    (OUT / "manifests.json").write_text(json.dumps(manifests, indent=1) + "\n")
    if all_errors:
        print("MODULE ERRORS:", len(all_errors))
        for e in all_errors[:40]:
            print("  ", e)
    failures = []
    for plan in plans:
        if plan["image_size"] == 0:
            continue
        asm = OUT / ("x5data_%s.s" % plan["key"])
        obj = OUT / ("x5data_%s.o" % plan["key"])
        p = subprocess.run([str(AS), "-mcpu=arm946e-s", "-mthumb", "-o", str(obj), str(asm)],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if p.returncode:
            failures.append((plan["key"], p.stdout[-3000:]))
            print("AS FAIL", plan["key"])
        else:
            out = subprocess.check_output([str(SIZE), str(obj)], text=True).splitlines()[1].split()
            print("AS  %-8s text=%-7s data=%-7s bss=%s" % (plan["key"], out[0], out[1], out[2]))
    if failures:
        for key, log in failures:
            print("=== " + key + "\n" + log)
        raise SystemExit(1)
    (OUT / "b_dispatch.json").write_text(json.dumps(
        {k: v for k, v in sorted(B_DISPATCH.items())}, indent=1) + "\n")
    print("OK", len(plans), "modules")


if __name__ == "__main__":
    main()
