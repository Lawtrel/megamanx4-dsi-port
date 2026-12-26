#!/usr/bin/env python3
"""Sweep de validacao de fases do X5 no melonDS (builds de teste em build/).

Para cada (c,d) da tabela de fases: gera ROM de teste com cheat de salto
(native/x5/bench/val_build.py --jump), roda no melonDS DSi HLE com
LimitFPS=false, captura screenshots e decodifica o console (tela inferior)
para confirmar se a fase chegou ao estado 10 (jogavel) ou travou/crashou.

Nao edita fontes versionados; tudo fica em build/native/x5-val e no temp do
Windows (limpo depois).
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
VAL_DIR = ROOT / "build/native/x5-val"
WIN_VAL = r"C:\Users\Administrator\AppData\Local\Temp\opencode\x5val"
WIN_CAP = r"C:\Users\Administrator\AppData\Local\Temp\opencode\x5emu\val_capture.ps1"
POWERSHELL = "/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"


def run(cmd, check=False):
    p = subprocess.run(cmd, text=True, capture_output=True)
    if check and p.returncode != 0:
        print("FAILED:", " ".join(str(c) for c in cmd))
        print(p.stdout[-2000:])
        print(p.stderr[-2000:])
        raise SystemExit(1)
    return p


def build_stage(c, d, ident, sel, char, out_nds, src_root=None):
    jump = f"{c},{d},{ident},{sel},{char}"
    cmd = [sys.executable, str(HERE / "val_build.py"), "--preset",
           "keep_pushing", "--jump", jump, "--out", str(out_nds)]
    if src_root:
        cmd += ["--src-root", str(src_root)]
    p = run(cmd, check=True)
    return p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stages", required=True,
                    help="lista 'tag:c,d[,id,sel,char];...' ex.: 0,0;1,0;2,0")
    ap.add_argument("--tag", required=True)
    ap.add_argument("--times", default="4,8,11,14,17,20,23,26,29,32,35")
    ap.add_argument("--limitfps", default="false")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--src-root", default=None)
    args = ap.parse_args()

    outdir = VAL_DIR / "sweep" / args.tag
    outdir.mkdir(parents=True, exist_ok=True)
    summary = outdir / "summary.txt"
    winout = WIN_VAL + "\\sweep_" + args.tag
    items = []
    for item in args.stages.split(";"):
        item = item.strip()
        if not item:
            continue
        p = [int(x, 0) for x in item.split(",")]
        c, d = p[0], p[1]
        ident = p[2] if len(p) > 2 else 0
        sel = p[3] if len(p) > 3 else 0
        char = p[4] if len(p) > 4 else 0
        items.append((c, d, ident, sel, char))

    lines = []
    for i, (c, d, ident, sel, char) in enumerate(items):
        label = f"c{c}d{d}_i{ident}_s{sel}_ch{char}"
        marker = outdir / f"{label}.txt"
        shots_prefix = f"s{i:02d}_{label}"
        shots = sorted(outdir.glob(f"s{i:02d}_*.png"))
        if marker.exists() and shots and not args.force:
            print(f"[{i+1}/{len(items)}] {label}: cache")
            continue
        nds = VAL_DIR / "tmp" / f"sweep_{args.tag}_{i:02d}.nds"
        nds.parent.mkdir(parents=True, exist_ok=True)
        print(f"[{i+1}/{len(items)}] build {label}...", flush=True)
        build_stage(c, d, ident, sel, char, nds, args.src_root)
        winrom = f"{WIN_VAL}\\sweep_{args.tag}_{i:02d}.nds"
        shutil.copyfile(nds, f"/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val/sweep_{args.tag}_{i:02d}.nds")
        t0 = time.time()
        p = run([POWERSHELL, "-NoProfile", "-ExecutionPolicy", "Bypass",
                 "-File", WIN_CAP, "-Rom", winrom, "-OutDir", winout,
                 "-TimesCsv", args.times, "-LimitFPS", args.limitfps,
                 "-Prefix", f"s{i:02d}"])
        dt = time.time() - t0
        # copia screenshots para o WSL
        win_shots = list(Path("/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val").glob(f"sweep_{args.tag}/*.png"))
        for sp in win_shots:
            if sp.name.startswith(f"s{i:02d}_"):
                shutil.copyfile(sp, outdir / sp.name)
        # decodifica console
        dec = run([sys.executable, str(HERE / "decode_console.py")] +
                  [str(p2) for p2 in sorted(outdir.glob(f"s{i:02d}_*.png"))])
        txt = dec.stdout
        marker.write_text(txt)
        # classifica por secao (cada screenshot tem um bloco "=== ...")
        secs = []
        cur = None
        for ln in txt.splitlines():
            if ln.startswith("=== "):
                cur = [ln, ""]
                secs.append(cur)
            elif cur is not None:
                cur[1] += ln + "\n"
        loaded_at = None
        crash_at = None
        for k, (hdr, body) in enumerate(secs):
            if loaded_at is None and "st=10" in body and not ("EXCECAO" in body):
                loaded_at = k
            if crash_at is None and ("EXCECAO" in body or "Travado" in body):
                crash_at = k
        if crash_at is None and "EXITED" in p.stdout:
            crash_at = 99
        if loaded_at is not None and (crash_at is None or crash_at > loaded_at):
            status = "LOAD_OK" if crash_at is None else "LOAD_OK_THEN_CRASH"
        elif loaded_at is None and crash_at is not None:
            status = "CRASH_BEFORE_LOAD"
        elif loaded_at is not None and crash_at is not None and crash_at <= loaded_at:
            status = "CRASH_BEFORE_LOAD"
        else:
            status = "STUCK"
        # limpa NDS do sweep
        try:
            Path(f"/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val/sweep_{args.tag}_{i:02d}.nds").unlink()
        except FileNotFoundError:
            pass
        msg = f"{label}: {status} ({dt:.1f}s) loaded_at={loaded_at} crash_at={crash_at}"
        print(msg, flush=True)
        lines.append(msg)
    summary.write_text("\n".join(lines) + "\n")
    print("summary:", summary)


if __name__ == "__main__":
    main()
