#!/usr/bin/env python3
"""Pre-bake Mega Man X5 VAB samples to PCM16LE at 18.9 kHz for ARM7 playback.

Reuses the exact VAG ADPCM decode and voice step model from x5_spu.c:
  - decode each VAB sample body until the VAG stop/loop block;
  - resample at pitch register 0x1000 (step = (4096*7*16)/3 in 16.16),
    matching the current 18900 Hz SPU output;
  - preserve one-shot/loop metadata;
  - emit one contiguous PCM container per VAB plus manifest.json.

Output: build/native/x5-audio/sfx/bNNN.pcm + manifest.json
"""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DAT = ROOT / "private/x5-disc/ROCK_X5.DAT"
CATALOG = ROOT / "build/native/x5-audio/sound_catalog.json"
OUT = ROOT / "build/native/x5-audio/sfx"
RATE = 18900
STEP = ((4096 * 7) << 4) // 3  # same 16.16 input samples/output sample as x5_spu

ADPCM_POS = (0, 60, 115, 98, 122)
ADPCM_NEG = (0, 0, -52, -55, -60)


def fnv1a(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def clamp16(v: int) -> int:
    if v > 32767:
        return 32767
    if v < -32768:
        return -32768
    return v


def decode_block(block: bytes, hist1: int, hist2: int):
    shift_in = block[0] & 0x0F
    shift = 9 if shift_in > 12 else 12 - shift_in
    flt = (block[0] >> 4) & 0x07
    if flt > 4:
        flt = 4
    f0 = ADPCM_POS[flt]
    f1 = ADPCM_NEG[flt]
    flags = block[1]
    prev, prev2 = hist1, hist2
    out = []
    for i in range(14):
        byte = block[2 + i]
        for n in range(2):
            nib = (byte >> (n * 4)) & 0x0F
            if nib & 8:
                nib -= 16
            s = nib * (1 << shift) + ((prev * f0) >> 6) + ((prev2 * f1) >> 6)
            fin = clamp16(s)
            out.append(fin)
            prev2, prev = prev, fin
    return out, prev, prev2, flags


def decode_vag(data: bytes):
    """Return (pcm44100, loop_start, looped) matching x5_spu_decode_next."""
    pcm: list[int] = []
    hist1 = hist2 = 0
    repeat_sample = 0
    looped = False
    for off in range(0, len(data) - 15, 16):
        block = data[off:off + 16]
        samples, hist1, hist2, flags = decode_block(block, hist1, hist2)
        start = len(pcm)
        pcm.extend(samples)
        if flags & 4:
            repeat_sample = start
        if flags & 1:
            if flags & 2:
                looped = True
            break
    return pcm, repeat_sample, looped


def resample(pcm: list[int], loop_start: int, looped: bool):
    n = len(pcm)
    if n == 0:
        return [], 0, False
    out: list[int] = []
    # x5_spu voice starts at phase 0 with cur=raw[0], next=raw[1].
    limit = n - 1
    phase = 0
    while (phase >> 16) < limit:
        idx = phase >> 16
        frac = phase & 0xFFFF
        cur = pcm[idx]
        nxt = pcm[idx + 1]
        out.append(clamp16(cur + (((nxt - cur) * frac) >> 16)))
        phase += STEP
    if not out:
        out = [pcm[0]]
    if looped:
        lp = (loop_start * 65536 + STEP // 2) // STEP
        if lp < 0:
            lp = 0
        if lp >= len(out):
            lp = 0
        if lp & 1:
            lp += 1
        if lp >= len(out):
            lp = 0
        loop_flag = 1 if lp < len(out) else 0
    else:
        lp = 0
        loop_flag = 0
    # Hardware PCM16 registers address pairs of samples.
    if len(out) & 1:
        out.append(0)
    if loop_flag and (lp & 1):
        lp += 1
    if loop_flag and lp >= len(out):
        out = []
        lp = 0
        loop_flag = 0
    while len(out) < 8:
        out.append(0)
    return out, lp, bool(loop_flag)


def main() -> int:
    catalog = json.loads(CATALOG.read_text())
    dat = DAT.read_bytes()
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("b*.pcm"):
        old.unlink()
    banks = []
    seen: dict[tuple[int, int], int] = {}
    total_bytes = 0
    total_samples = 0
    total_members = 0
    for v in catalog["vabs"]:
        total_members += 1
        ho = v["header_offset"] + v["pBAV_offset"]
        hlen = v["vab_header_len"]
        hdr = dat[ho:ho + hlen]
        if hdr[:3] != b"pBA":
            raise SystemExit(f"vab {v['member']}: bad magic {hdr[:4]!r}")
        ver = struct.unpack_from("<I", hdr, 4)[0]
        fsize = struct.unpack_from("<I", hdr, 12)[0]
        ps, ts, vs = struct.unpack_from("<HHH", hdr, 18)
        maxp = 128 if ver >= 5 else 64
        unit = 8 if ver >= 5 else 4
        vagtab = 32 + maxp * 16 + ps * 512
        structural = vagtab + (vs + 1) * 2
        lens = [struct.unpack_from("<H", hdr, vagtab + i * 2)[0] for i in range(vs + 1)]
        total_body = sum(lens) * unit
        hdr_copy = structural
        if fsize > total_body:
            hdrlen = fsize - total_body
            if hdrlen >= structural and hdrlen <= 0x3000:
                hdr_copy = hdrlen
        if hdr_copy > len(hdr):
            raise SystemExit(f"vab {v['member']}: header copy {hdr_copy} > {len(hdr)}")
        body = dat[v["body_offset"]:v["body_offset"] + total_body]
        if total_body > v["body_size"]:
            raise SystemExit(f"vab {v['member']}: body {v['body_size']} < {total_body}")
        header_hash = fnv1a(hdr[:hdr_copy])
        body_hash = fnv1a(body)
        key = (header_hash, body_hash)
        if key in seen:
            banks[seen[key]]["members"].append(v["member"])
            continue
        bi = len(banks)
        seen[key] = bi
        blob = bytearray()
        entries = []
        off = 0
        for vag in range(1, vs + 1):
            slen = lens[vag] * unit
            sdata = body[off:off + slen]
            off += slen
            if slen <= 0:
                entries.append({"vag": vag, "offset": len(blob), "bytes": 0,
                                "samples": 0, "loop": 0, "loop_start": 0})
                continue
            pcm441, loop_start_in, looped = decode_vag(sdata)
            pcm, loop_start, is_loop = resample(pcm441, loop_start_in, looped)
            start = len(blob)
            blob += struct.pack(f"<{len(pcm)}h", *pcm)
            pad = (-len(blob)) & 31
            blob += b"\0" * pad
            entries.append({
                "vag": vag,
                "offset": start,
                "bytes": len(pcm) * 2,
                "samples": len(pcm),
                "loop": 1 if is_loop else 0,
                "loop_start": loop_start,
            })
            total_samples += len(pcm)
        name = f"b{bi:03d}.pcm"
        (OUT / name).write_bytes(blob)
        total_bytes += len(blob)
        banks.append({
            "index": bi,
            "member": v["member"],
            "members": [v["member"]],
            "hash": header_hash,
            "body_hash": body_hash,
            "path": f"x5sfx/{name}",
            "sample_count": vs,
            "samples": entries,
        })
        if bi % 16 == 0:
            print(f"[{bi}/{len(catalog['vabs'])}] {name} {len(blob)} bytes", flush=True)
    manifest = {
        "rate": RATE,
        "base_pitch": 4096,
        "member_count": total_members,
        "bank_count": len(banks),
        "sample_count": total_samples,
        "bytes": total_bytes,
        "banks": banks,
    }
    (OUT / "manifest.json").write_text(json.dumps(manifest, separators=(",", ":")))
    print(f"baked {len(banks)} unique VAB banks ({total_members} members), {total_samples} samples, "
          f"{total_bytes} bytes ({total_bytes / (1024*1024):.2f} MiB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
