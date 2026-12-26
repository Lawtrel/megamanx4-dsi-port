#!/usr/bin/env python3
"""Stage prepared X5 extras into a NitroFS-shaped directory for packaging.

Layout produced under --out (default build/native/x5-content-stage):
    x5audio/music/00.pcm .. 1e.pcm + music_manifest.json  (31 PCM tracks)
    movies/00.xmv 00.pcm 01.xmv 01.pcm + manifest.json     (when prepared)
    audio/sfx/<files>                                     (optional baked SFX)
    content_manifest.json                                 (sizes + sha256)

The music path `x5audio/music/NN.pcm` matches the NitroFS search contract in
native/x5/runtime/x5_audio.h (x5music/NN.pcm, x5audio/music/NN.pcm or root
x5mNN.pcm).  This script never edits build_x5_runtime.py or the NDS.  The
packager/main agent can copy/overlay this tree into NITRO_DIR before ndstool,
or copy the files explicitly.  It refuses to fake missing movies unless
--allow-missing.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
MUSIC_COUNT = 31
MUSIC_DEST = "x5audio/music"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def link_or_copy(src: Path, dst: Path):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        dst.unlink()
    try:
        os.link(src, dst)
    except OSError:
        shutil.copyfile(src, dst)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=str(ROOT / "build/native/x5-content-stage"))
    ap.add_argument("--music", default=str(ROOT / "build/native/x5-audio/music"))
    ap.add_argument("--movies", default=str(ROOT / "build/native/x5-movies"))
    ap.add_argument("--sfx", default=str(ROOT / "build/native/x5-audio/sfx"))
    ap.add_argument("--allow-missing", action="store_true",
                    help="do not fail when movies are not prepared (FFmpeg absent)")
    args = ap.parse_args()

    out = Path(args.out)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    files = []

    music = Path(args.music)
    missing_music = [f"{i:02x}.pcm" for i in range(MUSIC_COUNT)
                     if not (music / f"{i:02x}.pcm").is_file()]
    if missing_music:
        raise SystemExit(f"missing music PCMs in {music}: {missing_music[:6]}"
                         " (run native/x5/content/prepare_x5_music.py)")
    for i in range(MUSIC_COUNT):
        src = music / f"{i:02x}.pcm"
        dst = out / MUSIC_DEST / src.name
        link_or_copy(src, dst)
        files.append({"path": f"{MUSIC_DEST}/{src.name}", "bytes": dst.stat().st_size,
                      "sha256": sha256(dst)})
    if (music / "music_manifest.json").is_file():
        dst = out / MUSIC_DEST / "music_manifest.json"
        link_or_copy(music / "music_manifest.json", dst)
        files.append({"path": f"{MUSIC_DEST}/music_manifest.json",
                      "bytes": dst.stat().st_size, "sha256": sha256(dst)})

    movies = Path(args.movies)
    movie_names = ["00.xmv", "00.pcm", "01.xmv", "01.pcm"]
    missing_movies = [n for n in movie_names if not (movies / n).is_file()]
    if missing_movies:
        if not args.allow_missing:
            raise SystemExit(f"missing movies in {movies}: {missing_movies} "
                             "(install FFmpeg and run prepare_x5_movies.py, "
                             "or pass --allow-missing)")
        print(f"AVISO: filmes ausentes: {missing_movies} "
              f"(prepare com prepare_x5_movies.py quando houver FFmpeg)")
    else:
        for n in movie_names + ["manifest.json"]:
            src = movies / n
            if src.is_file():
                dst = out / "movies" / n
                link_or_copy(src, dst)
                files.append({"path": f"movies/{n}", "bytes": dst.stat().st_size,
                              "sha256": sha256(dst)})

    sfx = Path(args.sfx)
    if sfx.is_dir():
        for src in sorted(sfx.iterdir()):
            if src.is_file():
                dst = out / "audio/sfx" / src.name
                link_or_copy(src, dst)
                files.append({"path": f"audio/sfx/{src.name}",
                              "bytes": dst.stat().st_size, "sha256": sha256(dst)})

    manifest = {"files": files, "total_bytes": sum(f["bytes"] for f in files),
                "notes": [f"music: {MUSIC_DEST}/NN.pcm, PCM16LE mono 18900 Hz, tracks 00..1e; flag=0 one-shot, flag=1 loop",
                          "movies: movies/00.xmv 00.pcm 01.xmv 01.pcm, X4MV0001 256x192 15 fps + PCM16LE mono 18900 Hz (X4 movie codec)"]}
    (out / "content_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"staged {len(files)} files, {manifest['total_bytes']} bytes ({manifest['total_bytes']/1e6:.1f} MB) -> {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
