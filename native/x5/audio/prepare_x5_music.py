#!/usr/bin/env python3
"""Decode Mega Man X5's 31 BGM.XA selections to PCM16LE mono @ 18900 Hz.

Reads the verified USA executable (private/x5-disc/SLUS_013.34) for the XA
track table D_800705DC (31 entries: start_sector, end_sector, channel,
loop_flag) and decodes each track from the user's original X5 disc or from
the decomp's already-extracted 2336-byte XA sector file (read-only).

Outputs (default build/native/x5-audio/music):
  x5m00.pcm .. x5m1e.pcm   PCM16LE mono, 18900 Hz
  manifest.json             track table, sample counts, sha256, sizes

The runtime streams these files from NitroFS root (x5mNN.pcm) and maps the
CD-XA filter channel + Setloc LBA issued by the game to the matching track.
No game bytes are written into the source tree.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
EXE = ROOT / "private/x5-disc/SLUS_013.34"
EXE_SHA1 = "476e55ff4ac698a1ee0654c0f08804a5837bd2f3"
BGM_LBA = 35289
BGM_SECTORS = 194328
TRACK_TABLE_VA = 0x800705DC
TRACK_COUNT = 31
DEFAULT_XA = ROOT / "referencias/mmx5-decomp/extracted/us/XA/BGM.XA"
OUT_DEFAULT = ROOT / "build/native/x5-audio/music"
TOOL = ROOT / "build/native/x5-audio/x5_xa_decode"


def sha1(path: Path) -> str:
    h = hashlib.sha1()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def load_table() -> list[tuple[int, int, int, int]]:
    exe = EXE.read_bytes()
    assert hashlib.sha1(exe).hexdigest() == EXE_SHA1, "SLUS_013.34 checksum mismatch"
    # PS-X EXE: payload starts at file offset 0x800, loaded at 0x80010000.
    off = 0x800 + (TRACK_TABLE_VA - 0x80010000)
    rows = []
    for i in range(TRACK_COUNT):
        start, end, ch, flags = struct.unpack_from("<IIII", exe, off + i * 16)
        assert 0 <= start < end <= BGM_SECTORS, (i, start, end)
        assert ch < 8 and (flags & 0xFFFFFF00) == 0 and (flags & 0xFF) in (0, 1), (
            i, ch, flags)
        rows.append((start, end, ch, flags & 0xFF))
    return rows


def build_decoder() -> Path:
    TOOL.parent.mkdir(parents=True, exist_ok=True)
    src = ROOT / "native/x5/audio/x5_xa_decode.c"
    need = (not TOOL.exists()) or TOOL.stat().st_mtime < src.stat().st_mtime
    if need:
        subprocess.run(["gcc", "-std=gnu11", "-O3", "-Wall", "-Wextra",
                        str(src), "-o", str(TOOL)], check=True)
    return TOOL


def choose_source(explicit: str | None) -> tuple[Path, str, int]:
    """Return (path, format, base_sector)."""
    candidates: list[tuple[Path, str, int]] = []
    if explicit:
        candidates.append((Path(explicit), "auto", 0))
    env = os.environ.get("X5_DISC")
    if env:
        candidates.append((Path(env), "auto", 0))
    candidates.append((DEFAULT_XA, "xa", 0))
    # Fall back to the local raw dump registered for the X5 preparation.
    for raw in (Path("/mnt/c/Users/Administrator/Documents/Dump/Mega Man X5.bin"),
                ROOT / "private/x5-disc/disc.bin"):
        candidates.append((raw, "raw", BGM_LBA))
    for path, fmt, base in candidates:
        if not path.is_file():
            continue
        size = path.stat().st_size
        if fmt == "auto":
            if size == 582954960:
                fmt, base = "raw", BGM_LBA
            elif size == BGM_SECTORS * 2336:
                fmt, base = "xa", 0
            else:
                continue
        if fmt == "raw" and size % 2352:
            continue
        if fmt == "xa" and size != BGM_SECTORS * 2336:
            continue
        return path, fmt, base
    raise SystemExit("BGM.XA source not found: pass the disc BIN or decomp extracted BGM.XA")


def matching_sectors(source: Path, fmt: str, base: int,
                     start: int, end: int, channel: int) -> int:
    stride = 2352 if fmt == "raw" else 2336
    hdr_off = 12 if fmt == "raw" else 0
    count = 0
    with source.open("rb") as f:
        for s in range(start, end):
            f.seek((base + s) * stride + hdr_off)
            h = f.read(4)
            if len(h) == 4 and h[0] == 1 and h[1] == channel and (h[2] & 0x44) == 0x44:
                count += 1
    return count


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", default=None,
                    help="raw X5 disc BIN or extracted 2336-byte BGM.XA")
    ap.add_argument("--out", default=str(OUT_DEFAULT))
    ap.add_argument("--only", type=int, default=None, help="decode a single track")
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    table = load_table()
    source, fmt, base = choose_source(args.source)
    decoder = build_decoder()
    print(f"source={source} format={fmt} tracks={len(table)} out={out}")

    records = []
    for index, (start, end, ch, loop) in enumerate(table):
        target = out / f"x5m{index:02x}.pcm"
        matches = matching_sectors(source, fmt, base, start, end, ch)
        expected_samples = matches * 1008
        if args.only is not None and index != args.only:
            continue
        # Decode when missing or size not matching the sector census.
        if not target.is_file() or target.stat().st_size != expected_samples * 2:
            proc = subprocess.run(
                [str(decoder), str(source), fmt, str(start), str(end), str(ch), str(target)],
                check=True, capture_output=True, text=True)
            got = target.stat().st_size // 2
            if got != expected_samples:
                raise SystemExit(f"track {index}: got {got} samples, expected {expected_samples}: {proc.stdout} {proc.stderr}")
        samples = target.stat().st_size // 2
        record = {
            "index": index,
            "file": target.name,
            "channel": ch,
            "start_sector": start,
            "end_sector": end,
            "absolute_start_lba": BGM_LBA + start,
            "absolute_end_lba": BGM_LBA + end,
            "loop": bool(loop),
            "matching_sectors": matches,
            "samples": samples,
            "seconds": round(samples / 18900.0, 3),
            "bytes": target.stat().st_size,
            "sha256": sha256(target),
            "sample_rate": 18900,
            "format": "PCM16LE mono",
        }
        records.append(record)
        print(f"  {index:2d} x5m{index:02x}.pcm ch={ch} [{start},{end}) "
              f"loop={loop} {record['seconds']:.1f}s {record['bytes']} bytes", flush=True)

    if args.only is None:
        manifest = {
            "title": "Mega Man X5 BGM.XA",
            "source": str(source),
            "source_format": fmt,
            "disc_sha1": "10709231f857636b5ccd3cd9acebc91458dcb5fd",
            "bgm_xa_lba": BGM_LBA,
            "sample_rate": 18900,
            "format": "PCM16LE mono",
            "track_count": len(records),
            "total_bytes": sum(r["bytes"] for r in records),
            "total_seconds": round(sum(r["seconds"] for r in records), 1),
            "tracks": records,
            "physical_playback_tested": False,
        }
        (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"Prepared {len(records)} tracks, {manifest['total_bytes']} bytes, "
              f"{manifest['total_seconds']}s")


if __name__ == "__main__":
    main()
