#!/usr/bin/env python3
"""Build standalone instrumentado do X5 para benchmark no melonDS.

Copia native/x5/runtime e native/x5/render para build/native/x5-bench/src,
aplica as instrumentacoes de native/x5/bench/patch_sources.py (nunca edita os
fontes versionados), compila com devkitARM/calico e empacota o .nds em
build/native/x5-bench/out/x5_bench.nds.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE))
import patch_sources  # noqa: E402
import patch_sources_opt  # noqa: E402

USE_WORKING = False
BENCH_DIR = ROOT / "build/native/x5-bench"
SRC_DIR = BENCH_DIR / "src"
RT_DIR = SRC_DIR / "runtime"
RENDER_DIR = SRC_DIR / "render"
OUT_DIR = BENCH_DIR / "out"
OBJ_DIR = OUT_DIR / "obj"
GEN_DIR = OUT_DIR / "gen"
NITRO_DIR = OUT_DIR / "nitro"

LINK_DIR = ROOT / "build/native/x5-link-dsi"
SYMS_DIR = LINK_DIR / "symbols"
BD_JSON = ROOT / "build/native/x5-data/b_dispatch.json"
DISC_DIR = ROOT / "private/x5-disc"

SDK = ROOT / "ambiente/sdk"
DEVKITARM = SDK / "devkitARM"
BIN = DEVKITARM / "bin"
CC = BIN / "arm-none-eabi-gcc"
NM = BIN / "arm-none-eabi-nm"
READELF = BIN / "arm-none-eabi-readelf"
NDSTOOL = SDK / "tools/bin/ndstool"
LIBNDS = SDK / "libnds"
CALICO = SDK / "calico"

THUNK_BYTES = bytes.fromhex("10b4024ca44610bc6047c046")

GPU_NAMES = {
    "ResetGraph", "InitGeom", "SetGeomOffset", "SetGeomScreen", "SetDispMask",
    "DrawSync", "DrawSyncCallback", "ClearImage", "LoadImage", "StoreImage",
    "MoveImage", "PutDispEnv", "PutDrawEnv", "DrawOTag", "ClearOTagR",
    "GetTPage", "SetDefDrawEnv", "SetDefDispEnv", "SetDrawMode", "SetDrawArea",
    "SetDrawOffset",
}

DIRECT_SYMBOLS = {
    "CdControl", "CdControlB", "CdControlF", "CdDataCallback", "CdGetSector",
    "CdInit", "CdIntToPos", "CdLastCom", "CdMix", "CdPosToInt", "CdRead",
    "CdRead2", "CdReadSync", "CdReady", "CdReadyCallback", "CdReset",
    "CdSearchFile", "CdSync", "OpenTh", "CloseTh", "ChangeTh", "VSync",
}

EXTRA_DEFINES = ["-DX5_AUTO_INPUT"]

ABS_MAIN_SYMBOLS = [
    "D_800E5A18", "D_800E5A1C", "D_800E5A24", "D_800E5A2C", "D_800E5A30",
    "D_800E5A40", "D_800E5BD8", "D_800E5BE0", "D_800E5BE9",
    "D_800D51A0", "D_8009E794", "D_8009A420", "D_800D1F28",
    "D_80070EA0", "D_8009811C", "D_80091D50",
    "D_800C9318", "D_800C931C", "D_8009A41A",
    "g_draw_info_buffers", "g_playthrough_state", "g_povl_base",
    "g_ovl_a_vram", "g_ovl_b_vram", "g_pad1_buttons",
]


def run(cmd, check=True, capture=True, cwd=None):
    p = subprocess.run([str(c) for c in cmd], text=True, capture_output=capture,
                       cwd=cwd)
    if check and p.returncode != 0:
        print("CMD FAILED:", " ".join(str(x) for x in cmd))
        if capture:
            print(p.stdout)
            print(p.stderr, file=sys.stderr)
        raise SystemExit(1)
    return p


def parse_sym_file(path: Path) -> dict[str, int]:
    out = {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) >= 2:
            try:
                out[parts[0]] = int(parts[1], 16)
            except ValueError:
                pass
    return out


def parse_unresolved(path: Path) -> dict[str, list[str]]:
    cats: dict[str, list[str]] = {}
    cur = None
    for line in path.read_text().splitlines():
        s = line.strip()
        if not s:
            cur = None
            continue
        m = re.match(r"^\[([A-Za-z0-9_]+)\]\s+(\d+)$", s)
        if m:
            cur = m.group(1)
            cats[cur] = []
            continue
        if cur:
            cats[cur].append(s.split()[0])
    return cats


def prepare_sources(working=False) -> str:
    if SRC_DIR.exists():
        shutil.rmtree(SRC_DIR)
    RT_DIR.mkdir(parents=True)
    RENDER_DIR.mkdir(parents=True)
    if working:
        for src_dir, dst_dir in ((ROOT / "native/x5/runtime", RT_DIR),
                                 (ROOT / "native/x5/render", RENDER_DIR)):
            for p in sorted(src_dir.glob("*")):
                if p.suffix in (".c", ".h", ".S") and p.name != "memory_map.h":
                    shutil.copyfile(p, dst_dir / p.name)
        for name in ("x5_bench.c", "x5_bench.h"):
            shutil.copyfile(HERE / name, RT_DIR / name)
        patch_sources_opt.apply(RT_DIR, RENDER_DIR)
        head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(ROOT),
                              text=True, capture_output=True).stdout.strip()
        h = hashlib.sha256()
        for d in (RT_DIR, RENDER_DIR):
            for p in sorted(d.iterdir()):
                if p.is_file():
                    h.update(p.name.encode())
                    h.update(p.read_bytes())
        digest = h.hexdigest()
        (BENCH_DIR / "snapshot-opt.sha256").write_text(
            f"{digest}  src/runtime+src/render (instrumentado, working tree base {head})\n")
        print("base git:", head, "working-tree patched sha256:", digest)
        return digest
    # Snapshot imutavel do commit 2a6d3aa (git HEAD), independente das edicoes
    # em andamento de outros subagentes na working tree.
    tree = run(["git", "ls-tree", "-r", "--name-only", "HEAD",
                "native/x5/runtime", "native/x5/render"], cwd=ROOT).stdout
    for rel in tree.splitlines():
        rel = rel.strip()
        if not rel:
            continue
        p = ROOT / rel
        if p.suffix not in (".c", ".h", ".S") or "/tests/" in rel:
            continue
        data = subprocess.run(["git", "show", f"HEAD:{rel}"], cwd=str(ROOT),
                              check=True, capture_output=True).stdout
        if rel.startswith("native/x5/runtime/"):
            (RT_DIR / p.name).write_bytes(data)
        else:
            (RENDER_DIR / p.name).write_bytes(data)
    for name in ("x5_bench.c", "x5_bench.h"):
        shutil.copyfile(HERE / name, RT_DIR / name)
    patch_sources.apply(RT_DIR, RENDER_DIR)
    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(ROOT),
                          text=True, capture_output=True).stdout.strip()
    h = hashlib.sha256()
    for d in (RT_DIR, RENDER_DIR):
        for p in sorted(d.iterdir()):
            if p.is_file():
                h.update(p.name.encode())
                h.update(p.read_bytes())
    digest = h.hexdigest()
    (BENCH_DIR / "snapshot.sha256").write_text(
        f"{digest}  src/runtime+src/render (instrumentado, base git {head})\n")
    print("base git:", head, "snapshot patched sha256:", digest)
    return digest


def gen_layout_header(layout):
    c = layout["constants"]
    m = layout["modules"]
    main = m["main"]
    main_syms = parse_sym_file(SYMS_DIR / "main.sym")
    main_entry = (main_syms.get("main", 0) | 1) & 0xFFFFFFFF
    text = f"""/* Generated by bench build from layout.json. */
#ifndef X5_LAYOUT_H
#define X5_LAYOUT_H
#define X5_MAIN_BASE        0x{c['main_base']:08X}u
#define X5_MAIN_IMAGE_SIZE  0x{c['main_image']:08X}u
#define X5_MAIN_BLOB_SIZE   0x{main['blob_size']:08X}u
#define X5_MAIN_BSS_START   0x{main['bss_start']:08X}u
#define X5_MAIN_BSS_SIZE    0x{main['bss_size']:08X}u
#define X5_MAIN_END         0x{main['end']:08X}u
#define X5_MAIN_ENTRY       0x{main_entry:08X}u
#define X5_MAIN_CODE_BASE   0x{c['main_code']:08X}u
#define X5_SLOT_A_BASE      0x{c['slot_a_base']:08X}u
#define X5_SLOT_B_BASE      0x{c['slot_b_base']:08X}u
#define X5_RAM_END          0x{c['ram_end']:08X}u
#define X5_LOWRAM_BASE      0x{c['stubs']['x5_lowram']:08X}u
#define X5_LOWRAM_SIZE      0x000F0000u
#define X5_HIGHRAM_BASE     0x{c['stubs']['x5_highram']:08X}u
#define X5_HIGHRAM_SIZE     0x00010000u
#define X5_SCRATCHPAD_BASE  0x{c['stubs']['x5_scratchpad']:08X}u
#define X5_SCRATCHPAD_SIZE  0x00000400u
#define X5_TCB_BASE         0x{c['stubs']['x5_tcb']:08X}u
#define X5_TCB_SIZE         (8u * 0xC0u)
#define X5_STUB_FUNC        0x{c['stubs']['x5_stub_func']:08X}u
#define X5_NOOP_HANDLER     0x{c['stubs']['x5_noop_handler']:08X}u
#define X5_DEAD_DATA_ADDR   0x{c['stubs']['x5_dead_data']:08X}u
#define X5_SLOT_A_ID_ADDR   0x{c['stubs']['x5_slot_a_id']:08X}u
#define X5_SLOT_B_ID_ADDR   0x{c['stubs']['x5_slot_b_id']:08X}u
#define X5_LOWMEM_ADDR      0x{c['stubs']['x5_lowmem']:08X}u
#endif
"""
    (GEN_DIR / "x5_layout.h").write_text(text)

    mm = f"""#ifndef X5_MEMORY_MAP_H
#define X5_MEMORY_MAP_H

/* Generated by bench build from layout.json. */
#define X5_MAIN_BASE          0x{c['main_base']:08X}u
#define X5_MAIN_IMAGE_SIZE    0x{c['main_image']:08X}u
#define X5_MAIN_BLOB_SIZE     0x{main['blob_size']:08X}u
#define X5_MAIN_CODE_BASE     0x{c['main_code']:08X}u
#define X5_SLOT_A_BASE        0x{c['slot_a_base']:08X}u
#define X5_SLOT_B_BASE        0x{c['slot_b_base']:08X}u
#define X5_RAM_END            0x{c['ram_end']:08X}u
#define X5_LOWRAM_BASE        0x{c['stubs']['x5_lowram']:08X}u
#define X5_LOWRAM_SIZE        0x000F0000u
#define X5_HIGHRAM_BASE       0x{c['stubs']['x5_highram']:08X}u
#define X5_HIGHRAM_SIZE       0x00010000u
#define X5_SCRATCHPAD_BASE    0x{c['stubs']['x5_scratchpad']:08X}u
#define X5_SCRATCHPAD_SIZE    0x00000400u
#define X5_TCB_BASE           0x{c['stubs']['x5_tcb']:08X}u
#define X5_TCB_SIZE           (8u * 0xC0u)
#define X5_LOWMEM_ADDR        0x{c['stubs']['x5_lowmem']:08X}u
#define X5_DEAD_DATA_ADDR     0x{c['stubs']['x5_dead_data']:08X}u
#define X5_SLOT_A_ID_ADDR     0x{c['stubs']['x5_slot_a_id']:08X}u
#define X5_SLOT_B_ID_ADDR     0x{c['stubs']['x5_slot_b_id']:08X}u
#define X5_MAIN_BSS_START     0x{main['bss_start']:08X}u
#define X5_MAIN_BSS_SIZE      0x{main['bss_size']:08X}u
#endif
"""
    (RT_DIR / "memory_map.h").write_text(mm)


def gen_abs_symbols(layout):
    main_syms = parse_sym_file(SYMS_DIR / "main.sym")
    c = layout["constants"]
    entries: dict[str, int] = {}
    for name in ABS_MAIN_SYMBOLS:
        if name in main_syms:
            entries[name] = main_syms[name] & 0xFFFFFFFF
        else:
            print("WARN: abs symbol not in main.sym:", name)
    for name, addr in c["stubs"].items():
        entries[name] = int(addr) & 0xFFFFFFFF
    lines = ["/* Generated by bench build. */", "    .syntax unified"]
    for name in sorted(entries):
        lines += [f"    .global {name}", f"    .set {name}, 0x{entries[name]:08X}"]
    (GEN_DIR / "x5_abs_symbols.s").write_text("\n".join(lines) + "\n")


def gen_layout_data(layout):
    mods = layout["modules"]
    sizes = [int(mods[f"ovl{i:02d}"]["blob_size"]) for i in range(59)]
    loads = [int(mods[f"ovl{i:02d}"]["load_size"]) for i in range(59)]
    main = mods["main"]

    def carr(arr):
        return ",\n    ".join("0x%Xu" % v for v in arr)

    text = f"""/* Generated by bench build. */
#include <stdint.h>
const uint32_t x5_main_blob_size = 0x{main['blob_size']:X}u;
const uint32_t x5_main_bss_start = 0x{main['bss_start']:X}u;
const uint32_t x5_main_bss_size = 0x{main['bss_size']:X}u;
const uint32_t x5_ovl_blob_size[59] = {{
    {carr(sizes)}
}};
const uint32_t x5_ovl_load_size[59] = {{
    {carr(loads)}
}};
"""
    (GEN_DIR / "x5_layout_data.c").write_text(text)


def mods_blob(layout, key):
    return layout["modules"][key]["blob"]


def gen_binds(layout, unresolved, defined_syms):
    c = layout["constants"]
    stubs = c["stubs"]
    autostubs = c["autostubs"]
    b_dispatch = c["b_dispatch"]
    bd_info = json.load(open(BD_JSON))
    main_blob = (LINK_DIR / mods_blob(layout, "main")).read_bytes()
    main_base = int(c["main_base"])

    asm_only = set(unresolved.get("asm_only_func", []))
    psyq = set(unresolved.get("psyq_service", []))
    gpu_names = GPU_NAMES

    ovl_syms = {}
    for k in layout["modules"]:
        if k == "main":
            continue
        ovl_syms[k] = parse_sym_file(SYMS_DIR / (k + ".sym"))

    binds = []
    for name in sorted(autostubs):
        addr = int(autostubs[name])
        even = addr & ~1
        off = even - main_base
        if off < 0 or off + 16 > len(main_blob):
            raise SystemExit(f"autostub out of main blob: {name} {addr:#x}")
        got = main_blob[off:off + 12]
        if got != THUNK_BYTES:
            raise SystemExit(
                f"unexpected thunk bytes at {name} {even:#x}: {got.hex()}")
        lit = even + 12
        if main_blob[off + 12:off + 16] != b"\0\0\0\0":
            raise SystemExit(f"thunk literal not zero at {name} {lit:#x}")

        if name in b_dispatch:
            info = bd_info.get(name)
            if not info:
                raise SystemExit(f"missing b_dispatch.json entry: {name}")
            ovl, tsym, _ps1 = info
            key = "ovl%02d" % int(ovl)
            syms = ovl_syms.get(key, {})
            if tsym not in syms:
                raise SystemExit(f"missing overlay target {key}:{tsym} for {name}")
            target = syms[tsym] & 0xFFFFFFFF
            slot = layout["modules"][key].get("slot", "A")
            base = int(c["slot_a_base"] if slot == "A" else c["slot_b_base"])
            size = int(layout["modules"][key]["load_size"])
            if not (base <= (target & ~1) < base + size):
                raise SystemExit(
                    f"target {key}:{tsym}={target:#x} outside slot {slot}")
            entry = ("CONST", target)
        elif name in asm_only:
            entry = ("CONST", int(stubs["x5_stub_func"]))
        elif name in psyq:
            sym = name if name in DIRECT_SYMBOLS else "x5svc_" + name
            if sym not in defined_syms:
                raise SystemExit(
                    f"service symbol {sym} not defined (name={name})")
            entry = ("SYM", sym)
        else:
            raise SystemExit(f"autostub not categorized: {name}")
        binds.append((lit, name, entry))

    lines = ["/* Generated by bench build. */", '#include "x5_binds.h"']
    syms_needed = sorted({e[1] for _, _, e in binds if e[0] == "SYM"})
    for s in syms_needed:
        lines.append(f"extern void {s}(void);")
    lines.append("")
    lines.append("const unsigned x5_bind_count = %du;" % len(binds))
    lines.append("const X5Bind x5_binds[] = {")
    for lit, name, (kind, val) in sorted(binds):
        tgt = f"0x{val:08X}u" if kind == "CONST" else f"(uint32_t)(uintptr_t)&{val}"
        lines.append(f'    {{ 0x{lit:08X}u, {tgt}, "{name}" }},')
    lines.append("};")
    (GEN_DIR / "x5_binds.c").write_text("\n".join(lines) + "\n")
    print(f"generated {len(binds)} bind entries, {len(syms_needed)} runtime symbols")


def compile_obj(src: Path, obj: Path, mode: str, opt: str = "-Os", extra=None):
    obj.parent.mkdir(parents=True, exist_ok=True)
    cmd = [CC, "-std=gnu11", "-g", "-fno-strict-aliasing",
           "-march=armv5te", "-mtune=arm946e-s", "-mfloat-abi=soft",
           "-mthumb-interwork", "-ffunction-sections", "-fdata-sections",
           "-Wno-incompatible-pointer-types", "-Wno-int-conversion",
           "-Wno-implicit-function-declaration",
           "-D__NDS__", "-DARM9",
           "-I" + str(RT_DIR), "-I" + str(GEN_DIR),
           "-I" + str(LIBNDS / "include"), "-I" + str(CALICO / "include")]
    cmd += [opt]
    cmd += ["-marm"] if mode == "arm" else ["-mthumb"]
    if extra:
        cmd += extra
    cmd += list(EXTRA_DEFINES)
    cmd += ["-c", str(src), "-o", str(obj)]
    run(cmd)


def compile_asm(src: Path, obj: Path, extra=None):
    obj.parent.mkdir(parents=True, exist_ok=True)
    cmd = [CC, "-g", "-march=armv5te", "-mtune=arm946e-s",
           "-mthumb-interwork", "-D__NDS__", "-DARM9",
           "-I" + str(RT_DIR), "-I" + str(GEN_DIR)]
    if extra:
        cmd += extra
    cmd += list(EXTRA_DEFINES)
    cmd += ["-c", str(src), "-o", str(obj)]
    run(cmd)


def defined_symbols(objs):
    syms = set()
    for obj in objs:
        p = run([NM, "-g", "--defined-only", str(obj)])
        for line in p.stdout.splitlines():
            parts = line.split()
            if len(parts) >= 3 and parts[1] in ("T", "t", "W", "w"):
                syms.add(parts[2])
    return syms


def compile_all(layout, unresolved):
    for d in (GEN_DIR, OBJ_DIR):
        if d.exists():
            shutil.rmtree(d)
        d.mkdir(parents=True)
    gen_layout_header(layout)
    gen_abs_symbols(layout)
    gen_layout_data(layout)
    shutil.copyfile(RT_DIR / "x5_binds.h", GEN_DIR / "x5_binds.h")

    sources = []
    for p in sorted(RT_DIR.glob("*.c")):
        if USE_WORKING:
            if p.name == "x5_tasks.c":
                sources.append((p, "arm", "-O2", ["-fno-builtin"]))
            elif p.name == "x5_services.c":
                sources.append((p, "thumb", "-O2", ["-fno-builtin"]))
            elif p.name == "x5_cd.c":
                sources.append((p, "thumb", "-Os", ["-fno-builtin"]))
            elif p.name in ("x5_frame.c", "x5_pad.c"):
                sources.append((p, "thumb", "-O2", ["-fno-builtin"]))
            elif p.name == "x5_bench.c":
                sources.append((p, "arm", "-Os", None))
            else:
                sources.append((p, "thumb", "-Os", None))
        else:
            sources.append((p, "arm" if p.name in ("x5_tasks.c", "x5_bench.c") else "thumb", "-Os", None))
    for p in sorted(RT_DIR.glob("*.S")):
        sources.append((p, "asm", "-Os", None))
    for p in sorted(RENDER_DIR.glob("*.c")):
        sources.append((p, "arm", "-O3", None))
    for p in sorted(RENDER_DIR.glob("*.S")):
        sources.append((p, "asm", "-Os", None))
    sources.append((GEN_DIR / "x5_layout_data.c", "thumb", "-Os", None))

    objs = []
    for src, mode, opt, extra in sources:
        obj = OBJ_DIR / (src.stem + ".o")
        if mode == "asm":
            compile_asm(src, obj, extra)
        else:
            compile_obj(src, obj, mode, opt, extra)
        objs.append(obj)

    defined = defined_symbols(objs)
    gen_binds(layout, unresolved, defined)
    binds_obj = OBJ_DIR / "x5_binds.o"
    compile_obj(GEN_DIR / "x5_binds.c", binds_obj, "thumb", "-Os")
    objs.append(binds_obj)
    abs_obj = OBJ_DIR / "x5_abs_symbols.o"
    compile_asm(GEN_DIR / "x5_abs_symbols.s", abs_obj)
    objs.append(abs_obj)

    elf = OUT_DIR / "x5_bench.elf"
    mapfile = OUT_DIR / "x5_bench.map"
    cmd = [CC, "-g", "-march=armv5te", "-mtune=arm946e-s", "-marm",
           "-mthumb-interwork",
           "-specs=" + str(CALICO / "share/ds9.specs"),
           "-L" + str(CALICO / "lib"), "-L" + str(LIBNDS / "lib"),
           "-Wl,-Map," + str(mapfile)]
    cmd += [str(o) for o in objs]
    cmd += ["-lmm9", "-lfat", "-lnds9", "-lcalico_ds9", "-lm", "-o", str(elf)]
    run(cmd)
    print("linked", elf)
    return elf


def package(elf):
    NITRO_DIR.mkdir(parents=True, exist_ok=True)
    for p in NITRO_DIR.iterdir():
        p.unlink()

    def link_or_copy(src: Path, dst: Path):
        if dst.exists():
            dst.unlink()
        try:
            os.link(src, dst)
        except OSError:
            shutil.copyfile(src, dst)

    link_or_copy(LINK_DIR / "blobs/main.bin", NITRO_DIR / "main.bin")
    for i in range(59):
        link_or_copy(LINK_DIR / f"blobs/ovl{i:02d}.bin", NITRO_DIR / f"ovl{i:02d}.bin")
    link_or_copy(DISC_DIR / "ROCK_X5.DAT", NITRO_DIR / "ROCK_X5.DAT")
    link_or_copy(DISC_DIR / "ROCK_X5.BIN", NITRO_DIR / "ROCK_X5.BIN")
    out_nds = OUT_DIR / "x5_bench.nds"
    run([NDSTOOL, "-c", str(out_nds), "-9", str(elf),
         "-7", str(CALICO / "bin/ds7_maine.elf"),
         "-b", str(CALICO / "share/nds-icon.bmp"),
         "Mega Man X5 DSi;Native ARM9 bench;X5 bench",
         "-d", str(NITRO_DIR)])
    print("packaged", out_nds, out_nds.stat().st_size)
    return out_nds


def main():
    global USE_WORKING
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-prepare", action="store_true")
    ap.add_argument("--working-tree", action="store_true")
    args = ap.parse_args()
    USE_WORKING = bool(args.working_tree)
    if not args.no_prepare:
        prepare_sources(working=USE_WORKING)
    layout = json.load(open(LINK_DIR / "layout.json"))
    unresolved = parse_unresolved(LINK_DIR / "unresolved.txt")
    elf = compile_all(layout, unresolved)
    package(elf)


if __name__ == "__main__":
    main()
