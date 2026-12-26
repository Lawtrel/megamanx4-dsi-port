#!/usr/bin/env python3
"""Prepare the two X5 FMV streams (CAPLOGO, X5OP) as DSi-native X4MV0001 movies.

Sources:
  - SLUS_013.34 table D_80070C34 (2 descriptors of 12 bytes):
        u32 file_id, u16 frames, u16 ring_words, u16 flag, u16 skip_mask
        entry 0 = {172 (CAPLOGO.STR), 90, 40, 1, 0x800}
        entry 1 = {173 (X5OP.STR),   989, 25, 1, 0x8F0}
    (skip_mask is tested against the pad buttons in func_8001A028/A30C.)
  - STR files from the original MODE2/2352 dump (read-only) or the 2336-byte
    extracted copies in referencias/mmx5-decomp/extracted/us/STR (read-only).

The game's movie loop stops at the frame count in D_80070C34 (90 / 989); the
STR headers contain 93 / 998 frame numbers, i.e. trailing frames are ignored.

Build-time only: FFmpeg decodes PSX STR/MDEC and XA audio; movie_encode.c
(native/movie_encode.c + native/src/x4_movie.c) converts 256x192 BGR555 frames
to LZ10 X4MV0001 frames.  The DSi plays them with native/src/x4_movie.c.
Output: <out>/00.xmv, 00.pcm (CAPLOGO), 01.xmv, 01.pcm (X5OP), manifest.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REF = ROOT / "referencias/mmx5-decomp"
EXE = ROOT / "private/x5-disc/SLUS_013.34"
EXE_SHA1 = "476e55ff4ac698a1ee0654c0f08804a5837bd2f3"
DEFAULT_DISC = Path("/mnt/c/Users/Administrator/Documents/Dump/Mega Man X5.bin")
EXTRACTED_STR = REF / "extracted/us/STR"
MANIFEST = REF / "extracted/us/manifest.jsonl"
TABLE_VA = 0x80070C34
STR_SHA1 = {
    "STR/CAPLOGO.STR": "7bc35ac7a4be10c192eab1263a1ee09bc53b5adb",
    "STR/X5OP.STR": "7979db9c1254383c8589e02b85685c79f864d002",
}
OUT_FPS = 15
OUT_RATE = 18900
OUT_W, OUT_H = 256, 192
SAMPLES_PER_FRAME = OUT_RATE // OUT_FPS  # 1260


def exe_off(va: int) -> int:
    return va - 0x80010000 + 0x800


def sha1(data: bytes) -> str:
    return hashlib.sha1(data).hexdigest()


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def read_movie_table():
    exe = EXE.read_bytes()
    if sha1(exe) != EXE_SHA1:
        raise SystemExit("SLUS_013.34 sha1 mismatch: not the USA X5 executable")
    out = []
    for i in range(2):
        file_id, frames, ring, flag, skip_mask = struct.unpack_from(
            "<IHHHH", exe, exe_off(TABLE_VA + i * 12))
        out.append({"id": i, "file_id": file_id, "pad": file_id >> 16,
                    "frames": frames, "ring_words": ring, "flag": flag,
                    "skip_mask": skip_mask})
    return out


def read_disc_manifest():
    entries = {}
    for line in MANIFEST.read_text().splitlines():
        r = json.loads(line)
        if r.get("kind") == "file":
            entries[r["path"]] = r
    return entries


def str_names(entry, disc_entries):
    fid = entry["file_id"]
    name = {172: "STR/CAPLOGO.STR", 173: "STR/X5OP.STR"}.get(fid)
    if not name or name not in disc_entries:
        raise SystemExit(f"unknown movie file id {fid}")
    d = disc_entries[name]
    sectors = d["sectors"]
    if d["size"] != sectors * 2048:
        raise SystemExit(f"{name}: unexpected ISO size {d['size']}")
    return name, d["lba"], sectors


def write_raw_str_from_disc(disc: Path, lba: int, sectors: int, dst: Path):
    with disc.open("rb") as f:
        f.seek(lba * 2352)
        raw = f.read(sectors * 2352)
    if len(raw) != sectors * 2352:
        raise SystemExit(f"short read from {disc} at LBA {lba}")
    dst.write_bytes(raw)
    return raw


def write_raw_str_from_extracted(name: str, sectors: int, dst: Path):
    src = EXTRACTED_STR / Path(name).name
    payload = src.read_bytes()
    if len(payload) != sectors * 2336:
        raise SystemExit(f"{src}: expected {sectors * 2336} bytes, got {len(payload)}")
    out = bytearray()
    lba0 = 0
    for i in range(sectors):
        sec = bytearray(2352)
        sec[0] = 0
        sec[1:11] = b"\xff" * 10
        sec[11] = 0
        frames = lba0 + i + 150
        f = frames % 75
        s = (frames // 75) % 60
        m = (frames // (75 * 60)) % 100
        sec[12] = ((m // 10) << 4) | (m % 10)
        sec[13] = ((s // 10) << 4) | (s % 10)
        sec[14] = ((f // 10) << 4) | (f % 10)
        sec[15] = 2
        sec[16:2352] = payload[i * 2336:(i + 1) * 2336]
        out += sec
    dst.write_bytes(bytes(out))
    return bytes(out)


def payload_sha1(raw: bytes, sectors: int) -> str:
    h = hashlib.sha1()
    for i in range(sectors):
        h.update(raw[i * 2352 + 16:(i + 1) * 2352])
    return h.hexdigest()


def parse_str_info(raw: bytes):
    n = len(raw) // 2352
    video = audio = nulls = end = 0
    max_frame_no = 0
    for i in range(n):
        sub = raw[i * 2352 + 18]
        if sub == 0x48:
            video += 1
            d = raw[i * 2352 + 24:i * 2352 + 24 + 20]
            if len(d) >= 20 and struct.unpack_from("<H", d, 0)[0] == 0x0160:
                w = struct.unpack_from("<10H", d, 0)
                max_frame_no = max(max_frame_no, w[4])
        elif sub == 0x64:
            audio += 1
        elif sub == 0:
            nulls += 1
        elif sub == 0xE4:
            end += 1
    return {"sectors": n, "video_sectors": video, "audio_sectors": audio,
            "null_sectors": nulls, "end_sectors": end,
            "max_str_frame_number": max_frame_no}


def find_ffmpeg():
    for key in ("X5_FFMPEG", "X4_FFMPEG"):
        v = os.environ.get(key)
        if v and Path(v).is_file():
            return v
    v = shutil.which("ffmpeg")
    if v:
        return v
    legacy = ROOT / "private/video-tools/imageio_ffmpeg/binaries/ffmpeg-win-x86_64-v7.1.exe"
    if legacy.is_file():
        return str(legacy)
    return None


def ffpath(ffmpeg: str, p: Path) -> str:
    if ffmpeg.lower().endswith(".exe") and sys.platform == "linux":
        return subprocess.check_output(["wslpath", "-w", str(p)], text=True).strip()
    return str(p)


def build_encoder(out_dir: Path) -> Path:
    enc = out_dir / "movie_encode"
    enc.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-I" + str(ROOT / "native"),
                    str(ROOT / "native/movie_encode.c"),
                    str(ROOT / "native/src/x4_movie.c"), "-o", str(enc)], check=True)
    return enc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=str(ROOT / "build/native/x5-movies"))
    ap.add_argument("--tmp", default=str(ROOT / "build/tmp/x5-content/movies"))
    ap.add_argument("--disc", default=str(DEFAULT_DISC))
    ap.add_argument("--from-extracted", action="store_true",
                    help="wrap the 2336-byte extracted STR files instead of reading the dump")
    ap.add_argument("--check-only", action="store_true",
                    help="validate descriptors and STR contents without FFmpeg")
    ap.add_argument("--only", type=int, default=None)
    args = ap.parse_args()

    table = read_movie_table()
    disc_entries = read_disc_manifest()
    out_dir, tmp_dir = Path(args.out), Path(args.tmp)
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)
    records = []
    for entry in table:
        if args.only is not None and entry["id"] != args.only:
            continue
        name, lba, sectors = str_names(entry, disc_entries)
        raw_path = tmp_dir / f"movie{entry['id']}.str"
        if args.from_extracted or not Path(args.disc).is_file():
            raw = write_raw_str_from_extracted(name, sectors, raw_path)
        else:
            raw = write_raw_str_from_disc(Path(args.disc), lba, sectors, raw_path)
        got = payload_sha1(raw, sectors)
        if got != STR_SHA1[name]:
            raise SystemExit(f"{name}: payload sha1 {got} != expected {STR_SHA1[name]}")
        info = parse_str_info(raw)
        print(f"movie {entry['id']}: {name} lba={lba} sectors={sectors} "
              f"table_frames={entry['frames']} str_max_frame={info['max_str_frame_number']} "
              f"video_sec={info['video_sectors']} audio_sec={info['audio_sectors']}", flush=True)
        rec = dict(entry, source=name, lba=lba, sectors=sectors,
                   **{k: v for k, v in info.items() if k != "sectors"})
        rec["expected"] = entry["frames"]
        rec["width"] = OUT_W
        rec["height"] = OUT_H
        rec["fps"] = OUT_FPS
        rec["sample_rate"] = OUT_RATE
        if not args.check_only:
            ffmpeg = find_ffmpeg()
            if not ffmpeg:
                raise SystemExit("FFmpeg not found; install it or set X5_FFMPEG. "
                                 "Use --check-only to validate sources only.")
            encoder = build_encoder(tmp_dir)
            frames = entry["frames"]
            rgb = tmp_dir / f"movie{entry['id']}.rgb"
            video = out_dir / f"{entry['id']:02d}.xmv"
            audio = out_dir / f"{entry['id']:02d}.pcm"
            base = [ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "psxstr",
                    "-i", ffpath(ffmpeg, raw_path)]
            subprocess.run(base + ["-map", "0:v:0", "-an", "-vf",
                                   f"scale={OUT_W}:{OUT_H}:flags=area",
                                   "-fps_mode", "passthrough", "-frames:v", str(frames),
                                   "-pix_fmt", "bgr555le", "-f", "rawvideo",
                                   ffpath(ffmpeg, rgb)], check=True)
            subprocess.run([str(encoder), str(rgb), str(video)], check=True)
            rgb.unlink(missing_ok=True)
            with video.open("rb") as f:
                header = f.read(32)
            if header[:8] != b"X4MV0001" or struct.unpack_from("<I", header, 20)[0] != frames:
                raise SystemExit(f"{video}: unexpected XMV header")
            subprocess.run(base + ["-map", "0:a:0", "-vn", "-ac", "1", "-ar",
                                   str(OUT_RATE), "-f", "s16le", ffpath(ffmpeg, audio)],
                           check=True)
            want = frames * SAMPLES_PER_FRAME * 2
            have = audio.stat().st_size
            with audio.open("r+b") as f:
                if have < want:
                    f.truncate(want)  # zero-extend short tail
                elif have > want:
                    f.truncate(want)
            rec["video_file"] = video.name
            rec["audio_file"] = audio.name
            rec["video_bytes"] = video.stat().st_size
            rec["audio_bytes"] = audio.stat().st_size
            rec["video_sha256"] = sha256(video)
            rec["audio_sha256"] = sha256(audio)
            print(f"  -> {video.name} {rec['video_bytes']}B  {audio.name} {rec['audio_bytes']}B",
                  flush=True)
        records.append(rec)
    if not args.check_only and args.only is None:
        files = []
        for r in records:
            for k in ("video", "audio"):
                fn = r.get(k + "_file")
                if fn:
                    files.append({"file": fn, "bytes": r[k + "_bytes"],
                                  "sha256": r[k + "_sha256"]})
        manifest = {
            "source_executable_sha1": EXE_SHA1,
            "movie_table_va": hex(TABLE_VA),
            "container": "X4MV0001 (8-byte magic, 6 u32 header, LZ10 BGR555 frames)",
            "width": OUT_W, "height": OUT_H, "fps": OUT_FPS,
            "sample_rate": OUT_RATE, "audio_format": "PCM16LE mono",
            "movies": records, "files": files,
        }
        (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"done: {len(records)} movies -> {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
