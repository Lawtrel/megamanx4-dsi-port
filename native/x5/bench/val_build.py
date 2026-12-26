#!/usr/bin/env python3
"""Build de validacao do X5 (melonDS) sem tocar em fontes versionados.

Copia native/x5/runtime e native/x5/render para build/native/x5-val/src,
aplica patches de teste (auto-input customizado, trace, cheats) somente nas
copias e empacota build/native/x5-val/out/x5_val.nds.

Uso:
  python3 native/x5/bench/val_build.py --preset auto_trace
  python3 native/x5/bench/val_build.py --preset keep_pushing --trace
  python3 native/x5/bench/val_build.py --input-file build/native/x5-val/input.c
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
VAL_DIR = ROOT / "build/native/x5-val"
SRC_DIR = VAL_DIR / "src"
OUT_DIR = VAL_DIR / "out"


def load_builder():
    path = ROOT / "native/x5/build_x5_runtime.py"
    spec = importlib.util.spec_from_file_location("x5_build_runtime", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def copy_sources(src_root: Path | None = None):
    base = src_root if src_root is not None else ROOT / "native/x5"
    for sub in ("runtime", "render"):
        dst = SRC_DIR / sub
        if dst.exists():
            shutil.rmtree(dst)
        dst.mkdir(parents=True)
        src = base / sub
        for p in sorted(src.glob("*")):
            if p.suffix in (".c", ".h", ".S") and p.name not in (
                    "memory_map.h", "x5_bench.c", "x5_bench.h"):
                shutil.copyfile(p, dst / p.name)
    # subdirs (runtime/services etc.) nao sao usados pelo build do runtime


def patch_auto_input(text: str, code: str) -> str:
    pat = re.compile(
        r"(#ifdef X5_AUTO_INPUT\n    \{\n)(.*?)(        return b;\n    \}\n#endif)",
        re.S)
    m = pat.search(text)
    if not m:
        raise SystemExit("bloco X5_AUTO_INPUT nao encontrado em x5_main.c")
    body = code.strip("\n") + "\n"
    return text[:m.start(2)] + body + text[m.end(2):]


PRESETS = {
    # schedule original do auto-input (baseline)
    "auto": r"""
        /* Deterministic playtest schedule mirrored from the Unicorn harness */
        static uint32_t auto_frame;
        uint32_t f = ++auto_frame;
        if (f >= 2000u && f < 2002u) b |= 0x0800u; /* START */
        if (f >= 2300u && f < 2302u) b |= 0x0040u; /* CROSS */
        if (f >= 3000u && f < 3002u) b |= 0x0040u; /* CROSS */
        if (f >= 5600u && f < 7000u) b |= 0x2000u; /* RIGHT */
        if (f >= 6100u && f < 6103u) b |= 0x0080u; /* SQUARE */
        if (f >= 6400u && f < 6403u) b |= 0x0040u; /* CROSS */
        if (f >= 6600u && f < 6603u) b |= 0x0040u; /* CROSS */
        if (f >= 6800u && f < 6803u) b |= 0x0040u; /* CROSS */
        return b;
""",
    # START cedo, CROSS pulsado com frequencia para avancar cutscenes/menus,
    # depois gameplay: RIGHT continuo + tiros + pulos + dash.
    "keep_pushing": r"""
        static uint32_t auto_frame;
        uint32_t f = ++auto_frame;
        /* START: pulso nos frames 300..302, 900..902 e 1500..1502 */
        if ((f >= 300u && f < 303u) || (f >= 900u && f < 903u) ||
            (f >= 1500u && f < 1503u))
            b |= 0x0800u;
        if (f < 5200u) {
            /* pulso de CROSS a cada 40 frames por 4 frames */
            if ((f % 40u) < 4u) b |= 0x0040u;
        } else {
            /* gameplay: direita, tiros, pulos, dash */
            uint32_t p = (f - 5200u) % 240u;
            if (p < 220u) b |= 0x2000u;         /* RIGHT */
            if ((p % 24u) < 3u) b |= 0x0080u;   /* SQUARE (tiro) */
            if (p >= 60u && p < 66u) b |= 0x0040u; /* CROSS (pulo) */
            if (p >= 130u && p < 134u) b |= 0x0020u; /* CIRCLE (dash) */
        }
        return b;
""",
}


def patch_jump(text: str, jump: str, jump_id: int, jump_sel: int, jump_char: int,
               jump_state: int = 0) -> str:
    """Injeta cheat de salto de fase no x5_main.c da copia de validacao.

    Depois do START no titulo (auto_frame 900..902), quando o handler 0
    (init_new_game) termina e g[0]==1, forca g[0]=7 com (c,d) alvo; o proprio
    estado 7 do jogo chama select_file_load/load_stage (7->8->9->10).
    """
    parts = [p.strip() for p in jump.split(",")]
    c = int(parts[0], 0)
    d = int(parts[1], 0) if len(parts) > 1 else 0
    # 1) START no titulo: adiciona ao PRESET keep_pushing
    old = "        if ((f >= 300u && f < 303u) || (f >= 900u && f < 903u) ||\n            (f >= 1500u && f < 1503u))\n            b |= 0x0800u;"
    new = "        if ((f >= 900u && f < 903u) || (f >= 1500u && f < 1503u))\n            b |= 0x0800u;"
    if old in text:
        text = text.replace(old, new, 1)
    elif "f >= 600u" in text:
        pass  # preset idle ja tem START 600/900/1200/1500
    else:
        # se o input_file nao tiver o padrao, injeta bloco START no inicio
        marker = "        static uint32_t auto_frame;\n        uint32_t f = ++auto_frame;\n"
        if marker not in text:
            raise SystemExit("patch_jump: bloco auto_frame nao encontrado")
        text = text.replace(marker, marker +
            "        if (f >= 900u && f < 903u) b |= 0x0800u;\n", 1)
    # 2) hook de cheat em x5_present_hook (substitui a funcao inteira)
    pat = re.compile(r"void x5_present_hook\(uint32_t frame, int32_t mode\) \{.*?\n\}\n", re.S)
    m = pat.search(text)
    if not m:
        raise SystemExit("patch_jump: x5_present_hook nao encontrado")
    if jump_state:
        jump_action = (
            "            g_playthrough_state[0] = %du;\n"
            "            g_playthrough_state[1] = 0;\n"
            "            g_playthrough_state[2] = 0;\n"
            "            g_playthrough_state[3] = 0;\n" % jump_state)
        print_val = ("            iprintf(\"\\x1b[14;0HVAL f=%lu st=%u,%u c=%u d=%u j=%d   \",\n"
                     "                    (unsigned long)x5_frame_count(),\n"
                     "                    g_playthrough_state[0], g_playthrough_state[1],\n"
                     "                    g_playthrough_state[0x0C], g_playthrough_state[0x0D], val_jumped);\n")
    else:
        jump_action = (
            "            uint32_t i;\n"
            "            g_playthrough_state[0] = 7;\n"
            "            g_playthrough_state[1] = 0;\n"
            "            g_playthrough_state[2] = 0;\n"
            "            g_playthrough_state[3] = 0;\n"
            "            for (i = 0; i < 16; i++) g_playthrough_state[0x35 + i] = 0;\n"
            f"            g_playthrough_state[0x0C] = {c}u;\n"
            f"            g_playthrough_state[0x0D] = {d}u;\n"
            f"            g_playthrough_state[0x1D] = {jump_id}u;\n"
            f"            g_playthrough_state[0x41] = {jump_sel}u;\n"
            f"            g_playthrough_state[0x44] = {jump_char}u;\n")
        print_val = ("            iprintf(\"\\x1b[14;0HVAL f=%lu st=%u,%u,%u,%u c=%u d=%u id=%u j=%d   \",\n"
                     "                    (unsigned long)x5_frame_count(),\n"
                     "                    g_playthrough_state[0], g_playthrough_state[1],\n"
                     "                    g_playthrough_state[2], g_playthrough_state[3],\n"
                     "                    g_playthrough_state[0x0C], g_playthrough_state[0x0D],\n"
                     "                    g_playthrough_state[0x1D], val_jumped);\n")
    hook = f"""void x5_present_hook(uint32_t frame, int32_t mode) {{
    extern volatile uint8_t g_playthrough_state[];
    extern uint32_t x5_frame_count(void);
    static int val_jumped;
    static uint32_t val_last_print;
    x5_gpu_present(frame, mode);
    if (mode == 0) {{
        if (!val_jumped && g_playthrough_state[0] == 1) {{
{jump_action}            val_jumped = 1;
        }}
        if (frame - val_last_print >= 60u) {{
            val_last_print = frame;
{print_val}        }}
    }}
}}
"""
    return text[:m.start()] + hook + text[m.end():]


def parse_tour(spec: str):
    entries = []
    for item in spec.split(";"):
        item = item.strip()
        if not item:
            continue
        p = [int(x.strip(), 0) for x in item.split(",")]
        c, d = p[0], p[1]
        ident = p[2] if len(p) > 2 else 0
        sel = p[3] if len(p) > 3 else 0
        char = p[4] if len(p) > 4 else 0
        entries.append((c, d, ident, sel, char))
    if not entries:
        raise SystemExit("tour vazio")
    return entries


def patch_tour(text: str, entries, dwell: int) -> str:
    old = "        if ((f >= 300u && f < 303u) || (f >= 900u && f < 903u) ||\n            (f >= 1500u && f < 1503u))\n            b |= 0x0800u;"
    new = "        if ((f >= 900u && f < 903u) || (f >= 1500u && f < 1503u))\n            b |= 0x0800u;"
    if old in text:
        text = text.replace(old, new, 1)
    else:
        marker = "        static uint32_t auto_frame;\n        uint32_t f = ++auto_frame;\n"
        if marker not in text:
            raise SystemExit("patch_tour: bloco auto_frame nao encontrado")
        text = text.replace(marker, marker +
            "        if (f >= 900u && f < 903u) b |= 0x0800u;\n", 1)
    rows = ",\n".join(
        "        { %du, %du, %du, %du, %du }" % e for e in entries)
    n = len(entries)
    pat = re.compile(r"void x5_present_hook\(uint32_t frame, int32_t mode\) \{.*?\n\}\n", re.S)
    m = pat.search(text)
    if not m:
        raise SystemExit("patch_tour: x5_present_hook nao encontrado")
    hook = f"""void x5_present_hook(uint32_t frame, int32_t mode) {{
    extern volatile uint8_t g_playthrough_state[];
    extern uint32_t x5_frame_count(void);
    static const uint8_t val_tour[{n}][5] = {{
{rows}
    }};
    static int val_idx;
    static int val_init;
    static int val_started;
    static uint32_t val_since;
    static uint32_t val_last_print;
    x5_gpu_present(frame, mode);
    if (mode != 0) return;
    if (!val_init) {{
        val_init = 1;
        val_idx = -1;
        val_started = 0;
        val_since = 0;
    }}
    if (!val_started) {{
        if (g_playthrough_state[0] == 1) {{
            uint32_t i;
            val_started = 1;
            val_idx = 0;
            g_playthrough_state[0] = 7;
            g_playthrough_state[1] = 0;
            g_playthrough_state[2] = 0;
            g_playthrough_state[3] = 0;
            for (i = 0; i < 16; i++) g_playthrough_state[0x35 + i] = 0;
            g_playthrough_state[0x0C] = val_tour[0][0];
            g_playthrough_state[0x0D] = val_tour[0][1];
            g_playthrough_state[0x1D] = val_tour[0][2];
            g_playthrough_state[0x41] = val_tour[0][3];
            g_playthrough_state[0x44] = val_tour[0][4];
        }}
    }} else if (val_idx >= 0 && val_idx < {n}) {{
        if (g_playthrough_state[0] == 10 &&
            g_playthrough_state[0x0C] == val_tour[val_idx][0] &&
            g_playthrough_state[0x0D] == val_tour[val_idx][1]) {{
            if (val_since == 0) val_since = frame;
            if (frame - val_since >= {dwell}u) {{
                uint32_t i;
                val_idx++;
                val_since = 0;
                if (val_idx < {n}) {{
                    g_playthrough_state[0] = 7;
                    g_playthrough_state[1] = 0;
                    g_playthrough_state[2] = 0;
                    g_playthrough_state[3] = 0;
                    for (i = 0; i < 16; i++) g_playthrough_state[0x35 + i] = 0;
                    g_playthrough_state[0x0C] = val_tour[val_idx][0];
                    g_playthrough_state[0x0D] = val_tour[val_idx][1];
                    g_playthrough_state[0x1D] = val_tour[val_idx][2];
                    g_playthrough_state[0x41] = val_tour[val_idx][3];
                    g_playthrough_state[0x44] = val_tour[val_idx][4];
                }}
            }}
        }}
    }}
    if (frame - val_last_print >= 30u) {{
        val_last_print = frame;
        if (val_idx < 0 || val_idx >= {n})
            iprintf("\\x1b[13;0HTOUR done n=%d/%d st=%u,%u,%u c=%u d=%u f=%lu   ",
                    val_idx + 1, {n}, g_playthrough_state[0], g_playthrough_state[1],
                    g_playthrough_state[2], g_playthrough_state[0x0C],
                    g_playthrough_state[0x0D], (unsigned long)x5_frame_count());
        else
            iprintf("\\x1b[13;0HTOUR n=%d/%d alvo=%u,%u st=%u,%u,%u c=%u d=%u f=%lu   ",
                    val_idx + 1, {n}, val_tour[val_idx][0], val_tour[val_idx][1],
                    g_playthrough_state[0], g_playthrough_state[1],
                    g_playthrough_state[2], g_playthrough_state[0x0C],
                    g_playthrough_state[0x0D], (unsigned long)x5_frame_count());
    }}
}}
"""
    return text[:m.start()] + hook + text[m.end():]


PRESETS["idle"] = r"""
        static uint32_t auto_frame;
        uint32_t f = ++auto_frame;
        if ((f >= 600u && f < 603u) || (f >= 900u && f < 903u) ||
            (f >= 1200u && f < 1203u) || (f >= 1500u && f < 1503u))
            b |= 0x0800u; /* START */
        if (f < 1800u && (f % 40u) < 4u) b |= 0x0040u; /* CROSS */
        return b;
"""

PRESETS["menus"] = r"""        static uint32_t auto_frame;
        uint32_t f = ++auto_frame;
        if (f == 300u || f == 301u) b |= 0x0800u;
        if ((f % 40u) < 4u) b |= 0x0040u;
        if (f >= 6000u && f < 8000u && ((f / 200u) & 1u)) b |= 0x1000u; /* UP */
        return b;
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--preset", default="auto", choices=sorted(PRESETS))
    ap.add_argument("--input-file", default=None)
    ap.add_argument("--trace", action="store_true")
    ap.add_argument("--trace-custom", action="store_true")
    ap.add_argument("--jump", default=None, help="cheat: C,D (ex.: 1,0)")
    ap.add_argument("--jump-id", type=int, default=0)
    ap.add_argument("--jump-sel", type=int, default=0)
    ap.add_argument("--jump-char", type=int, default=0)
    ap.add_argument("--jump-state", type=int, default=0,
                    help="cheat: forca g[0]=N apos init_new_game (ex.: 5=stage select)")
    ap.add_argument("--tour", default=None,
                    help="cheat multi-fase: 'c,d[;c,d...]' (opcional id,sel,char)")
    ap.add_argument("--dwell", type=int, default=360,
                    help="frames x5 em cada fase da tour antes de saltar")
    ap.add_argument("--out", default=str(OUT_DIR / "x5_val.nds"))
    ap.add_argument("--no-patch-input", action="store_true")
    ap.add_argument("--src-root", default=None,
                    help="snapshot com runtime/ e render/ (default: working tree)")
    args = ap.parse_args()

    copy_sources(Path(args.src_root) if args.src_root else None)
    rt = SRC_DIR / "runtime"
    render = SRC_DIR / "render"

    main_c = rt / "x5_main.c"
    text = main_c.read_text()
    if args.trace_custom:
        # trace detalhado no gancho de present (tela inferior)
        hook = r'''
void x5_present_hook(uint32_t frame, int32_t mode) {
    x5_gpu_present(frame, mode);
#ifdef X5_TRACE_STATE
    if (mode == 0 && (frame % 60u) < 2u) {
        extern volatile uint8_t D_800D1F28[];
        extern volatile uint8_t D_8009A420[];
        extern volatile uint8_t D_80070EA0[];
        extern volatile uint8_t D_8009811C[];
        extern volatile uint8_t D_80091D50[];
        extern volatile uint8_t D_800E5BE9;
        extern volatile uint32_t D_800E5A24;
        extern volatile uint32_t D_800E5A30;
        extern volatile uint8_t g_playthrough_state[];
        extern uint32_t x5_frame_count(void);
        iprintf("\x1b[10;0Hf=%lu v0=%lu  \n",
                (unsigned long)x5_frame_count(), (unsigned long)frame);
        iprintf("s=%u,%u,%u,%u a=%u,%u,%u,%u  \n",
                D_800D1F28[0], D_800D1F28[1], D_800D1F28[2], D_800D1F28[3],
                D_8009A420[0], D_8009A420[1], D_8009A420[4], D_8009A420[7]);
        iprintf("d=%u,%u idx=%u lba=%lu  \n",
                D_80070EA0[0], D_8009811C[0], D_800E5BE9,
                (unsigned long)D_800E5A24);
        iprintf("g=%u,%u,%u,%u c=%u d=%u id=%u  \n",
                g_playthrough_state[0], g_playthrough_state[1],
                g_playthrough_state[2], g_playthrough_state[3],
                g_playthrough_state[0x0C], g_playthrough_state[0x0D],
                g_playthrough_state[0x1D]);
        iprintf("t=%u,%u,%u,%u m=%u  \n",
                D_80091D50[0], D_800D1F28[0x0E], D_800D1F28[0x10],
                D_800D1F28[0x11], D_800E5A30);
    }
#endif
}
'''
        pat = re.compile(r"void x5_present_hook\(uint32_t frame, int32_t mode\) \{.*?\n\}\n", re.S)
        if not pat.search(text):
            raise SystemExit("x5_present_hook nao encontrado")
        text = pat.sub(lambda m: hook + "\n", text, count=1)
    elif args.trace:
        pass  # usa X5_TRACE_STATE original
    if not args.no_patch_input:
        if args.input_file:
            code = Path(args.input_file).read_text()
        else:
            code = PRESETS[args.preset]
        text = patch_auto_input(text, code)
    if args.jump:
        text = patch_jump(text, args.jump, args.jump_id, args.jump_sel,
                          args.jump_char, args.jump_state)
    if args.tour:
        text = patch_tour(text, parse_tour(args.tour), args.dwell)
    main_c.write_text(text)

    mod = load_builder()
    mod.RT_DIR = rt
    mod.RENDER_DIR = render
    mod.OUT_DIR = OUT_DIR
    mod.OBJ_DIR = OUT_DIR / "obj"
    mod.GEN_DIR = OUT_DIR / "gen"
    mod.NITRO_DIR = OUT_DIR / "nitro"
    for d in (mod.OUT_DIR, mod.OBJ_DIR, mod.GEN_DIR, mod.NITRO_DIR):
        d.mkdir(parents=True, exist_ok=True)
    mod.EXTRA_DEFINES = ["-DX5_AUTO_INPUT"]
    if args.trace or args.trace_custom:
        mod.EXTRA_DEFINES += ["-DX5_TRACE_STATE", "-DX5_DEBUG_LOGS"]
    import json
    layout = json.load(open(mod.LINK_DIR / "layout.json"))
    unresolved = mod.parse_unresolved(mod.LINK_DIR / "unresolved.txt")
    elf = mod.compile_all(layout, unresolved, link=True)
    mod.package(elf, args.out)


if __name__ == "__main__":
    main()
