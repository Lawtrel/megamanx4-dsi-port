#!/usr/bin/env python3
"""Build the integrated native X4 + X5 DSi .nds.

Reuses the validated Beta10 X4 engine object (flow.o) and frontend, adds the
native X5 runtime objects and a post-credits handoff in the X4 main loop, then
packages X4 NitroFS assets together with the X5 blobs/disc files.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / "ambiente/sdk"
DEVKITARM = SDK / "devkitARM"
BIN = DEVKITARM / "bin"
CC = BIN / "arm-none-eabi-gcc"
NM = BIN / "arm-none-eabi-nm"
READELF = BIN / "arm-none-eabi-readelf"
NDSTOOL = SDK / "tools/bin/ndstool"
LIBNDS = SDK / "libnds"
CALICO = SDK / "calico"

X4_FLOW = ROOT / "build/native/n05-flow/flow.o"
X4_ASSETS = ROOT / "build/native/n09/nitrofiles"
X5_LINK = ROOT / "build/native/x5-link-dsi"
X5_DISC = ROOT / "private/x5-disc"
OUT = ROOT / "build/native/x4x5"
SRC = OUT / "source"
BUILD = OUT / "build"
NITRO = OUT / "nitro"
TARGET = "mmx4_x5_dsi"


def run(cmd, check=True):
    p = subprocess.run([str(c) for c in cmd], text=True, capture_output=True)
    if check and p.returncode != 0:
        print("CMD FAILED:", " ".join(str(x) for x in cmd))
        print(p.stdout)
        print(p.stderr)
        raise SystemExit(1)
    return p


def prepare_sources():
    SRC.mkdir(parents=True, exist_ok=True)
    BUILD.mkdir(parents=True, exist_ok=True)
    headers = ("x4_flow.h", "x4_archive.h", "x4_audio.h", "x4_save.h",
               "x4_n05_platform.h", "x4_n05_actors.h", "x4_video.h",
               "x4_sfx.h", "x4_arm7_audio.h", "x4_controls.h",
               "x4_player_panel.h", "x4_lower_ui.h")
    for name in (*headers, "x4_lower_ui.c"):
        shutil.copyfile(ROOT / "native/src" / name, SRC / name)
    shutil.copyfile(ROOT / "native/dsi/n05_flow_main.c", SRC / "main.c")
    for name in ("n06_gpu.c", "n063_arm7_audio.c"):
        shutil.copyfile(ROOT / "native/dsi" / name, SRC / name)
    shutil.copyfile(X4_FLOW, OUT / "flow.o")
    (SRC / "build_id.h").write_text('#define X4_BUILD_ID "x4x5-integration"\n')
    (OUT / "build_id.txt").write_text("x4x5-integration\n")


def compile_file(src: Path, obj: Path, extra=()):
    cmd = [CC, "-g", "-Wall", "-O2", "-march=armv5te", "-mtune=arm946e-s",
           "-mthumb", "-ffunction-sections", "-fdata-sections",
           "-D__NDS__", "-DARM9", "-DX4_N06_GPU=1",
           "-I" + str(SRC), "-I" + str(BUILD),
           "-I" + str(LIBNDS / "include"), "-I" + str(CALICO / "include")]
    cmd += list(extra)
    cmd += ["-c", str(src), "-o", str(obj)]
    run(cmd)


def build(extra_defines=(), x5_args=()):
    prepare_sources()
    # Compile X5 runtime objects in integrated mode.
    run(["python3", str(ROOT / "native/x5/build_x5_runtime.py"),
         "--integrated-objects", *x5_args])
    x5_objs = [Path(p) for p in json.loads(
        (ROOT / "build/native/x5-runtime/x5_objs.json").read_text())]

    objs = [OUT / "flow.o"]
    frontend = [("main.c", []), ("x4_lower_ui.c", []),
                ("n063_arm7_audio.c", []),
                ("n06_gpu.c", ["-O3", "-marm"])]
    for name, extra in frontend:
        obj = BUILD / (Path(name).stem + ".o")
        compile_file(SRC / name, obj, list(extra) + list(extra_defines))
        objs.append(obj)
    objs += x5_objs

    elf = OUT / (TARGET + ".elf")
    mapfile = OUT / (TARGET + ".map")
    cmd = [CC, "-g", "-march=armv5te", "-mtune=arm946e-s", "-mthumb",
           "-specs=" + str(CALICO / "share/ds9.specs"),
           "-L" + str(CALICO / "lib"), "-L" + str(LIBNDS / "lib"),
           "-Wl,-Map," + str(mapfile)]
    cmd += [str(o) for o in objs]
    cmd += ["-lmm9", "-lfat", "-lnds9", "-lcalico_ds9", "-lm",
            "-o", str(elf)]
    run(cmd)
    print("linked", elf)
    p = run([READELF, "-S", str(elf)])
    print("\n".join(l for l in p.stdout.splitlines()
                    if ".main " in l or ".main.bss" in l or ".twl" in l))
    p = run([NM, "-n", str(elf)])
    for line in p.stdout.splitlines():
        if line.endswith((" __heap_start_ntr", " __heap_start_twl",
                          " main", " x5_launch_from_x4",
                          " __twl_bss_end")):
            print(line)
    return elf


def link_or_copy(src: Path, dst: Path):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        dst.unlink()
    try:
        os.link(src, dst)
    except OSError:
        shutil.copyfile(src, dst)


def package(elf, copy_to=None):
    if NITRO.exists():
        shutil.rmtree(NITRO)
    NITRO.mkdir(parents=True)
    count = 0
    for p in sorted(X4_ASSETS.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(X4_ASSETS)
        link_or_copy(p, NITRO / rel)
        count += 1
    # X5 root files.
    link_or_copy(X5_LINK / "blobs/main.bin", NITRO / "main.bin")
    for i in range(59):
        link_or_copy(X5_LINK / f"blobs/ovl{i:02d}.bin",
                     NITRO / f"ovl{i:02d}.bin")
    link_or_copy(X5_DISC / "ROCK_X5.DAT", NITRO / "ROCK_X5.DAT")
    link_or_copy(X5_DISC / "ROCK_X5.BIN", NITRO / "ROCK_X5.BIN")
    out_nds = OUT / (TARGET + ".nds")
    run([NDSTOOL, "-c", str(out_nds), "-9", str(elf),
         "-7", str(CALICO / "bin/ds7_maine.elf"),
         "-b", str(CALICO / "share/nds-icon.bmp"),
         "Mega Man X4+X5 DSi;Native ARM9 X4 + X5;X5 apos creditos",
         "-d", str(NITRO)])
    print(f"packaged {out_nds} ({out_nds.stat().st_size} bytes, "
          f"{count} X4 assets + X5 files)")
    if copy_to:
        dst = Path(copy_to)
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(out_nds, dst)
        print("copied to", dst)
    return out_nds


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--auto-test", action="store_true")
    ap.add_argument("--credits-test", action="store_true")
    ap.add_argument("--auto-frames", type=int, default=300)
    ap.add_argument("--x5-debug", action="store_true")
    ap.add_argument("--x5-fast", action="store_true")
    ap.add_argument("--x5-skip-draw", type=int, default=0)
    ap.add_argument("--no-heap-cap", action="store_true")
    ap.add_argument("--elf-only", action="store_true")
    ap.add_argument("--copy-to", default=None)
    args = ap.parse_args()
    if args.auto_test:
        extra = ["-DX4_X5_AUTO_TEST",
                 f"-DX4_X5_AUTO_FRAMES={args.auto_frames}"]
    elif args.credits_test:
        extra = ["-DX4_X5_CREDITS_TEST",
                 f"-DX4_X5_AUTO_FRAMES={args.auto_frames}"]
    else:
        extra = []
    if args.no_heap_cap:
        extra.append("-DX4_NO_HEAP_CAP")
    x5_args = []
    if args.x5_debug:
        x5_args += ["--trace-state", "--auto-input"]
    if args.x5_fast:
        x5_args.append("--fast-present")
    if args.x5_skip_draw:
        x5_args += ["--skip-draw-before", str(args.x5_skip_draw)]
    elf = build(extra, x5_args)
    if args.elf_only:
        return
    package(elf, args.copy_to)


if __name__ == "__main__":
    main()
