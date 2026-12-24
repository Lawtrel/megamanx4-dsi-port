#!/usr/bin/env python3
"""Generate inventory.json for the X5 asm-only function port front.

Scans referencias/mmx5-decomp (read-only), build/native/x5-gamecore/required_services.txt
and, when present, manifest.json to record which functions already have a C port.
"""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REF = ROOT / "referencias/mmx5-decomp"
ASM_US = REF / "asm/us"
OUT = Path(__file__).resolve().parent
INVENTORY = OUT / "inventory.json"
MANIFEST = OUT / "manifest.json"
REQ_FILE = ROOT / "build/native/x5-gamecore/required_services.txt"

EXCLUDED_MAIN = {"game_8005894C.s", "game_8006A2D4.s", "5C844.s"}

P1_REASONS = {
    "func_80020BF4": "g_playthrough_state_handlers[11]: boots first stage via load_stage",
    "func_800336D4": "live handler table D_800733A4[0]",
    "func_80033AA4": "live handler table D_800733A4[1]",
    "func_80033E14": "live handler table D_800733A4[2]",
    "func_80046608": "live handler table D_80076F98[0]",
    "func_800535C8": "live handler table D_8007C234[0]",
    "func_80054610": "live handler table D_8007C340[0]",
    "func_800F15AC_ovl00": "first-stage (ovl00) live object table member",
    "func_800F56D8_ovl00": "first-stage (ovl00) live object table member",
    "func_800EF424_ovl01": "stage ovl01 live object table member",
}

P3_NAMES = {
    "func_80013348": "PS1 stack-switch helper (writes  via D_800D50D8); no C/data refs",
    "func_8001336C": "PS1 stack-switch helper (restores  via D_800D50D8); no C/data refs",
    "func_8001344C": "PS1 break trap stub (break 1,6); no C/data refs",
    "func_8006C210": "PS1 BIOS jump stub (jr  with =0xB0); no C/data refs",
}

FUNC_DECL = re.compile(r"^nonmatching\s+([A-Za-z_]\w*),\s*(0x[0-9A-Fa-f]+)", re.M)
GLABEL = re.compile(r"^glabel\s+(func_\w+)", re.M)
INSN_ADDR = re.compile(r"/\*\s*[0-9A-Fa-f]+\s+([0-9A-Fa-f]{8})\s+[0-9A-Fa-f]{8}\s*\*/")


def find_asm_files():
    files = []
    for p in sorted((ASM_US / "main").glob("game_*.s")):
        if p.name not in EXCLUDED_MAIN:
            files.append(p)
    p = ASM_US / "main/5CA08.s"
    if p.exists():
        files.append(p)
    for p in sorted((ASM_US / "rockx5").rglob("*.s")):
        parts = p.relative_to(ASM_US / "rockx5").parts[:-1]
        if "data" in parts:
            continue
        if any(re.fullmatch(r"ovl\d\d", x) for x in parts) or "nonmatchings" in parts:
            files.append(p)
    seen = set()
    unique = []
    for p in files:
        r = p.resolve()
        if r not in seen:
            seen.add(r)
            unique.append(p)
    return unique


def parse_asm_file(path):
    text = path.read_text(errors="replace")
    if "glabel func_" not in text:
        return []
    sizes = {}
    for m in FUNC_DECL.finditer(text):
        sizes.setdefault(m.group(1), int(m.group(2), 16))
    labels = list(GLABEL.finditer(text))
    out = []
    for i, m in enumerate(labels):
        name = m.group(1)
        seg = text[m.end():]
        ma = INSN_ADDR.search(seg)
        if not ma:
            continue
        addr = int(ma.group(1), 16)
        size = sizes.get(name)
        if size is None and i + 1 < len(labels):
            mb = INSN_ADDR.search(text[labels[i + 1].end():])
            if mb:
                size = int(mb.group(1), 16) - addr
        out.append((name, addr, size))
    return out


def parse_data_tables():
    table_refs = {}
    for base in (ASM_US / "main/data", ASM_US / "rockx5/data"):
        for p in sorted(base.rglob("*.s")):
            rel = p.relative_to(REF).as_posix()
            cur = None
            for line in p.read_text(errors="replace").splitlines():
                s = line.strip()
                if s.startswith("dlabel "):
                    cur = s.split()[1]
                    continue
                if s.startswith("enddlabel "):
                    cur = None
                    continue
                if cur is None:
                    continue
                m = re.search(r"\.word\s+(func_\w+)", s)
                if m:
                    table_refs.setdefault(m.group(1), []).append({"table": cur, "file": rel})
    return table_refs


def parse_required_services():
    req = set()
    if not REQ_FILE.exists():
        return req
    for line in REQ_FILE.read_text().splitlines():
        parts = line.split()
        if parts:
            req.add(parts[-1])
    return req


def main():
    required = parse_required_services()
    table_refs = parse_data_tables()
    c_texts = {}
    for d in ("main", "rockx5", "shared"):
        for p in sorted((REF / "src" / d).rglob("*.c")):
            c_texts[p.relative_to(REF).as_posix()] = p.read_text(errors="replace")
    manifest_ports = {}
    if MANIFEST.exists():
        try:
            manifest = json.loads(MANIFEST.read_text())
            for entry in manifest.get("ports", []):
                symbol = entry.get("symbol") or entry.get("name")
                if symbol:
                    manifest_ports[symbol] = entry
        except Exception:
            manifest_ports = {}

    functions = []
    for path in find_asm_files():
        rel_asm = path.relative_to(ROOT).as_posix()
        rel_us = path.relative_to(ASM_US).as_posix()
        if rel_us.startswith("main/"):
            module = "main"
            overlay = None
        else:
            module = None
            overlay = None
        if module is None:
            mo = re.search(r"ovl(\d\d)", rel_us)
            if not mo:
                continue
            overlay = int(mo.group(1))
            module = "ovl%02d" % overlay
        for name, addr, size in parse_asm_file(path):
            token = re.compile(r"\b" + re.escape(name) + r"\b")
            c_refs = []
            for cf, txt in c_texts.items():
                if Path(cf).stem == name and "INCLUDE_ASM" in txt:
                    continue
                if token.search(txt):
                    c_refs.append(cf)
            refs = table_refs.get(name, [])
            tables = []
            table_files = []
            for r in refs:
                if r["table"] not in tables:
                    tables.append(r["table"])
                if r["file"] not in table_files:
                    table_files.append(r["file"])
            is_req = name in required
            if is_req:
                priority = "P0"
                reason = "listed in gamecore required_services.txt"
            elif name in P1_REASONS:
                priority = "P1"
                reason = P1_REASONS[name]
            elif name in P3_NAMES:
                priority = "P3"
                reason = P3_NAMES[name]
            elif tables or c_refs or overlay is not None:
                priority = "P2"
                bits = []
                if tables:
                    bits.append("data table " + tables[0])
                if c_refs:
                    bits.append("%d C refs" % len(c_refs))
                if overlay is not None:
                    bits.append("overlay %02d" % overlay)
                reason = "; ".join(bits)
            else:
                priority = "P3"
                reason = "no C or data references"
            port = manifest_ports.get(name)
            functions.append({
                "name": name,
                "ps1_addr": "0x%08X" % addr,
                "ps1_addr_int": addr,
                "module": module,
                "overlay": overlay,
                "asm_file": rel_asm,
                "asm_us_file": rel_us,
                "size": size,
                "size_hex": ("0x%X" % size) if size is not None else None,
                "required_service": is_req,
                "required_service_name": name if is_req else None,
                "c_refs": c_refs,
                "c_ref_count": len(c_refs),
                "data_tables": tables,
                "data_table_files": table_files,
                "priority": priority,
                "priority_reason": reason,
                "port_status": "ported" if port else "planned",
                "port_file": (port.get("file") or port.get("port")) if port else None,
                "port_test": port.get("test") if port else None,
            })

    order = {"P0": 0, "P1": 1, "P2": 2, "P3": 3}
    functions.sort(key=lambda f: (f["overlay"] is not None, f["overlay"] if f["overlay"] is not None else -1, f["ps1_addr_int"]))
    by_priority = {}
    for f in functions:
        by_priority[f["priority"]] = by_priority.get(f["priority"], 0) + 1
    inv = {
        "schema": 1,
        "generated_by": "native/x5/asm_port/gen_inventory.py",
        "reference": "referencias/mmx5-decomp",
        "source_root": "referencias/mmx5-decomp/asm/us",
        "required_services_file": "build/native/x5-gamecore/required_services.txt",
        "scope": {
            "rule": "asm-only game code: main game_*.s + 5CA08.s, rockx5 ovl*/ and nonmatchings/; LIB*, libgap*, 5C844.s, game_8005894C.s (__start), game_8006A2D4.s (SYS_OBJ/LoadImage2/...) and data labels excluded",
        },
        "summary": {
            "total": len(functions),
            "main": sum(1 for f in functions if f["overlay"] is None),
            "overlays": sum(1 for f in functions if f["overlay"] is not None),
            "required_services": sum(1 for f in functions if f["required_service"]),
            "by_priority": by_priority,
            "ported": sum(1 for f in functions if f["port_status"] == "ported"),
        },
        "functions": functions,
    }
    INVENTORY.write_text(json.dumps(inv, indent=2) + "\n")
    s = inv["summary"]
    print("inventory: %d functions (%d main, %d overlay), required=%d, ported=%d" % (
        s["total"], s["main"], s["overlays"], s["required_services"], s["ported"]))
    print("by_priority:", by_priority)


if __name__ == "__main__":
    main()
