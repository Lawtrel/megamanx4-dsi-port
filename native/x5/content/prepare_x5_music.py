#!/usr/bin/env python3
"""Prepare the 31 X5 BGM/voice streams from XA/BGM.XA as PCM16LE mono 18900 Hz.

The track table is D_800705DC in SLUS_013.34 (31 entries of 4 u32):
    start_sector, end_sector, xa_channel, flag
Sectors are absolute indices inside XA/BGM.XA and the eight XA channels are
interleaved: track k uses sectors s in [start, end) with s % 8 == channel.

Input: either the original MODE2/2352 dump (read-only) or the 2336-byte/sector
extracted BGM.XA from referencias/mmx5-decomp/extracted/us/XA/BGM.XA.
Output: <out>/NN.pcm (NN = 00..1e) and <out>/music_manifest.json.
No game data is copied outside WSL and no original file is modified.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REF = ROOT / "referencias/mmx5-decomp"
EXE = ROOT / "private/x5-disc/SLUS_013.34"
EXE_SHA1 = "476e55ff4ac698a1ee0654c0f08804a5837bd2f3"
DEFAULT_DISC = Path("/mnt/c/Users/Administrator/Documents/Dump/Mega Man X5.bin")
EXTRACTED_XA = REF / "extracted/us/XA/BGM.XA"
BGM_LBA = 35289
BGM_SECTORS = 194328
TRACKS = 31
TABLE_VA = 0x800705DC
STAGE_BGM_VA = 0x800707CC
STAGE_BGM_LEN = 0xB8
STAGE2_BGM_VA = 0x80070884
STAGE2_BGM_LEN = 0x2E
SOUND_TEST_VA = 0x80071048
SOUND_TEST_COUNT = 31
SAMPLE_RATE = 18900
SAMPLES_PER_SECTOR = 1008  # stereo 4-bit XA 37800 Hz -> mono 18900 Hz


def exe_off(va: int) -> int:
    return va - 0x80010000 + 0x800


def read_tables(exe: bytes):
    if hashlib.sha1(exe).hexdigest() != EXE_SHA1:
        raise SystemExit("SLUS_013.34 sha1 mismatch: not the USA X5 executable")
    tracks = []
    for i in range(TRACKS):
        start, end, channel, flag = __import__("struct").unpack_from(
            "<IIII", exe, exe_off(TABLE_VA + i * 16))
        tracks.append({"index": i, "start": start, "end": end,
                       "channel": channel, "flag": flag})
    stage = exe[exe_off(STAGE_BGM_VA):exe_off(STAGE_BGM_VA) + STAGE_BGM_LEN]
    stage2 = exe[exe_off(STAGE2_BGM_VA):exe_off(STAGE2_BGM_VA) + STAGE2_BGM_LEN]
    sound_test = list(exe[exe_off(SOUND_TEST_VA):exe_off(SOUND_TEST_VA) + SOUND_TEST_COUNT])
    return tracks, stage, stage2, sound_test


def build_decoder(out_dir: Path) -> Path:
    decoder = out_dir / "xa_to_pcm_x5"
    src = ROOT / "native/x5/content/xa_to_pcm_x5.c"
    decoder.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["gcc", "-std=gnu11", "-O2", str(src), "-o", str(decoder)], check=True)
    return decoder


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=str(ROOT / "build/native/x5-audio/music"))
    ap.add_argument("--disc", default=str(DEFAULT_DISC),
                    help="raw MODE2/2352 dump (default: %(default)s)")
    ap.add_argument("--extracted", action="store_true",
                    help="use the extracted 2336-byte/sector BGM.XA instead of the raw dump")
    ap.add_argument("--only", type=int, default=None, help="decode only this track index")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    exe = EXE.read_bytes()
    tracks, stage, stage2, sound_test = read_tables(exe)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    decoder = build_decoder(ROOT / "build/tmp/x5-content")

    if args.extracted:
        source = EXTRACTED_XA
        if not source.is_file():
            raise SystemExit(f"missing extracted XA: {source}")
        if source.stat().st_size != BGM_SECTORS * 2336:
            raise SystemExit(f"{source}: unexpected size {source.stat().st_size}")
        input_args = ["--extracted", str(source), str(BGM_LBA)]
    else:
        source = Path(args.disc)
        if not source.is_file():
            raise SystemExit(f"missing raw dump: {source} (or pass --extracted)")
        need = (BGM_LBA + BGM_SECTORS) * 2352
        if source.stat().st_size < need:
            raise SystemExit(f"{source}: too small for BGM.XA")
        input_args = [str(source), str(BGM_LBA)]

    records = []
    for t in tracks:
        i, start, end, ch, flag = t["index"], t["start"], t["end"], t["channel"], t["flag"]
        if ch > 7 or start >= end or end > BGM_SECTORS or (start & 7) != ch:
            raise SystemExit(f"track {i}: bad table entry {t}")
        if args.only is not None and i != args.only:
            continue
        target = out_dir / f"{i:02x}.pcm"
        tmp = target.with_suffix(".pcm.tmp")
        r = subprocess.run([str(decoder)] + input_args + [str(ch), str(start), str(end), str(tmp)],
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise SystemExit(f"track {i}: decoder failed ({r.returncode}): {r.stderr.strip()}")
        tmp.replace(target)
        parts = r.stdout.split()
        audio_sectors, null_sectors = int(parts[0]), int(parts[3])
        samples = target.stat().st_size // 2
        rec = dict(t, audio_sectors=audio_sectors, null_sectors=null_sectors,
                   samples=samples, sample_rate=SAMPLE_RATE, format="PCM16LE mono",
                   bytes=target.stat().st_size, seconds=round(samples / SAMPLE_RATE, 3),
                   sha256=sha256(target), file=target.name)
        records.append(rec)
        if not args.quiet:
            print(f"track {i:2d}: ch{ch} [{start:6d},{end:6d}) flag={flag} "
                  f"audio={audio_sectors:5d} null={null_sectors:5d} "
                  f"{rec['seconds']:7.2f}s {rec['bytes']:9d}B", flush=True)

    manifest = {
        "source": "XA/BGM.XA",
        "disc_lba": BGM_LBA,
        "bgm_sectors": BGM_SECTORS,
        "executable_sha1": EXE_SHA1,
        "track_table_va": hex(TABLE_VA),
        "sample_rate": SAMPLE_RATE,
        "format": "PCM16LE mono",
        "samples_per_sector": SAMPLES_PER_SECTOR,
        "track_count": TRACKS,
        "tracks": records,
        "stage_bgm_table_va": hex(STAGE_BGM_VA),
        "stage_bgm_raw_hex": stage.hex(),
        "stage2_bgm_table_va": hex(STAGE2_BGM_VA),
        "stage2_bgm_raw_hex": stage2.hex(),
        "sound_test_table_va": hex(SOUND_TEST_VA),
        "sound_test_tracks": sound_test,
        "total_bytes": sum(r["bytes"] for r in records),
    }
    (out_dir / "music_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"prepared {len(records)} tracks, {manifest['total_bytes']} bytes -> {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
