"""Compile Mega Man X5 decompiled C sources for ARM9; report missing services.

The reference tree is never modified: sources are copied to the build tree and
patched only for MIPS/PS1-specific constructs (register pinning, absolute
scratchpad/high-RAM addresses). No game data is copied outside WSL.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
REF = ROOT / "referencias/mmx5-decomp"
OUT = ROOT / "build/native/x5-gamecore"
SDK = ROOT / "ambiente/sdk/devkitARM/bin"
SHIM = ROOT / "native/x5/include"

ASM_PORT = ROOT / "native/x5/asm_port/ports"

FLAGS = [
    "-std=gnu11", "-Os", "-mcpu=arm946e-s", "-mthumb", "-mthumb-interwork",
    "-mfloat-abi=soft", "-fno-strict-aliasing", "-ffunction-sections",
    "-fdata-sections", "-DVERSION=VER_US",
    "-Wno-incompatible-pointer-types", "-Wno-int-conversion",
    "-Wno-implicit-function-declaration", "-Wno-return-mismatch",
]

REGISTER_ASM = re.compile(
    r"^(\s*)register\s+([^;\n]+?)\s+([A-Za-z_][A-Za-z0-9_]*)\s+asm\(\"\$[0-9]+\"\)",
    re.MULTILINE)


def generate_headers():
    includes = OUT / "include"
    includes.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SHIM / "include_asm.h", includes / "include_asm.h")
    text = (REF / "include/addr.h").read_text()
    out = []
    for line in text.splitlines():
        m = re.match(r"#define (D_1F8[0-9A-F]{5}) \(\*\((.*?)\)(0x1F8[0-9A-F]{5})\)$", line)
        if m:
            name, typ, addr = m.groups()
            off = int(addr, 16) - 0x1F800000
            out.append("#define %s (*(%s)(x5_scratchpad + 0x%X))" % (name, typ, off))
            continue
        m = re.match(r"#define (D_1F8[0-9A-F]{5}) \(\((.*?)\)(0x1F8[0-9A-F]{5})\)$", line)
        if m:
            name, typ, addr = m.groups()
            off = int(addr, 16) - 0x1F800000
            out.append("#define %s ((%s)(x5_scratchpad + 0x%X))" % (name, typ, off))
            continue
        m = re.match(r"#define (D_801F[0-9A-F]{4}) \(\*\((.*?)\)(0x801F[0-9A-F]{4})\)$", line)
        if m:
            name, typ, addr = m.groups()
            off = int(addr, 16) - 0x801F0000
            out.append("#define %s (*(%s)(x5_highram + 0x%X))" % (name, typ, off))
            continue
        m = re.match(r"#define (D_801F[0-9A-F]{4}) \(\((.*?)\)(0x801F[0-9A-F]{4})\)$", line)
        if m:
            name, typ, addr = m.groups()
            off = int(addr, 16) - 0x801F0000
            out.append("#define %s ((%s)(x5_highram + 0x%X))" % (name, typ, off))
            continue
        m = re.match(r"#define g_cur_task_slot \(\*\(u8\*\*\)(0x801F[0-9A-F]{4})\)$", line)
        if m:
            off = int(m.group(1), 16) - 0x801F0000
            out.append("#define g_cur_task_slot (*(u8**)(x5_highram + 0x%X))" % off)
            continue
        if line.startswith('#include "types.h"'):
            out += [line, "",
                    "/* Native ARM9 memory instead of PS1 absolute addresses. */",
                    "extern u8 x5_scratchpad[0x400];",
                    "extern u8 x5_highram[0x10000];",
                    "extern u8 x5_lowram[0xF0000];",
                    "/* PS1 BIOS low RAM: 0x110 holds the TCB array pointer. */",
                    "typedef struct {",
                    "    u8 pad[0x110];",
                    "    void* tcb;",
                    "    u8 rest[0x200 - 0x114];",
                    "} X5LowMem;",
                    "extern X5LowMem x5_lowmem;",
                    "extern u8 x5_tcb[8 * 0xC0];",
                    "extern u8 g_ovl_a_vram[];",
                    "extern u8 g_ovl_b_vram[];", ""]
            continue
        out.append(line)
    (includes / "addr.h").write_text("\n".join(out) + "\n")


# Raw PS1 absolute addresses in the C that addr.h cannot express because they
# are pointer arithmetic or integer arguments.  Each entry is (old, new, count).
ABS_PATCHES = {
    "main/80012F8C.c": [
        ("(arg0 << 7) + 0x801F8100", "x5_highram + 0x8100 + (arg0 << 7)", 2),
    ],
    "main/8001E810.c": [
        ("D_800D1F38 = 0x80105000;", "D_800D1F38 = (s32)(x5_lowram + 0x5000);", 1),
    ],
    "main/8004EE7C.c": [
        ("x + 0x801F3000", "x + (s32)(x5_highram + 0x3000)", 3),
    ],
    "main/file/poll_rock_bin_read.c": [
        ("buf = 0x800FA000;", "buf = (s32)g_ovl_b_vram;", 1),
    ],
    "main/load_stage.c": [
        ("read_rock_bin_member(g_ovl_idx_stage_c[p[0x1D]], 0x800FA000);",
         "read_rock_bin_member(g_ovl_idx_stage_c[p[0x1D]], (s32)g_ovl_b_vram);", 1),
    ],
    "main/stage/load_stage_ovl_b.c": [
        ("0x800FA000", "(s32)g_ovl_b_vram", 1),
    ],
    "main/close_game_thread.c": [
        ("p = (u8*)((idx << 7) + 0x801F8100);",
         "p = x5_highram + 0x8100 + (idx << 7);", 1),
    ],
    "main/file/load_rock_dat_file_table.c": [
        ("s32 src = 0x80105000;", "s32 src = (s32)(x5_lowram + 0x5000);", 1),
    ],
    "main/file/read_rock_bin_toc.c": [
        ("s32 src = 0x80105000;", "s32 src = (s32)(x5_lowram + 0x5000);", 1),
    ],
    "main/func_80012C34.c": [
        ("} while ((u32)SLOT_PTR < 0x801F8300U);",
         "} while ((u32)SLOT_PTR < (u32)(x5_highram + 0x8300));", 1),
    ],
    "main/func_80012D88.c": [
        ("LowMem* low = 0;", "LowMem* low = (LowMem*)&x5_lowmem;", 1),
        ("Slot* slots = 0;", "Slot* slots = (Slot*)(x5_highram + 0x8100);", 1),
        ("s = &slots[0x801F8100 / sizeof(Slot) + i];", "s = &slots[i];", 1),
        ("s32* const words = 0;", "s32* const words = (s32*)(x5_highram + 0x8000);", 1),
        ("s->buf = 0x801FEC00 + i * 0x400;",
         "s->buf = (s32)(x5_highram + 0xEC00 + i * 0x400);", 1),
        ("words[0x801F8000 / 4 + i] = D_8006FC30[i];", "words[i] = D_8006FC30[i];", 1),
    ],
    "main/func_80013B8C.c": [
        ("read_dat_file(DAT_FILE_ID, 0x801F3000);",
         "read_dat_file(DAT_FILE_ID, (s32)(x5_highram + 0x3000));", 1),
    ],
    "main/func_8001A30C.c": [
        ("D_800E80B8 = 0x80105000;", "D_800E80B8 = (s32)(x5_lowram + 0x5000);", 1),
        ("D_800E80BC = 0x80109000;", "D_800E80BC = (s32)(x5_lowram + 0x9000);", 1),
        ("D_800E80C0 = 0x80117000;", "D_800E80C0 = (s32)(x5_lowram + 0x17000);", 1),
        ("D_800E80C4 = 0x80125000;", "D_800E80C4 = (s32)(x5_lowram + 0x25000);", 1),
    ],
    "main/func_800234CC.c": [
        ("u8* p = 0x801F600C;", "u8* p = x5_highram + 0x600C;", 1),
    ],
    "main/func_80023500.c": [
        ("u8* p = 0x801F6000;", "u8* p = x5_highram + 0x6000;", 1),
    ],
    "main/func_80023728.c": [
        ("u8* p = 0x801F61C8;", "u8* p = x5_highram + 0x61C8;", 1),
    ],
    "main/func_80023788.c": [
        ("u8* p = 0x801F6000;", "u8* p = x5_highram + 0x6000;", 1),
    ],
    "main/setup_file_load.c": [
        ("D_800E5BE0 = 0x80105000;", "D_800E5BE0 = (s32)(x5_lowram + 0x5000);", 1),
    ],
    "main/task/create_task.c": [
        ("p = (u8*)((idx << 7) + 0x801F8100);",
         "p = x5_highram + 0x8100 + (idx << 7);", 1),
    ],
    "main/title/8001E8A8.c": [
        ("read_dat_file(D_80070ED0[*(s8*)(a0 + 0xC)], 0x801F6000);",
         "read_dat_file(D_80070ED0[*(s8*)(a0 + 0xC)], (s32)(x5_highram + 0x6000));", 1),
    ],
    "rockx5/ovl18/800F6A94.c": [
        ("read_rock_bin_member(0x26, 0x800FA000);",
         "read_rock_bin_member(0x26, (s32)g_ovl_b_vram);", 1),
        ("read_rock_bin_member(0x27, 0x800FA000);",
         "read_rock_bin_member(0x27, (s32)g_ovl_b_vram);", 1),
    ],
    "main/func_8005388C.c": [
        ("                    apply_object_motion();\n",
         "                    apply_object_motion(obj);\n", 1),
    ],
    "main/func_800203F0.c": [
        # US: D_80091D60 (0x80091D60) spans 204 words up to D_80092090
        # (168 words to 0x80092000 plus the 0x90-byte tail); the original
        # 168-word array overflowed into the next BSS globals (clobbering
        # g_tilemap_layer_stride -> tilemap copies overwrote D_8009E794).
        ("#define TAIL_WORDS 146", "#define TAIL_WORDS 204", 1),
        ("#define TAIL_WORDS 168", "#define TAIL_WORDS 204", 1),
    ],
    "main/func_80050C60.c": [
        ("void func_80050C60() {", "void func_80050C60(u8* a0) {", 1),
        ("    u8* a0;\n    u8* arg0 = a0;", "    u8* arg0 = a0;", 1),
    ],
    "main/func_80032CEC.c": [
        ("void func_80032CEC() {", "void func_80032CEC(X4_BackgroundObj* a0) {", 1),
        ("    X4_BackgroundObj* a0;\n    // !FAKE: pins o to $8; gcc 2.7.2 allocates another register without it (byte mismatch)\n    X4_BackgroundObj* o = a0;",
         "    // !FAKE: pins o to $8; gcc 2.7.2 allocates another register without it (byte mismatch)\n    X4_BackgroundObj* o = a0;", 1),
    ],
    "main/80052270.c": [
        ("    func_80032CEC();\n}", "    func_80032CEC(arg0);\n}", 1),
    ],
    "main/80051E3C.c": [
        ("        func_80032CEC();", "        func_80032CEC(a0);", 1),
    ],
    "rockx5/ovl20/func_800F2FD0_ovl20.c": [
        ("        func_80032CEC();\n    } else {", "        func_80032CEC(arg0);\n    } else {", 1),
        ("            func_80032CEC();", "            func_80032CEC(arg0);", 1),
    ],
    "rockx5/ovl20/func_800F2D44_ovl20.c": [
        ("            func_80032CEC();\n            return;", "            func_80032CEC(arg0);\n            return;", 1),
        ("        func_80032CEC();\n        return;", "        func_80032CEC(arg0);\n        return;", 1),
    ],
    "rockx5/ovl02/800F2DF0.c": [
        ("        func_80032CEC();\n    }", "        func_80032CEC(a0);\n    }", 1),
    ],
    # PS1 RAM at physical 0 is readable; on ARM9 a null hitbox pointer (player
    # before func_8003CD08 runs during the READY intro) faults. Stage 7 spawns
    # water-wake visuals that call get_tile_attr_bottom(g_Player) on frame 2.
    "main/collision/get_tile_attr_bottom.c": [
        ("    u8* p = obj->unk68;\n", "    u8* p = obj->unk68;\n    if (p == 0) return 0;\n", 1),
    ],
    "main/collision/get_tile_attr_below.c": [
        ("    u8* p = obj->unk68;\n", "    u8* p = obj->unk68;\n    if (p == 0) return 0;\n", 1),
    ],
    "main/collision/get_tile_attr_top.c": [
        ("    u8* p = obj->unk68;\n", "    u8* p = obj->unk68;\n    if (p == 0) return 0;\n", 1),
    ],
    # PS1 low RAM at address 0x3C is readable; on ARM9 a null sound-group
    # table entry faults when the attract demo stops an effect whose group was
    # never loaded.  Treat missing group as no-op (no voices are owned).
    "main/sound/stop_sound.c": [
        ("    p = D_8009A770[arg0];\n", "    if (arg0 >= 8) return;\n    p = D_8009A770[arg0];\n    if (p == 0) return;\n", 1),
    ],
    "main/func_80024698.c": [
        ("u8 D_8009A3B8[96];",
         "/* D_8009A3B8 is the third object of D_8009A2F8 in the PS1 BSS layout. */", 1),
        ("for (p = (s8*)D_8009A3B8; p >= (s8*)D_8009A3B8 - 0xC0; p -= 0x60) {",
         "for (p = (s8*)D_8009A2F8.u + 0xC0; p >= (s8*)D_8009A2F8.u; p -= 0x60) {", 1),
    ],
}


def patch_source(text, rel):
    # Drop MIPS register pinning: `register T name asm("$N")` -> `T name`.
    text = REGISTER_ASM.sub(lambda m: f"{m.group(1)}{m.group(2)} {m.group(3)}", text)
    # Scratchpad via native buffer instead of absolute 0x1F800000 arithmetic.
    if "#define SP(offset) (0x1F800000 + (offset))" in text:
        if '#include "addr.h"' not in text:
            text = text.replace('#include "types.h"',
                                '#include "types.h"\n#include "addr.h"', 1)
        text = text.replace("#define SP(offset) (0x1F800000 + (offset))",
                            "#define SP(offset) (x5_scratchpad + (offset))")
    if rel == "main/func_8004EC30.c":
        if '#include "addr.h"' not in text:
            text = text.replace('#include "types.h"',
                                '#include "types.h"\n#include "addr.h"', 1)
        text = text.replace("0x801F3000", "(s32)D_801F3000")
        text = text.replace("0x801F300C", "D_801F300C")
    patches = ABS_PATCHES.get(rel)
    if patches:
        for old, new, count in patches:
            found = text.count(old)
            if found != count:
                raise AssertionError(
                    "%s: expected %d occurrences of %r, found %d" % (rel, count, old, found))
            text = text.replace(old, new)
        if '#include "addr.h"' not in text:
            assert '#include "types.h"' in text, rel
            text = text.replace('#include "types.h"',
                                '#include "types.h"' + chr(10) + '#include "addr.h"', 1)
    return text


def prepare_sources():
    src = OUT / "src"
    patched = 0
    for folder in ("main", "rockx5", "shared"):
        target = src / folder
        if target.exists():
            shutil.rmtree(target)
        shutil.copytree(REF / "src" / folder, target)
        for path in target.rglob("*.c"):
            rel = path.relative_to(src).as_posix()
            old = path.read_text()
            new = patch_source(old, rel)
            if new != old:
                path.write_text(new)
                patched += 1
    if ASM_PORT.is_dir():
        for port in sorted(ASM_PORT.rglob("*.c")):
            rel_port = port.relative_to(ASM_PORT)
            parts = rel_port.parts
            if not parts:
                continue
            if parts[0] == "main":
                target = src / "main" / Path(*parts[1:])
            else:
                target = src / "rockx5" / Path(*parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            rel = target.relative_to(src).as_posix()
            old = port.read_text()
            new = patch_source(old, rel)
            target.write_text(new)
            if new != old:
                patched += 1
    return patched


def build_key():
    key = hashlib.sha256(json.dumps(FLAGS).encode())
    for header in sorted((OUT / "include").glob("*.h")):
        key.update(header.name.encode())
        key.update(header.read_bytes())
    key.update((ROOT / "native/build_x5_gamecore.py").read_bytes())
    return key.hexdigest()


def collect_sources():
    src = OUT / "src"
    items = []
    for path in sorted((src / "main").rglob("*.c")):
        if path.name == "func_jp_80011EB8.c":
            continue
        items.append((path, path.relative_to(src).as_posix(), []))
    for path in sorted((src / "rockx5").rglob("*.c")):
        rel = path.relative_to(src).as_posix()
        parts = path.relative_to(src / "rockx5").parts
        ovl = []
        if len(parts) > 1 and re.fullmatch(r"ovl[0-9]{2}", parts[0]):
            ovl = ["-DOVL_ID=" + parts[0][3:]]
        items.append((path, rel, ovl))
    return items


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    generate_headers()
    patched = prepare_sources()
    print(f"Fontes preparadas (patches MIPS/PS1: {patched} arquivos)", flush=True)
    key = build_key()
    old_path = OUT / "report.json"
    old = json.loads(old_path.read_text()) if old_path.is_file() else {}
    cached = {}
    if old.get("build_key") == key:
        cached = {r["source"]: r for r in old.get("sources", [])}
    obj_root = OUT / "obj"
    items = collect_sources()
    print(f"ARM9: {len(items)} fontes C", flush=True)

    def compile_one(item):
        path, rel, extra = item
        obj = obj_root / (rel.replace("/", "__") + ".o")
        obj.parent.mkdir(parents=True, exist_ok=True)
        digest = hashlib.sha256(
            path.read_bytes() + (b"-O3" if rel.startswith("main/") else b"-Os")
        ).hexdigest()
        prev = cached.get(rel)
        if prev and prev.get("ok") and prev.get("sha256") == digest and obj.is_file():
            return {**prev, "reused": True}
        # Core main-module code is hot in gameplay: build it -O3 while the
        # overlays stay -Os to preserve their 128 KiB slot limits.
        opt = ["-O3"] if rel.startswith("main/") else []
        cmd = [str(SDK / "arm-none-eabi-gcc"), *FLAGS, *opt, *extra,
               "-I" + str(OUT / "include"), "-I" + str(REF / "include"),
               "-I" + str(OUT / "src"), "-c", str(path), "-o", str(obj)]
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, errors="replace")
        log = OUT / "logs" / (rel.replace("/", "__") + ".log")
        log.parent.mkdir(parents=True, exist_ok=True)
        if p.returncode:
            log.write_text(p.stdout)
        elif log.exists():
            log.unlink()
        return {"source": rel, "sha256": digest, "object": str(obj),
                "ok": p.returncode == 0,
                "diagnostic": p.stdout[-2000:] if p.returncode else ""}

    results = []
    with ThreadPoolExecutor(max_workers=12) as pool:
        for i, result in enumerate(pool.map(compile_one, items), 1):
            results.append(result)
            if i % 200 == 0 or i == len(items):
                bad = sum(1 for r in results if not r["ok"])
                print(f"ARM9: {i}/{len(items)} ({bad} falhas)", flush=True)
    failures = [r for r in results if not r["ok"]]
    report = {
        "build_key": key,
        "revision": subprocess.check_output(
            ["git", "-C", str(REF), "rev-parse", "HEAD"], text=True).strip(),
        "compiled": len(results) - len(failures),
        "failed": len(failures),
        "playable": False,
        "sources": results,
    }
    if failures:
        (OUT / "failures.txt").write_text(
            "\n".join(r["source"] for r in failures) + "\n")
    elif (OUT / "failures.txt").exists():
        (OUT / "failures.txt").unlink()
    if not failures:
        obj = OUT / "x5_gamecore.o"
        subprocess.run([str(SDK / "arm-none-eabi-ld"), "-r", "-o", str(obj),
                        *[r["object"] for r in results]], check=True)
        undefined = subprocess.check_output(
            [str(SDK / "arm-none-eabi-nm"), "-u", str(obj)], text=True)
        (OUT / "required_services.txt").write_text(undefined)
        report["undefined_count"] = len(undefined.splitlines())
        report["size"] = subprocess.check_output(
            [str(SDK / "arm-none-eabi-size"), str(obj)], text=True)
    old_path.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "sources"}, indent=2))
    for failure in failures[:10]:
        print("\n=== " + failure["source"] + "\n" + failure["diagnostic"])
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
