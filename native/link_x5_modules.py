#!/usr/bin/env python3
"""Link the native X5 modules (main + 59 overlays) for the DSi port.

Two-pass linker:
  pass 0: main with placeholder overlay addresses, then each overlay with the
          real main symbols and placeholder sibling overlay symbols.
  pass 1: relink everything with the pass-0 symbol values.
  repeat until the module symbol values stop changing (normally one pass).

The PS1 absolute addresses are remapped by the linker scripts:
  main data image 0x02400000..+0xDE970, main code 0x024E0000
  slot A overlays 0x02600000, slot B overlays 0x02620000 (configurable).
"""
import argparse
import collections
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OBJ = ROOT / "build/native/x5-gamecore/obj"
DATA = ROOT / "build/native/x5-data"
OUT = ROOT / "build/native/x5-link"
STUBS = OUT / "stubs"
SDK = ROOT / "ambiente/sdk/devkitARM/bin"
LD = SDK / "arm-none-eabi-ld"
AS = SDK / "arm-none-eabi-as"
CC = SDK / "arm-none-eabi-gcc"
READELF = SDK / "arm-none-eabi-readelf"
NM = SDK / "arm-none-eabi-nm"
OBJCOPY = SDK / "arm-none-eabi-objcopy"
LIBGCC = ROOT / "ambiente/sdk/devkitARM/lib/gcc/arm-none-eabi/16.1.0/libgcc.a"
STUB_OBJS = [STUBS / "x5_stubs.o", STUBS / "x5_dispatch.o", STUBS / "x5_runtime.o"]

MAIN_BASE = 0x02400000
MAIN_IMAGE = 0xDE970
MAIN_CODE = 0x024E0000
SLOT_A_BASE = 0x02600000
SLOT_B_BASE = 0x02620000
SLOT_B_LIMIT = 0x02640000
# ARM code for overlays is linked/copied outside the 128 KiB slot windows so
# the RAM right after an overlay image (used by the game as BSS/scratch, e.g.
# D_800F4918_ovl02[0x200]) can never overlap code.  Only one overlay from each
# slot is resident at a time, so all slot-A overlays share SLOT_A_CODE and all
# slot-B overlays share SLOT_B_CODE.
SLOT_A_CODE = 0x02D00000
SLOT_B_CODE = 0x02D20000
CODE_SLOT_SIZE = 0x20000
RAM_END = 0x03000000
MERGE = {13: 12, 15: 14, 17: 16, 19: 18}
LIBGCC_RE = re.compile(r"^(__aeabi_|__gnu_thumb1_)")

def load_libgcc_symbols():
    out = run([NM, "-g", "--defined-only", LIBGCC]).stdout
    syms = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1].isalpha():
            try:
                int(parts[0], 16)
            except ValueError:
                continue
            syms.add(parts[2])
    return syms




def run(cmd, check=True):
    p = subprocess.run([str(c) for c in cmd], text=True, capture_output=True)
    if check and p.returncode != 0:
        print("COMMAND FAILED:", " ".join(str(c) for c in cmd[:8]), "...")
        print(p.stdout)
        print(p.stderr, file=sys.stderr)
        raise SystemExit(1)
    return p

LIBGCC_SYMS = load_libgcc_symbols()

def read_symbols(path):
    """Return {name: value} for defined global symbols (raw st_value)."""
    out = run([READELF, "-sW", path]).stdout
    syms = {}
    rx = re.compile(r"^\s*\d+:\s+([0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+|\d+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*(.*)$")
    for line in out.splitlines():
        m = rx.match(line)
        if not m:
            continue
        val, size, typ, bind, vis, ndx, name = m.groups()
        name = name.strip()
        if not name or name.startswith("$") or ndx == "UND":
            continue
        if bind not in ("GLOBAL", "WEAK"):
            continue
        syms[name] = int(val, 16)
    return syms


def read_undef_symbols(path):
    """Return undefined global symbol names referenced by an object/ELF."""
    out = run([READELF, "-sW", path]).stdout
    names = set()
    rx = re.compile(r"^\s*\d+:\s+[0-9a-fA-F]+\s+(?:0x[0-9a-fA-F]+|\d+)\s+\S+\s+(\S+)\s+(\S+)\s+(\S+)\s*(.*)$")
    for line in out.splitlines():
        m = rx.match(line)
        if not m:
            continue
        bind, vis, ndx, name = m.groups()
        name = name.strip()
        if ndx == "UND" and name and bind in ("GLOBAL", "WEAK"):
            names.add(name)
    return names


def section_info(path):
    """Return {section: (addr, offset, size, flags)} from readelf -SW."""
    out = run([READELF, "-SW", path]).stdout
    secs = {}
    rx = re.compile(r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+(\S+)\s+(.*)$")
    for line in out.splitlines():
        m = rx.match(line)
        if not m:
            continue
        name, typ, addr, off, size, flags, rest = m.groups()
        secs[name] = (int(addr, 16), int(off, 16), int(size, 16), flags)
    return secs


def mod_of(path):
    n = Path(path).name
    if n.startswith("main__") or n.startswith("x5data_main"):
        return "main"
    m = re.match(r"rockx5__(ovl\d\d)__", n) or re.match(r"x5data_(ovl\d\d)", n)
    return m.group(1) if m else None


def refresh_inventory():
    """Regenerate all_defined.txt/all_undef.txt from the current object files."""
    inv = OUT / "inv"
    inv.mkdir(parents=True, exist_ok=True)
    objs = sorted(OBJ.glob("*.o")) + sorted(DATA.glob("*.o"))
    defined = []
    undef = []
    for start in range(0, len(objs), 200):
        chunk = [str(o) for o in objs[start:start + 200]]
        p = subprocess.run([str(NM), "-A", "--defined-only", *chunk],
                           text=True, capture_output=True)
        if p.returncode != 0:
            print("nm defined failed:", p.stderr[:500])
            raise SystemExit(1)
        defined.append(p.stdout)
        p = subprocess.run([str(NM), "-A", "-u", *chunk],
                           text=True, capture_output=True)
        if p.returncode != 0:
            print("nm undef failed:", p.stderr[:500])
            raise SystemExit(1)
        undef.append(p.stdout)
    (inv / "all_defined.txt").write_text("".join(defined))
    (inv / "all_undef.txt").write_text("".join(undef))


def parse_inventory():
    defs = collections.defaultdict(list)
    for line in (OUT / "inv/all_defined.txt").read_text(errors="replace").splitlines():
        m = re.match(r"^(.*?\.o):([0-9a-fA-F]+)\s+([A-Za-z])\s+(\S+)$", line.rstrip())
        if not m:
            continue
        path, val, typ, name = m.groups()
        mod = mod_of(path)
        if mod:
            defs[name].append({"mod": mod, "off": int(val, 16), "type": typ})
    undef = set()
    mod_undef = collections.defaultdict(set)
    for line in (OUT / "inv/all_undef.txt").read_text(errors="replace").splitlines():
        m = re.match(r"^(.*?\.o):\s+U\s+(\S+)$", line.rstrip())
        if m:
            undef.add(m.group(2))
            mod = mod_of(m.group(1))
            if mod:
                mod_undef[mod].add(m.group(2))
    return defs, undef, mod_undef


def is_data_symbol(name):
    return (name.startswith(("D_", "g_", "jtbl_")) or "_OBJ_" in name)


def resolve_in_image_data(name, plans):
    """Resolve a missing data label that lives inside a module data image."""
    m = re.match(r"^(?:D_|jtbl_)([0-9A-Fa-f]{6,8})(?:_(ovl\d\d))?$", name)
    if not m:
        return None
    addr = int(m.group(1), 16)
    ovl = m.group(2)
    if ovl and ovl in plans:
        p = plans[ovl]
        off = addr - 0x800EE970
        if 0 <= off < p["image"]:
            return p["base"] + off
        return None
    if 0x80010000 <= addr < 0x80010000 + MAIN_IMAGE:
        return MAIN_BASE + (addr - 0x80010000)
    return None


def write_and_assemble(name, text):
    """Write an assembly source under build/native/x5-link/stubs and assemble it."""
    d = OUT / "stubs"
    d.mkdir(parents=True, exist_ok=True)
    src = d / (name + ".s")
    obj = d / (name + ".o")
    if not src.exists() or src.read_text() != text:
        src.write_text(text)
        run([AS, "-mthumb", "-o", obj, src])
    elif not obj.exists() or obj.stat().st_mtime < src.stat().st_mtime:
        run([AS, "-mthumb", "-o", obj, src])
    return obj


def ensure_stub_objects():
    """Build the hand-written runtime/stub objects used by the main module."""
    d = OUT / "stubs"
    d.mkdir(parents=True, exist_ok=True)
    for name in ("x5_stubs", "x5_dispatch"):
        src = ROOT / "native/x5/stubs" / (name + ".s")
        obj = d / (name + ".o")
        if not obj.exists() or obj.stat().st_mtime < src.stat().st_mtime:
            run([AS, "-mthumb", "-o", obj, src])
    src = ROOT / "native/x5/stubs/x5_runtime.c"
    obj = d / "x5_runtime.o"
    deps = [src, ROOT / "build/native/x5-gamecore/include/addr.h"]
    newest = max(x.stat().st_mtime for x in deps)
    if not obj.exists() or obj.stat().st_mtime < newest:
        run([CC, "-std=gnu11", "-Os", "-mcpu=arm946e-s", "-mthumb",
             "-mthumb-interwork", "-mfloat-abi=soft", "-fno-strict-aliasing",
             "-ffunction-sections", "-fdata-sections",
             "-I" + str(ROOT / "build/native/x5-gamecore/include"),
             "-I" + str(ROOT / "referencias/mmx5-decomp/include"),
             "-c", src, "-o", obj])


def build_autostubs(missing, stub_syms, dsi=False):
    """Emit a real Thumb function for every unresolved function symbol.

    Default (harness) profile: 4-byte stubs patched to SVC traps by emulator.py.
    DSi profile: 16-byte indirect Thumb thunks (push r4/ldr/mov r12/pop/bx r12)
    native runtime to the C service / b_dispatch target address.
    """
    lines = ["/* Generated by native/link_x5_modules.py. */",
             ".syntax unified", ".thumb",
             ".section .text.x5_autostubs,\"ax\",%progbits", ".p2align 2", ""]
    funcs = []
    for name in sorted(missing):
        if name in stub_syms or LIBGCC_RE.match(name) or name in LIBGCC_SYMS:
            continue
        if name in ("g_ovl_a_vram", "g_ovl_b_vram"):
            continue
        if is_data_symbol(name) or name.endswith(("_RODATA_START", "_TEXT_START")):
            continue
        funcs.append(name)
        if dsi:
            lbl = ".Lx5tgt_%s" % name
            lines += [".global %s" % name,
                      ".type %s, %%function" % name,
                      ".thumb_func", "%s:" % name,
                      "    push {r4}",
                      "    ldr r4, %s" % lbl,
                      "    mov r12, r4",
                      "    pop {r4}",
                      "    bx r12",
                      "    .p2align 2",
                      "%s:" % lbl,
                      "    .word 0",
                      ".size %s, . - %s" % (name, name), ""]
        else:
            lines += [".global %s" % name,
                      ".type %s, %%function" % name,
                      ".thumb_func", "%s:" % name,
                      "    movs r0, #0", "    bx lr",
                      ".size %s, . - %s" % (name, name), ""]
    obj = write_and_assemble("x5_autostubs", "\n".join(lines) + "\n")
    return obj, funcs


def build_symprov(key, undef_names, defined_names, values):
    """Emit typed ABS symbols for cross-module references.

    GNU ld only knows a symbol is a Thumb function when the symbol table says
    so.  Without this, calls from one module to another go through broken
    Thumb->ARM veneers.  Mark odd values as Thumb functions and even values as
    objects; only symbols this module actually references are emitted.
    """
    lines = ["/* Generated by native/link_x5_modules.py. */",
             ".syntax unified", ".thumb", ""]
    count = 0
    for name in sorted(undef_names):
        if name in defined_names or LIBGCC_RE.match(name) or name in LIBGCC_SYMS:
            continue
        if name.endswith(("_RODATA_START", "_TEXT_START")):
            continue
        v = values.get(name)
        if isinstance(v, str):
            v = values.get(v)
        if not isinstance(v, int):
            continue
        if v & 1:
            lines += [".global %s" % name,
                      ".type %s, %%function" % name,
                      ".thumb_func",
                      ".set %s, 0x%08X" % (name, v)]
        else:
            lines += [".global %s" % name,
                      ".type %s, %%object" % name,
                      ".set %s, 0x%08X" % (name, v)]
        count += 1
    obj = write_and_assemble("symprov_%s" % key, "\n".join(lines) + "\n")
    return obj, count


def choose_def(name, items):
    m = re.search(r"_ovl(\d\d)$", name)
    if m:
        want = "ovl" + m.group(1)
        for it in items:
            if it["mod"] == want:
                return it
    for it in items:
        if it["mod"] == "main":
            return it
    return items[0]


def plan_modules(manifests, slot_b):
    plans = {}
    plans["main"] = {
        "key": "main", "ovl": None, "slot": "main", "base": MAIN_BASE,
        "image": MAIN_IMAGE, "ps1_image": MAIN_IMAGE, "code": MAIN_CODE,
        "merged_partner": None,
        "data_obj": DATA / "x5data_main.o",
        "c_objs": sorted(OBJ.glob("main__*.o")),
        "extra_objs": list(STUB_OBJS),
    }
    for ovl in range(59):
        key = "ovl%02d" % ovl
        d = manifests[key]
        data_obj = DATA / ("x5data_%s.o" % key)
        image = d["image_size"] if data_obj.exists() else 0
        base = SLOT_A_BASE if ovl < 30 else slot_b
        code = SLOT_A_CODE if ovl < 30 else SLOT_B_CODE
        if ovl in MERGE:
            partner = MERGE[ovl]
            c_objs = sorted(OBJ.glob("rockx5__ovl%02d__*.o" % partner))
        else:
            c_objs = sorted(OBJ.glob("rockx5__ovl%02d__*.o" % ovl))
        plans[key] = {
            "key": key, "ovl": ovl, "slot": "A" if ovl < 30 else "B",
            "base": base, "image": image, "ps1_image": d["image_size"],
            "code": code, "merged_partner": d.get("merged_partner"),
            "data_obj": data_obj if data_obj.exists() else None,
            "c_objs": c_objs, "extra_objs": [],
        }
    return plans


def build_static(plans, manifests, defs, undef):
    """Placeholder values for pass 0 (overlay symbols + stubs + specials)."""
    vals = {}
    for name, items in defs.items():
        it = choose_def(name, items)
        mod = it["mod"]
        if mod == "main":
            continue
        p = plans[mod]
        labels = manifests[mod]["labels"]
        if name in labels:
            v = p["base"] + labels[name]
        elif it["type"] in "Tt":
            v = (p["code"] + 0x100) | 1
        else:
            v = p["base"] + 0x100
        vals[name] = v
    for key, p in plans.items():
        if key == "main":
            continue
        vals["%s_RODATA_START" % key] = p["base"]
        vals["%s_TEXT_START" % key] = p["code"]
    vals["g_ovl_a_vram"] = SLOT_A_BASE
    vals["g_ovl_b_vram"] = plans["ovl30"]["base"] if "ovl30" in plans else SLOT_B_BASE
    for name in sorted(undef):
        if LIBGCC_RE.match(name) or name in vals:
            continue
        if name == "g_ovl_a_vram" or name == "g_ovl_b_vram":
            continue
        if name.startswith("x5_b_dispatch_"):
            vals[name] = "x5_stub_func"
        elif name in ("x5_noop_handler", "x5_stub_func", "x5_dead_data",
                      "x5_scratchpad", "x5_highram", "x5_lowram",
                      "x5_lowmem", "x5_tcb",
                      "x5_slot_a_id", "x5_slot_b_id"):
            continue
        elif is_data_symbol(name):
            v = resolve_in_image_data(name, plans)
            vals[name] = v if v is not None else "x5_dead_data"
        else:
            vals[name] = "x5_stub_func"
    return vals


def write_globals(path, values, exclude=()):
    exclude = set(exclude)
    lines = ["/* Generated by native/link_x5_modules.py. */"]
    for name in sorted(values):
        if name in exclude:
            continue
        v = values[name]
        if isinstance(v, int):
            lines.append("PROVIDE(%s = 0x%08X);" % (name, v))
        else:
            lines.append("PROVIDE(%s = %s);" % (name, v))
    path.write_text("\n".join(lines) + "\n")


def module_ld(path, p, manifests):
    key = p["key"]
    base = p["base"]
    image = p["image"]
    code = p["code"]
    text_keep = ("KEEP(*(.text .text.*)) KEEP(*(.glue_7)) "
                 "KEEP(*(.glue_7t)) KEEP(*(.v4_bx))")
    lines = ["/* Generated by native/link_x5_modules.py for %s. */" % key]
    lines.append("SECTIONS")
    lines.append("{")
    lines.append("  . = 0x%08X;" % base)
    if p["data_obj"] is not None and image > 0:
        sec = ".x5data_%s" % key
        lines.append("  %s : { %s_RODATA_START = .; KEEP(*(%s)) }" % (sec, key, sec))
    else:
        lines.append("  %s_RODATA_START = 0x%08X;" % (key, base))
    lines.append("  . = 0x%08X;" % code)
    lines.append("  .text : { %s_TEXT_START = .; %s }" % (key, text_keep))
    lines.append("  .rodata : { *(.rodata .rodata.*) }")
    lines.append("  .data : { *(.data .data.*) }")
    lines.append("  .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }")
    if key == "main":
        lines.append("  . = 0x02800000;")
        lines.append("  .x5arena_lowram (NOLOAD) : { KEEP(*(.x5arena_lowram)) }")
        lines.append("  . = 0x028F0000;")
        lines.append("  .x5arena_highram (NOLOAD) : { KEEP(*(.x5arena_highram)) }")
        lines.append("  . = 0x02900000;")
        lines.append("  .x5arena_scratchpad (NOLOAD) : { KEEP(*(.x5arena_scratchpad)) }")
        lines.append("  . = 0x02901000;")
        lines.append("  .x5arena_tcb (NOLOAD) : { KEEP(*(.x5arena_tcb)) }")
    lines.append("  /DISCARD/ : { *(.comment) *(.ARM.attributes) *(.note*) }")
    lines.append("}")
    path.write_text("\n".join(lines) + "\n")


def link_module(p, globals_path, out_elf, symprov_obj=None, verbose=False):
    module_ld_path = OUT / ("%s.ld" % p["key"])
    module_ld(module_ld_path, p, None)
    objs = [p["data_obj"]] if p["data_obj"] is not None else []
    objs += p["c_objs"]
    objs += p["extra_objs"]
    if symprov_obj is not None:
        objs.append(symprov_obj)
    cmd = [LD, "-T", module_ld_path, "-T", globals_path, "-e", "0",
           "--no-undefined", "-o", out_elf] + objs + [LIBGCC]
    if verbose:
        print("  link", p["key"], "objs", len(objs))
    run(cmd)
    return out_elf


def add_symbol(gv, origins, conflicts, name, val, mod):
    if name in LIBGCC_SYMS or LIBGCC_RE.match(name):
        return
    if name not in gv:
        gv[name] = val
        origins[name] = mod
        return
    if gv[name] == val:
        return
    want = None
    m = re.search(r"_ovl(\d\d)$", name)
    if m:
        want = "ovl" + m.group(1)
    if want and mod == want:
        gv[name] = val
        origins[name] = mod
    elif want and origins.get(name) == want:
        return
    else:
        conflicts.append((name, gv[name], val, origins.get(name), mod))


def build_global_values(static, main_syms, ovl_syms, plans, manifests, bdispatch, undef, mod_defs=None):
    gv = {}
    origins = {}
    conflicts = []
    for name, v in main_syms.items():
        if mod_defs is not None and name not in mod_defs.get("main", ()):
            continue
        add_symbol(gv, origins, conflicts, name, v, "main")
    for key, syms in ovl_syms.items():
        for name, v in syms.items():
            if mod_defs is not None and name not in mod_defs.get(key, ()):
                continue
            add_symbol(gv, origins, conflicts, name, v, key)
    # static placeholders only fill symbols not resolved by any linked module
    for name, v in static.items():
        if name not in gv and isinstance(v, int):
            gv[name] = v
            origins[name] = "static"
    # aliases recorded by the converter
    for key, d in manifests.items():
        for alias, target, off in d.get("aliases", []):
            m = re.match(r"(\S+?)(?:\s*\+\s*(0x[0-9a-fA-F]+|\d+))?$", target)
            if not m:
                continue
            tname = m.group(1)
            toff = int(m.group(2), 0) if m.group(2) else 0
            if tname in gv:
                av = gv[tname] + toff
            else:
                tm = re.search(r"_ovl(\d\d)$", tname)
                if not tm:
                    continue
                av = plans["ovl" + tm.group(1)]["base"] + toff
            if alias not in gv:
                gv[alias] = av
                origins[alias] = key
    # b_dispatch_* symbols stay as their own Thumb stubs until the runtime
    # dispatcher is wired up; b_dispatch.json keeps the target mapping.
    gv["g_ovl_a_vram"] = SLOT_A_BASE
    gv["g_ovl_b_vram"] = plans["ovl30"]["base"] if "ovl30" in plans else SLOT_B_BASE
    for key, p in plans.items():
        if key == "main":
            continue
        gv.setdefault("%s_RODATA_START" % key, p["base"])
        gv.setdefault("%s_TEXT_START" % key, p["code"])
    # remaining missing symbols become explicit stubs
    for name in sorted(undef):
        if name in gv or LIBGCC_RE.match(name):
            continue
        if name in ("g_ovl_a_vram", "g_ovl_b_vram"):
            continue
        if is_data_symbol(name):
            v = resolve_in_image_data(name, plans)
            gv[name] = v if v is not None else gv.get("x5_dead_data", 0)
        else:
            gv[name] = gv.get("x5_stub_func", 0)
    return gv, conflicts


def verify_data(p, elf, manifest):
    key = p["key"]
    if p["data_obj"] is None or p["image"] == 0:
        return {"ok": True, "no_data": True, "image": 0, "ptr_words": 0,
                "compared": 0, "mismatches": []}
    sec = ".x5data_%s" % key
    vdir = OUT / "verify"
    vdir.mkdir(exist_ok=True)
    linked_bin = vdir / ("%s_linked.bin" % key)
    obj_bin = vdir / ("%s_obj.bin" % key)
    run([OBJCOPY, "-O", "binary", "--only-section=" + sec, elf, linked_bin])
    run([OBJCOPY, "-O", "binary", "--only-section=" + sec, p["data_obj"], obj_bin])
    linked = linked_bin.read_bytes()
    ref = obj_bin.read_bytes()
    ptrs = [o for o in manifest["pointer_offsets"] if 0 <= o <= len(ref) - 4]
    if len(linked) != len(ref):
        return {"ok": False, "no_data": False, "image": len(ref), "ptr_words": len(ptrs),
                "compared": 0, "mismatches": ["size %d != %d" % (len(linked), len(ref))]}
    if linked == ref:
        return {"ok": True, "no_data": False, "image": len(ref), "ptr_words": len(ptrs),
                "compared": len(ref) - 4 * len(set(ptrs)), "mismatches": []}
    mask = bytearray(len(ref))
    for o in ptrs:
        mask[o:o + 4] = b"\x01\x01\x01\x01"
    mism = [i for i in range(len(ref)) if linked[i] != ref[i] and not mask[i]]
    return {"ok": not mism, "no_data": False, "image": len(ref), "ptr_words": len(ptrs),
            "compared": len(ref) - sum(mask), "mismatches": mism}


def module_meta(p, elf, member_sizes):
    key = p["key"]
    secs = section_info(elf)
    text = secs.get(".text", (p["code"], 0, 0, ""))
    rodata = secs.get(".rodata", (text[0] + text[2], 0, 0, ""))
    data = secs.get(".data", (rodata[0] + rodata[2], 0, 0, ""))
    bss = secs.get(".bss", (data[0] + data[2], 0, 0, ""))
    x5 = secs.get(".x5data_%s" % key)
    image_size = x5[2] if x5 else 0
    text_start, text_end = text[0], text[0] + text[2]
    rodata_start, rodata_end = rodata[0], rodata[0] + rodata[2]
    data_start, data_end = data[0], data[0] + data[2]
    bss_start, bss_size = bss[0], bss[2]
    load_end = max(text_end, rodata_end, data_end)
    code_end = max(load_end, bss_start + bss_size)
    if key == "main":
        ps1_overlay = MAIN_IMAGE
        slot_limit = SLOT_A_BASE
        code_size = load_end - p["code"]
        load_size = load_end - p["base"]
        slot_used = code_end - p["base"]
        end = code_end
        overflow = end > slot_limit
        code_limit = 0
        code_slot_size = 0
        code_used = code_size
    else:
        ps1_overlay = member_sizes[p["ovl"]]
        slot_limit = SLOT_B_BASE if p["slot"] == "A" else SLOT_B_LIMIT
        code_size = load_end - text_start
        code_end = max(load_end, bss_start + bss_size)
        # Blob layout: [data image][ARM code+rodata+data].  The image goes to
        # the slot window and the code to the dedicated code window.
        slot_used = image_size
        load_size = image_size + code_size
        end = code_end
        code_limit = p["code"] + CODE_SLOT_SIZE
        code_slot_size = CODE_SLOT_SIZE
        code_used = code_end - text_start
        overflow = (image_size > (slot_limit - p["base"])) or (
            code_end > code_limit)
    return {
        "key": key, "ovl": p["ovl"], "slot": p["slot"],
        "base": p["base"], "image_start": p["base"],
        "image_end": p["base"] + image_size, "image_size": image_size,
        "ps1_image_size": p["ps1_image"], "ps1_overlay_size": ps1_overlay,
        "patch_size": ps1_overlay if p["merged_partner"] is not None else image_size,
        "code_base": text_start, "text_start": text_start, "text_end": text_end,
        "rodata_start": rodata_start, "rodata_end": rodata_end,
        "data_start": data_start, "data_end": data_end,
        "bss_start": bss_start, "bss_size": bss_size,
        "code_end": code_end, "code_size": code_size, "code_used": code_used,
        "code_limit": code_limit, "code_slot_size": code_slot_size,
        "end": end, "load_size": load_size,
        "merged_partner": p["merged_partner"],
        "objects": len(p["c_objs"]) + (1 if p["data_obj"] else 0) + len(p["extra_objs"]),
        "symbols": len(read_symbols(elf)),
        "undefined": 0,
        "limit": slot_limit,
        "overflow": overflow,
        "slot_used": slot_used,
        "slot_size": slot_limit - p["base"],
    }


def compare_syms(a, b):
    names = set(a) | set(b)
    return [n for n in sorted(names) if a.get(n) != b.get(n)]


def categorize_missing(missing, bdispatch):
    cats = collections.defaultdict(list)
    for name in missing:
        if LIBGCC_RE.match(name):
            cats["libgcc"].append(name)
        elif name in ("g_ovl_a_vram", "g_ovl_b_vram"):
            cats["linker_absolute"].append(name)
        elif name.startswith("x5_"):
            cats["x5_native_stub"].append(name)
        elif name.startswith("func_"):
            cats["asm_only_func"].append(name)
        elif is_data_symbol(name):
            cats["dead_or_missing_data"].append(name)
        else:
            cats["psyq_service"].append(name)
    return cats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="", help="comma-separated overlay keys (main is always linked)")
    ap.add_argument("--slot-b", default="0x02620000")
    ap.add_argument("--passes", type=int, default=4)
    ap.add_argument("--no-blobs", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--out", default="", help="output directory (default build/native/x5-link)")
    ap.add_argument("--dsi", action="store_true", help="DSi native thunk profile (8-byte thunks, no SVC)")
    args = ap.parse_args()
    global OUT, STUB_OBJS
    if args.out:
        OUT = Path(args.out).resolve()
        STUB_OBJS = [OUT / "stubs" / "x5_stubs.o", OUT / "stubs" / "x5_dispatch.o", OUT / "stubs" / "x5_runtime.o"]
    slot_b = int(args.slot_b, 0)
    if slot_b <= SLOT_A_BASE or slot_b >= RAM_END:
        raise SystemExit("invalid --slot-b")
    if args.dsi and slot_b != SLOT_B_BASE:
        raise SystemExit("DSi profile requires default slot B base 0x02620000")
    for d in (OUT, OUT / "symbols", OUT / "blobs", OUT / "verify"):
        d.mkdir(parents=True, exist_ok=True)
    manifests = json.loads((DATA / "manifests.json").read_text())
    bdispatch = json.loads((DATA / "b_dispatch.json").read_text())
    archive = json.loads((ROOT / "private/x5-disc/archive-index.json").read_text())
    member_sizes = {i: m["size"] for i, m in enumerate(archive["overlay_archive"]["members"])}
    ensure_stub_objects()
    refresh_inventory()
    plans = plan_modules(manifests, slot_b)
    defs, undef, mod_undef = parse_inventory()
    missing = sorted(undef - set(defs))
    missing = [n for n in missing
               if not (is_data_symbol(n) and resolve_in_image_data(n, plans) is not None)]
    static = build_static(plans, manifests, defs, undef)
    stub_syms = set()
    for o in STUB_OBJS:
        if o.exists():
            stub_syms |= set(read_symbols(o))
            mod_undef["main"] |= read_undef_symbols(o)
    autostubs_obj, autostub_funcs = build_autostubs(missing, stub_syms, dsi=args.dsi)
    plans["main"]["extra_objs"].append(autostubs_obj)
    mod_defs = collections.defaultdict(set)
    for name, items in defs.items():
        for it in items:
            mod_defs[it["mod"]].add(name)
    mod_defs["main"] |= stub_syms | set(autostub_funcs)
    # Merged modules (13/15/17/19) link the partner code objects (12/14/16/18),
    # so their defined/undefined sets belong to the partner module key.
    for dst, src in MERGE.items():
        dk = "ovl%02d" % dst
        sk = "ovl%02d" % src
        mod_defs[dk] |= mod_defs[sk]
        mod_undef[dk] |= mod_undef[sk]
    wanted = [x for x in args.only.split(",") if x]
    ovl_keys = [k for k in sorted(plans) if k != "main" and (not wanted or k in wanted)]

    def symprov_for(key, values):
        obj, count = build_symprov(key, mod_undef.get(key, set()),
                                   mod_defs.get(key, set()), values)
        return obj

    print("pass 0: main + %d overlays (%d autostubs)" % (len(ovl_keys), len(autostub_funcs)))
    write_globals(OUT / "globals_main.ld", static)
    link_module(plans["main"], OUT / "globals_main.ld", OUT / "main.elf",
                symprov_for("main", static), args.verbose)
    main_syms = read_symbols(OUT / "main.elf")
    ovl_syms = {}
    for key in ovl_keys:
        values = dict(static)
        values.update(main_syms)
        write_globals(OUT / ("globals_%s.ld" % key), values,
                      exclude={key + "_RODATA_START", key + "_TEXT_START"})
        link_module(plans[key], OUT / ("globals_%s.ld" % key), OUT / ("%s.elf" % key),
                    symprov_for(key, values), args.verbose)
        ovl_syms[key] = read_symbols(OUT / ("%s.elf" % key))
    gv, conflicts = build_global_values(static, main_syms, ovl_syms, plans, manifests, bdispatch, undef, mod_defs)
    pass_rows = ["pass 0: main_symbols=%d overlays=%d" % (len(main_syms), len(ovl_syms))]
    prev_main, prev_ovl = main_syms, ovl_syms
    stable = False
    for p in range(1, args.passes + 1):
        write_globals(OUT / "globals_main.ld", gv)
        link_module(plans["main"], OUT / "globals_main.ld", OUT / "main.elf",
                    symprov_for("main", gv), args.verbose)
        new_main = read_symbols(OUT / "main.elf")
        new_ovl = {}
        for key in ovl_keys:
            values = dict(gv)
            values.update(new_main)
            write_globals(OUT / ("globals_%s.ld" % key), values,
                          exclude={key + "_RODATA_START", key + "_TEXT_START"})
            link_module(plans[key], OUT / ("globals_%s.ld" % key), OUT / ("%s.elf" % key),
                        symprov_for(key, values), args.verbose)
            new_ovl[key] = read_symbols(OUT / ("%s.elf" % key))
        mdiffs = compare_syms(prev_main, new_main)
        odiffs = {}
        for key in ovl_keys:
            d = compare_syms(prev_ovl.get(key, {}), new_ovl[key])
            if d:
                odiffs[key] = d
        row = "pass %d: main_diffs=%d" % (p, len(mdiffs))
        if odiffs:
            row += " overlay_diffs=" + ",".join("%s:%d" % (k, len(v)) for k, v in sorted(odiffs.items()))
        pass_rows.append(row)
        print(row)
        if not mdiffs and not odiffs:
            stable = True
            prev_main, prev_ovl = new_main, new_ovl
            break
        if mdiffs:
            print("  main diffs:", [(n, hex(prev_main.get(n, -1)), hex(new_main.get(n, -1))) for n in mdiffs[:10]])
        for k in list(odiffs)[:3]:
            print("  %s diffs:" % k, [(n, hex(prev_ovl[k].get(n, -1)), hex(new_ovl[k].get(n, -1))) for n in odiffs[k][:5]])
        gv, conflicts = build_global_values(static, new_main, new_ovl, plans, manifests, bdispatch, undef, mod_defs)
        prev_main, prev_ovl = new_main, new_ovl
    final_main, final_ovl = prev_main, prev_ovl
    gv, conflicts = build_global_values(static, final_main, final_ovl, plans, manifests, bdispatch, undef, mod_defs)

    layout_modules = []
    verify_lines = ["X5 linked data verification"]
    all_verify_ok = True
    for key in ["main"] + ovl_keys:
        p = plans[key]
        elf = OUT / ("%s.elf" % key)
        meta = module_meta(p, elf, member_sizes)
        if p["slot"] == "A":
            meta["limit"] = slot_b
            meta["slot_size"] = slot_b - p["base"]
            meta["overflow"] = (
                meta["image_size"] > meta["slot_size"] or
                meta["code_end"] > meta["code_limit"])
        if not args.no_blobs:
            blob = OUT / "blobs" / ("%s.bin" % key)
            if key == "main":
                run([OBJCOPY, "-O", "binary", elf, blob])
            else:
                image_bytes = b""
                if p["data_obj"] is not None and meta["image_size"] > 0:
                    img_tmp = OUT / "blobs" / ("%s.image" % key)
                    run([OBJCOPY, "-O", "binary",
                         "--only-section=.x5data_%s" % key, elf, img_tmp])
                    image_bytes = img_tmp.read_bytes()
                    img_tmp.unlink()
                    if len(image_bytes) != meta["image_size"]:
                        raise SystemExit(
                            "%s image section %d != %d" % (
                                key, len(image_bytes), meta["image_size"]))
                code_tmp = OUT / "blobs" / ("%s.code" % key)
                run([OBJCOPY, "-O", "binary",
                     "--only-section=.text", "--only-section=.rodata",
                     "--only-section=.data", elf, code_tmp])
                code_bytes = code_tmp.read_bytes()
                code_tmp.unlink()
                if len(code_bytes) != meta["code_size"]:
                    raise SystemExit(
                        "%s code section %d != %d" % (
                            key, len(code_bytes), meta["code_size"]))
                blob.write_bytes(image_bytes + code_bytes)
            bsize = blob.stat().st_size
            meta["blob"] = "blobs/%s.bin" % key
            meta["blob_size"] = bsize
            if bsize != meta["load_size"]:
                meta["blob_warning"] = "blob %d != load %d" % (bsize, meta["load_size"])
        else:
            meta["blob"] = None
            meta["blob_size"] = None
        v = verify_data(p, elf, manifests[key])
        meta["data_verify"] = "OK" if v["ok"] else "FAIL"
        verify_lines.append("%-6s %s image=0x%05X ptr_words=%d compared=0x%05X mismatches=%d" % (
            key, "OK" if v["ok"] else "FAIL", v["image"], v["ptr_words"], v["compared"], len(v["mismatches"])))
        if not v["ok"]:
            all_verify_ok = False
            verify_lines.append("  mismatch offsets: " + ", ".join(str(x) for x in v["mismatches"][:20]))
        syms = read_symbols(elf)
        (OUT / "symbols" / ("%s.sym" % key)).write_text(
            "".join("%s 0x%08X\n" % (n, syms[n]) for n in sorted(syms)))
        layout_modules.append(meta)
        print("  %-6s base=0x%08X image=0x%05X code=0x%08X/0x%05X used=0x%05X/0x%05X%s" % (
            key, meta["base"], meta["image_size"], meta["code_base"], meta["code_used"],
            meta["slot_used"], meta["slot_size"], " OVERFLOW" if meta["overflow"] else ""))

    (OUT / "verify.txt").write_text("\n".join(verify_lines) + "\n")
    (OUT / "symbols" / "global.sym").write_text(
        "".join("%s 0x%08X\n" % (n, gv[n]) for n in sorted(gv) if isinstance(gv[n], int)))
    cats = categorize_missing(missing, bdispatch)
    ul = ["X5 unresolved symbols (not implemented natively; linked to stubs)", ""]
    for cat in sorted(cats):
        ul.append("[%s] %d" % (cat, len(cats[cat])))
        for n in sorted(cats[cat]):
            if cat == "libgcc":
                res = "libgcc.a (per module)"
            elif cat == "linker_absolute":
                res = "absolute 0x%08X" % gv.get(n, 0)
            elif cat == "dead_or_missing_data":
                res = "x5_dead_data @ 0x%08X" % gv.get("x5_dead_data", 0)
            elif cat == "x5_native_stub":
                if n in bdispatch:
                    res = "%s @ 0x%08X" % (bdispatch[n][1], gv.get(n, 0))
                else:
                    res = "native stub @ 0x%08X" % gv.get(n, 0)
            else:
                res = "Thumb autostub @ 0x%08X" % gv.get(n, gv.get("x5_stub_func", 0))
            ul.append("  %-34s %s" % (n, res))
        ul.append("")
    (OUT / "unresolved.txt").write_text("\n".join(ul) + "\n")

    ok_layout = all(not m["overflow"] for m in layout_modules)
    stubs = {k: gv.get(k) for k in (
        "x5_stub_func", "x5_noop_handler", "x5_dead_data", "x5_scratchpad",
        "x5_highram", "x5_lowram", "x5_lowmem", "x5_tcb",
        "x5_slot_a_id", "x5_slot_b_id",
        "x5_dispatch_800F2E38", "x5_dispatch_800EECC0",
        "g_ovl_a_vram", "g_ovl_b_vram")}
    layout = {
        "schema": 1,
        "profile": "dsi-thunk" if args.dsi else "harness-svc",
        "constants": {
            "main_base": MAIN_BASE, "main_image": MAIN_IMAGE, "main_code": MAIN_CODE,
            "slot_a_base": SLOT_A_BASE, "slot_b_base": slot_b, "ram_end": RAM_END,
            "slot_a_code": SLOT_A_CODE, "slot_b_code": SLOT_B_CODE,
            "code_slot_size": CODE_SLOT_SIZE,
            "stubs": stubs,
            "b_dispatch": {n: gv.get(n) for n in sorted(bdispatch)},
            "autostubs": {n: final_main.get(n, gv.get(n, 0)) for n in sorted(autostub_funcs)},
        },
        "modules": {m["key"]: m for m in layout_modules},
        "verify_ok": all_verify_ok,
        "layout_ok": ok_layout,
        "stable": stable,
        "conflicts": conflicts[:50],
        "unresolved": len(missing),
    }
    (OUT / "layout.json").write_text(json.dumps(layout, indent=2) + "\n")

    report = ["X5 native module link report",
              "slot A base 0x%08X, slot B base 0x%08X, RAM end 0x%08X" % (SLOT_A_BASE, slot_b, RAM_END),
              "passes:"]
    report += ["  " + r for r in pass_rows]
    report.append("stable: %s" % stable)
    report.append("conflicts: %d" % len(conflicts))
    for c in conflicts[:20]:
        report.append("  %s %s vs %s (%s/%s)" % (c[0], hex(c[1]), hex(c[2]), c[3], c[4]))
    report.append("")
    report.append("modules:")
    for m in layout_modules:
        report.append("  %-6s slot=%-4s base=0x%08X image=0x%05X ps1=0x%05X patch=0x%05X code=0x%08X end=0x%08X load=0x%05X used=0x%05X/0x%05X%s" % (
            m["key"], m["slot"], m["base"], m["image_size"], m["ps1_image_size"], m["patch_size"],
            m["code_base"], m["end"], m["load_size"], m["slot_used"], m["slot_size"],
            " OVERFLOW" if m["overflow"] else ""))
    report.append("")
    for slot in ("A", "B"):
        mods = sorted([m for m in layout_modules if m["slot"] == slot],
                      key=lambda m: m["slot_used"], reverse=True)
        report.append("top slot %s:" % slot)
        for m in mods[:10]:
            report.append("  %-6s used=0x%05X / 0x%05X" % (m["key"], m["slot_used"], m["slot_size"]))
    report.append("")
    report.append("verification: %s" % ("OK" if all_verify_ok else "FAIL"))
    report += ["  " + l for l in verify_lines[1:]]
    report.append("unresolved: %d" % len(missing))
    for cat in sorted(cats):
        report.append("  %-24s %d" % (cat, len(cats[cat])))
    report.append("layout_ok: %s" % ok_layout)
    (OUT / "link_report.txt").write_text("\n".join(report) + "\n")
    print("done: stable=%s verify=%s layout_ok=%s symbols=%d" % (stable, all_verify_ok, ok_layout, len(gv)))
    if not all_verify_ok or not stable:
        sys.exit(2)


if __name__ == "__main__":
    main()
