"""Shared symbol / overlay address map for X5 native data conversion."""
from pathlib import Path
from collections import defaultdict
import re, json, subprocess, bisect

ROOT = Path(__file__).resolve().parents[2]
REF = ROOT / "referencias/mmx5-decomp"
IDX = json.load(open(ROOT / "private/x5-disc/archive-index.json"))
MEMBERS = IDX["overlay_archive"]["members"]

OVL_BASE = {}
OVL_SIZE = {}
OVL_ROM_START = {}
for i, m in enumerate(MEMBERS):
    OVL_BASE[i] = 0x800EE970 if i < 30 else 0x800FA000
    OVL_SIZE[i] = m["size"]
    OVL_ROM_START[i] = m["offset"]

DATA_PARTNER = {13: 12, 15: 14, 17: 16, 19: 18}
PARTNER_DATA = {v: k for k, v in DATA_PARTNER.items()}
OVL_COUNT = len(MEMBERS)
MAIN_END = 0x800EE970
MAIN_START = 0x80010000

SYM_LINE = re.compile(r"^(\S+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)$")
SYM_OVL = re.compile(r"_ovl(\d\d)\Z")

def load_raw_symbols():
    """Return {name: (addr, is_func, ovl_or_None, raw_line)} from symbols.*.txt."""
    syms = {}
    for tree in ("main", "rockx5"):
        for line in (REF / "config/us" / f"symbols.{tree}.txt").read_text().splitlines():
            s = line.strip()
            if not s or s.startswith("//"):
                continue
            m = SYM_LINE.match(s)
            if not m:
                continue
            name, addr, rest = m.group(1), int(m.group(2), 16), m.group(3)
            is_func = "type:func" in rest
            mo = SYM_OVL.search(name)
            ovl = int(mo.group(1)) if mo else None
            syms[name] = (addr, is_func, ovl, rest.strip())
    return syms

def data_file_map():
    """Return {Path: overlay_or_main} for all data .s files (non-textbin)."""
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
    out = {}
    for p in sorted((REF / "asm/us/main/data").rglob("*.s")):
        out[p] = "main"
    for p in sorted((REF / "asm/us/rockx5/data").rglob("*.s")):
        rel = p.relative_to(REF / "asm/us/rockx5/data").with_suffix("").as_posix()
        ovl = file_to_ovl.get(rel, extra.get(rel))
        if ovl is not None:
            out[p] = ovl
    return out

DATA_FILES = data_file_map()

ADDR_COMMENT2 = re.compile(r"/\*\s*[0-9A-Fa-f]+\s+([0-9A-Fa-f]{8})\b")
ADDR_COMMENT1 = re.compile(r"/\*\s*([0-9A-Fa-f]{8})\b")
INC_RE = re.compile(r"\.incbin\s+\"([^\"]+)\"")
NAME_D_OVL = re.compile(r"^D_([0-9A-Fa-f]{8})_ovl(\d\d)\Z")
NAME_FUNC_OVL = re.compile(r"^func_([0-9A-Fa-f]{8})_ovl(\d\d)\Z")
NAME_RODATA = re.compile(r"^__([0-9A-Fa-f]+)_rodatabin\Z")
LABEL_COLON = re.compile(r"^([A-Za-z_.][\w.]*):\Z")

def parse_data_labels():
    """Parse dlabel names and PS1 addresses from all non-text data .s files."""
    labels = []  # (name, addr, overlay, file)
    errors = []
    for p, ovl in DATA_FILES.items():
        txt = p.read_text(errors="replace")
        if re.search(r"^\s*\.section\s+\.text", txt, re.M):
            continue
        lines = txt.splitlines()
        i = 0
        while i < len(lines):
            m = re.match(r"^\s*dlabel\s+(\S+)", lines[i])
            if not m:
                i += 1
                continue
            name = m.group(1)
            addr = None
            j = i + 1
            while j < len(lines):
                s = lines[j].strip()
                if s.startswith("dlabel ") or s.startswith("enddlabel ") or s.startswith("nonmatching "):
                    break
                m2 = ADDR_COMMENT2.search(s)
                if m2:
                    addr = int(m2.group(1), 16)
                    break
                m1 = ADDR_COMMENT1.search(s)
                if m1:
                    addr = int(m1.group(1), 16)
                    break
                j += 1
            if addr is None:
                nm = NAME_D_OVL.match(name)
                if nm:
                    addr = int(nm.group(1), 16)
                else:
                    nm = NAME_RODATA.match(name)
                    if nm and isinstance(ovl, int):
                        addr = OVL_BASE[ovl] + (int(nm.group(1), 16) - OVL_ROM_START[ovl])
            if addr is None:
                errors.append((str(p), i + 1, name))
            else:
                labels.append((name, addr, ovl, str(p)))
            i += 1
    return labels, errors

def parse_asm_labels():
    """Parse labels from all .s files that contain .text (game asm, libs, nonmatchings)."""
    labels = []  # (name, addr, ovl, is_func, path)
    errors = []
    for p in sorted((REF / "asm/us").rglob("*.s")):
        txt = p.read_text(errors="replace")
        if not re.search(r"^\s*\.section\s+\.text", txt, re.M):
            continue
        rel = p.relative_to(REF / "asm/us").as_posix()
        ovl = "main"
        m = re.search(r"ovl(\d\d)/", rel)
        if m:
            ovl = int(m.group(1))
        pending = []  # (name, is_func)
        for lineno, line in enumerate(txt.splitlines(), 1):
            s = line.strip()
            if not s or s.startswith("/*") and "*/" not in s:
                continue
            # strip trailing comments that are just the hex dump comment lines
            m = re.match(r"^(glabel|jlabel|alabel|dlabel)\s+(\S+)", s)
            if m:
                kind, name = m.group(1), m.group(2)
                if kind in ("glabel", "jlabel", "alabel"):
                    pending.append((name, True))
                else:
                    pending.append((name, False))
                continue
            if s.startswith(("endlabel ", "enddlabel ", "nonmatching ")):
                continue
            m = LABEL_COLON.match(s)
            if m:
                pending.append((m.group(1), True))
                continue
            if s.startswith((".include", ".section", ".set", ".align", ".balign", ".p2align", ".end", ".global", ".globl")):
                continue
            # instruction or data directive line
            ma = ADDR_COMMENT2.search(s) or ADDR_COMMENT1.search(s)
            if not ma:
                continue
            addr = int(ma.group(1), 16)
            if pending:
                for name, is_func in pending:
                    labels.append((name, addr, ovl, is_func, str(p)))
                pending = []
        if pending:
            for name, is_func in pending:
                errors.append((str(p), name, "no address"))
    return labels, errors

def parse_ld_symbols():
    """Linker symbols from the split ld scripts (RODATA_START etc.)."""
    syms = {}
    ld = (REF / "build/us/rockx5/ROCK_X5.BIN.ld").read_text()
    cur = None
    for line in ld.splitlines():
        m = re.match(r"\s*\.(ovl\d+)\s+(0x[0-9A-Fa-f]+)\s*:", line)
        if m:
            cur = (int(m.group(1)[3:]), int(m.group(2), 16))
            continue
        if cur and re.match(r"\s*\.(pad|ovl)\d+\s", line):
            cur = None
        if cur:
            o, base = cur
            for kind in ("RODATA_START", "VRAM", "TEXT_START"):
                if re.match(rf"\s*ovl{o:02d}_{kind}\s*=\s*\.\s*;", line):
                    syms[f"ovl{o:02d}_{kind}"] = (base, False, o, "ld")
    return syms

def load_c_defined_names():
    obj = ROOT / "build/native/x5-gamecore/x5_gamecore.o"
    if not obj.exists():
        return set()
    nm = ROOT / "ambiente/sdk/devkitARM/bin/arm-none-eabi-nm"
    out = subprocess.check_output([str(nm), "--defined-only", str(obj)], text=True, errors="replace")
    names = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            names.add(parts[2])
    return names

class SymbolDB:
    def __init__(self):
        self.raw = load_raw_symbols()  # name -> (addr, is_func, ovl, rest)
        self.data_labels, self.label_errors = parse_data_labels()
        self.asm_labels, self.asm_errors = parse_asm_labels()
        self.ld_syms = parse_ld_symbols()
        self.c_names = load_c_defined_names()

        self.all_syms = {}       # name -> addr
        self.sym_is_func = {}    # name -> bool
        self.sym_source = {}     # name -> str
        self.label_info = {}

        # 1. raw symbols
        for name, (addr, is_func, ovl, rest) in self.raw.items():
            self.all_syms[name] = addr
            self.sym_is_func[name] = is_func or name.startswith("func_")
            self.sym_source[name] = "raw"
        # 2. data labels
        for name, addr, ovl, path in self.data_labels:
            self.label_info[name] = (addr, ovl, path)
            if name not in self.all_syms:
                self.all_syms[name] = addr
                self.sym_is_func[name] = False
                self.sym_source[name] = "data:" + Path(path).name
        # 3. asm labels
        self.asm_label_info = {}
        for name, addr, ovl, is_func, path in self.asm_labels:
            self.asm_label_info[name] = (addr, ovl, is_func, path)
            if name not in self.all_syms:
                self.all_syms[name] = addr
                self.sym_is_func[name] = is_func
                self.sym_source[name] = "asm:" + Path(path).name
        # 4. ld symbols
        for name, (addr, is_func, ovl, rest) in self.ld_syms.items():
            if name not in self.all_syms:
                self.all_syms[name] = addr
                self.sym_is_func[name] = False
                self.sym_source[name] = "ld"
        # 5. C defined names (derive addresses from *_ovlNN / func_ / D_ names)
        self.c_addr_names = {}
        for name in self.c_names:
            if name in self.all_syms:
                continue
            m = NAME_D_OVL.match(name) or NAME_FUNC_OVL.match(name)
            if m:
                addr = int(m.group(1), 16)
                ovl = int(m.group(2))
                self.all_syms[name] = addr
                self.sym_is_func[name] = name.startswith("func_")
                self.sym_source[name] = "c"
                self.c_addr_names[name] = (addr, ovl)

        # per-overlay and main indices
        self.ovl_syms = defaultdict(list)
        self.main_syms = []
        self.ovl_exact = defaultdict(lambda: defaultdict(list))
        self.main_exact = defaultdict(list)
        seen_ovl = set()
        for name, addr in self.all_syms.items():
            is_func = self.sym_is_func.get(name, False)
            mo = SYM_OVL.search(name)
            if mo:
                o = int(mo.group(1))
                if o < OVL_COUNT:
                    self.ovl_syms[o].append((addr, name, is_func))
                    self.ovl_exact[o][addr].append((name, is_func))
                    seen_ovl.add((o, addr, name))
                continue
            # main symbols only (in main address range; g_ovl_a_vram sits at MAIN_END)
            if MAIN_START <= addr <= MAIN_END:
                self.main_syms.append((addr, name, is_func))
                self.main_exact[addr].append((name, is_func))
        # data labels without _ovlNN suffix belong to the overlay file that declares them
        for name, addr, ovl, path in self.data_labels:
            if not isinstance(ovl, int) or ovl >= OVL_COUNT:
                continue
            if SYM_OVL.search(name):
                continue
            if (ovl, addr, name) in seen_ovl:
                continue
            is_func = False
            self.ovl_syms[ovl].append((addr, name, is_func))
            self.ovl_exact[ovl][addr].append((name, is_func))
            seen_ovl.add((ovl, addr, name))
        for o in self.ovl_syms:
            self.ovl_syms[o].sort(key=lambda t: (t[0], t[1]))
        self.main_syms.sort(key=lambda t: (t[0], t[1]))
        self.ovl_addrs = {o: [a for a, _, _ in v] for o, v in self.ovl_syms.items()}
        self.main_addrs = [a for a, _, _ in self.main_syms]

    def is_defined(self, name):
        return name in self.all_syms or name in self.c_names

    def main_func_at(self, addr):
        for n, f in self.main_exact.get(addr, []):
            if f:
                return n
        return None

    def main_data_at(self, addr):
        for n, f in self.main_exact.get(addr, []):
            if not f:
                return n
        return None

    def main_sym_containing(self, addr):
        i = bisect.bisect_right(self.main_addrs, addr) - 1
        if i < 0:
            return None
        a, n, f = self.main_syms[i]
        if a > addr:
            return None
        return (n, addr - a, f)

    def ovl_func_at(self, ovl, addr):
        for n, f in self.ovl_exact.get(ovl, {}).get(addr, []):
            if f:
                return n
        return None

    def ovl_data_at(self, ovl, addr):
        for n, f in self.ovl_exact.get(ovl, {}).get(addr, []):
            if not f:
                return n
        return None

    def ovl_any_at(self, ovl, addr):
        ex = self.ovl_exact.get(ovl, {}).get(addr, [])
        return ex[0][0] if ex else None

    def ovl_sym_containing(self, ovl, addr):
        if not self.ovl_contains(ovl, addr):
            return None
        lst = self.ovl_syms.get(ovl)
        if not lst:
            return None
        i = bisect.bisect_right(self.ovl_addrs[ovl], addr) - 1
        if i < 0:
            return None
        a, n, f = lst[i]
        if a > addr:
            return None
        return (n, addr - a, f)

    def ovl_contains(self, ovl, addr):
        return OVL_BASE[ovl] <= addr < OVL_BASE[ovl] + OVL_SIZE[ovl]

    def ovl_owners(self, addr):
        return [o for o in range(OVL_COUNT) if self.ovl_contains(o, addr)]

    def ovl_func_at_any(self, addr):
        out = []
        for o in self.ovl_owners(addr):
            n = self.ovl_func_at(o, addr)
            if n:
                out.append((o, n))
        return out

    def exact_any(self, addr):
        out = []
        for o, ex in self.ovl_exact.items():
            if addr in ex:
                out.append((o, ex[addr]))
        return out
