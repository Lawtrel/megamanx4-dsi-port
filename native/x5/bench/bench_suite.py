#!/usr/bin/env python3
"""Executa o build de benchmark do X5 no melonDS e coleta numeros.

- (opcional) reconstroi build/native/x5-bench/out/x5_bench.nds a partir da
  working tree atual (build_bench.py --working-tree);
- roda o melonDS DSi HLE com LimitFPS=false (coleta rapida de ciclos) ou
  LimitFPS=true (taxa real apresentada), capturando screenshots em horarios;
- decodifica o console (tela inferior) com decode_console.py;
- para LimitFPS=true calcula fps real por regressao de v0 (VSync(0)) x tempo.

Uso:
  python3 native/x5/bench/bench_suite.py --tag cur_lf1 --limitfps true \
      --times 4,8,12,16,20,24,28,32,36,40,44,48 --build
"""
from __future__ import annotations

import argparse
import re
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


def run(cmd, check=False, timeout=None):
    p = subprocess.run(cmd, text=True, capture_output=True, timeout=timeout)
    if check and p.returncode != 0:
        print("FAILED:", " ".join(str(c) for c in cmd))
        print(p.stdout[-3000:])
        print(p.stderr[-3000:])
        raise SystemExit(1)
    return p


def decode_sections(txt: str):
    """Retorna lista de (arquivo, dict_linhas) a partir da saida do decoder."""
    secs = []
    cur = None
    for ln in txt.splitlines():
        if ln.startswith("=== "):
            cur = (ln[4:].strip(), [])
            secs.append(cur)
        elif cur is not None:
            cur[1].append(ln)
    return secs


def parse_shot_time(name: str):
    m = re.search(r"_(\d+)_(\d+(?:\.\d+)?)s\.png$", name)
    if m:
        return float(m.group(2))
    m2 = re.search(r"_(\d+(?:\.\d+)?)s\.png$", name)
    return float(m2.group(1)) if m2 else 0.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--times", default="6,12,18,24,30,36,42,48,54,60")
    ap.add_argument("--limitfps", default="false")
    ap.add_argument("--rom", default=str(ROOT / "build/native/x5-bench/out/x5_bench.nds"))
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--prefix", default="b")
    args = ap.parse_args()

    if args.build:
        print("building bench (--working-tree)...", flush=True)
        p = run([sys.executable, str(HERE / "build_bench.py"), "--working-tree"], check=True)
        print("\n".join(p.stdout.splitlines()[-4:]))
    outdir = VAL_DIR / "bench" / args.tag
    if outdir.exists():
        shutil.rmtree(outdir)
    outdir.mkdir(parents=True)
    winrom = f"{WIN_VAL}\\bench_{args.tag}.nds"
    shutil.copyfile(args.rom, "/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val/bench_%s.nds" % args.tag)
    winout = f"{WIN_VAL}\\bench_{args.tag}"
    t0 = time.time()
    p = run([POWERSHELL, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
             WIN_CAP, "-Rom", winrom, "-OutDir", winout, "-TimesCsv",
             args.times, "-LimitFPS", args.limitfps, "-Prefix", args.prefix])
    print(p.stdout[-1200:])
    dt = time.time() - t0
    # copia screenshots
    win_glob = Path(f"/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val/bench_{args.tag}")
    shots = sorted(win_glob.glob("*.png"))
    for sp in shots:
        shutil.copyfile(sp, outdir / sp.name)
    try:
        Path(f"/mnt/c/Users/Administrator/AppData/Local/Temp/opencode/x5val/bench_{args.tag}.nds").unlink()
    except FileNotFoundError:
        pass
    dec = run([sys.executable, str(HERE / "decode_console.py")] +
              [str(x) for x in sorted(outdir.glob("*.png"))])
    (outdir / "console.txt").write_text(dec.stdout)
    secs = decode_sections(dec.stdout)
    # extrai v0/f por screenshot
    series = []
    for name, lines in secs:
        text = "\n".join(lines)
        m = re.search(r"X5B f=(\d+) t=(\d) v0=(\d+) vp=(\d+)", text)
        if m:
            series.append((parse_shot_time(name), int(m.group(1)), int(m.group(3)),
                           name))
    lines_out = [f"tag={args.tag} limitfps={args.limitfps} wall={dt:.1f}s shots={len(shots)}"]
    if args.limitfps.lower() in ("true", "1") and len(series) >= 2:
        # regressao linear v0 = a + b*t usando todos os pontos apos o primeiro
        # com v0>0; tambem calcula fps por pares separados >= 8s
        pts = [(t, v) for (t, f, v, n) in series if v > 0]
        if len(pts) >= 2:
            n = len(pts)
            mt = sum(t for t, _ in pts) / n
            mv = sum(v for _, v in pts) / n
            num = sum((t - mt) * (v - mv) for t, v in pts)
            den = sum((t - mt) ** 2 for t, _ in pts)
            slope = num / den if den else 0.0
            lines_out.append(f"fps_regressao_all={slope:.2f} (n={n})")
            # janela tardia: ultimos 15s
            tmax = pts[-1][0]
            late = [(t, v) for t, v in pts if t >= tmax - 15.0]
            if len(late) >= 2:
                n2 = len(late)
                mt2 = sum(t for t, _ in late) / n2
                mv2 = sum(v for _, v in late) / n2
                num2 = sum((t - mt2) * (v - mv2) for t, v in late)
                den2 = sum((t - mt2) ** 2 for t, _ in late)
                slope2 = num2 / den2 if den2 else 0.0
                lines_out.append(f"fps_regressao_ult15s={slope2:.2f} (t={late[0][0]:.1f}..{late[-1][0]:.1f}s)")
            for (t, f, v, name) in series:
                lines_out.append(f"  t={t:6.2f}s f={f:6d} v0={v:6d}")
    for name, lines in secs:
        text = "\n".join(lines)
        if "X5B f=" in text:
            lines_out.append("--- " + name)
            lines_out.extend(lines)
    (outdir / "summary.txt").write_text("\n".join(lines_out) + "\n")
    print("\n".join(lines_out[:20]))
    print("resultados em", outdir)


if __name__ == "__main__":
    main()
