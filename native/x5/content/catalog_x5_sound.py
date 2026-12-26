#!/usr/bin/env python3
"""Catalog every VAB and pQES sequence stored in ROCK_X5.DAT.

X5 sound containers follow the same Psy-Q VAB layout as X4 (and the X4
prepare_sfx.py helpers):
  - a class-0 pack entry (kind 4/6/7) holds a header block:
        u32 pBAV_offset, u32 body_size, then a u32 SFX-command table up to
        pBAV_offset; the pBAV VAB header starts at pBAV_offset;
  - a class-2 pack entry holds the matching VAB body, with exact length
    body_size (pairing by size is unambiguous in every observed member);
  - body type kind encodes slot/vabid: 0x0000, 0x0101, 0x0202, 0x0303, 0x0505;
  - raw members 89 and 91 are wrappers with two pQES sequences (used by
    load_stage_entry_file: 8-voice and 2-voice SEPs).
This tool only reads private/x5-disc/ROCK_X5.DAT and writes a manifest (and
optional raw header/body exports under --extract for offline sound baking).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DAT = ROOT / "private/x5-disc/ROCK_X5.DAT"
INDEX = ROOT / "private/x5-disc/archive-index.json"


def u16(b, o): return struct.unpack_from("<H", b, o)[0]
def u32(b, o): return struct.unpack_from("<I", b, o)[0]


def sha1(b: bytes) -> str:
    return hashlib.sha1(b).hexdigest()


def pack_entries(raw: bytes):
    if len(raw) < 8:
        return None
    n, total = struct.unpack_from("<II", raw, 0)
    if not (0 < n and 8 + 8 * n <= 2048 and total == len(raw)):
        return None
    out, off = [], 2048
    for k in range(n):
        typ, sz = struct.unpack_from("<II", raw, 8 + 8 * k)
        out.append({"index": k, "type": typ, "class": typ >> 16, "kind": typ & 0xFFFF,
                    "offset": off, "size": sz, "data": raw[off:off + sz]})
        off = (off + sz + 2047) & ~2047
    return out


def vab_info(header: bytes, body: bytes):
    off = u32(header, 0) & 0xFFFFFF
    if off + 4 > len(header) or header[off:off + 4] != b"pBAV":
        return None
    vab = header[off:]
    version = u32(vab, 4)
    nprogs = u16(vab, 18)
    nsamples = u16(vab, 22)
    nslots = 128 if version >= 5 else 64
    tonebase = 32 + nslots * 16
    lengthbase = tonebase + nprogs * 512
    if lengthbase + (nsamples + 1) * 2 > len(vab):
        return None
    lengths = [u16(vab, lengthbase + i * 2) * (8 if version >= 5 else 4)
               for i in range(nsamples + 1)]
    pos = lengths[0]
    for n in range(nsamples):
        pos += lengths[n + 1]
    return {
        "pBAV_offset": off, "header_size": len(header),
        "vab_header_len": len(vab), "declared_body_size": u32(header, 4),
        "version": version, "nprogs": nprogs, "nsamples": nsamples,
        "nslots": nslots, "tonebase": tonebase, "lengthbase": lengthbase,
        "sample_bytes": pos, "body_size": len(body),
        "body_matches": pos == len(body),
        "commands": [(off - 8) // 4],
    }


def parse_pqes(raw: bytes):
    """Return positions of pQES inside a raw SEP wrapper."""
    out = []
    pos = 0
    while True:
        i = raw.find(b"pQES", pos)
        if i < 0:
            break
        out.append(i)
        pos = i + 4
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dat", default=str(DAT))
    ap.add_argument("--index", default=str(INDEX))
    ap.add_argument("--manifest", default=str(ROOT / "build/native/x5-audio/sound_catalog.json"))
    ap.add_argument("--extract", default=None,
                    help="optional directory for member_XXX_vabN.{hdr,body} exports")
    args = ap.parse_args()

    dat = Path(args.dat).read_bytes()
    idx = json.loads(Path(args.index).read_text())
    members = idx["data_archive"]["members"]
    if sha1(dat) != idx["data_archive"]["sha1"]:
        raise SystemExit("ROCK_X5.DAT sha1 mismatch against archive-index.json")
    extract = Path(args.extract) if args.extract else None
    if extract:
        extract.mkdir(parents=True, exist_ok=True)

    vabs, sep_members, raw_members, unmatched_headers, unmatched_bodies = [], [], [], [], []
    total_class2 = 0
    for m in members:
        mi = m["index"]
        raw = dat[m["offset"]:m["offset"] + m["size"]]
        entries = pack_entries(raw)
        if entries is None:
            p = parse_pqes(raw)
            rec = {"member": mi, "size": len(raw), "magic": raw[:8].hex(),
                   "pQES_offsets": p}
            if p:
                sep_members.append(rec)
            raw_members.append(rec)
            continue
        bodies = [e for e in entries if e["class"] == 2]
        total_class2 += len(bodies)
        used_bodies = set()
        headers = []
        for e in entries:
            if e["class"] != 0:
                continue
            d = e["data"]
            if len(d) < 8:
                continue
            off = u32(d, 0) & 0xFFFFFF
            if off + 4 <= len(d) and d[off:off + 4] == b"pBAV":
                headers.append(e)
        for he in headers:
            hd = he["data"]
            off = u32(hd, 0) & 0xFFFFFF
            declared = u32(hd, 4)
            matched = None
            for be in bodies:
                if be["index"] in used_bodies:
                    continue
                info = vab_info(hd, be["data"])
                if info and info["body_matches"] and be["size"] == declared:
                    matched = (be, info)
                    break
            if matched is None:
                # fall back to any body whose sample_bytes equals its size
                for be in bodies:
                    if be["index"] in used_bodies:
                        continue
                    info = vab_info(hd, be["data"])
                    if info and info["body_matches"]:
                        matched = (be, info)
                        break
            if matched is None:
                unmatched_headers.append({"member": mi, "entry": he["index"],
                                          "kind": he["kind"], "size": he["size"]})
                continue
            be, info = matched
            used_bodies.add(be["index"])
            kind = be["kind"]
            rec = {
                "member": mi,
                "header_entry": he["index"], "header_kind": he["kind"],
                "header_offset": m["offset"] + he["offset"], "header_size": he["size"],
                "body_entry": be["index"], "body_kind": kind,
                "body_slot": (kind >> 8) & 0xFF, "body_vabid": kind & 0xFF,
                "body_offset": m["offset"] + be["offset"], "body_size": be["size"],
                "pBAV_offset": info["pBAV_offset"],
                "vab_header_len": info["vab_header_len"],
                "declared_body_size": info["declared_body_size"],
                "version": info["version"], "nprogs": info["nprogs"],
                "nsamples": info["nsamples"], "sample_bytes": info["sample_bytes"],
                "commands": info["commands"][0],
                "header_sha1": sha1(hd), "body_sha1": sha1(be["data"]),
            }
            vabs.append(rec)
            if extract:
                base = extract / f"d{mi:03d}_vab{len([v for v in vabs if v['member'] == mi]) - 1}"
                base.with_suffix(".hdr").write_bytes(hd)
                base.with_suffix(".body").write_bytes(be["data"])
        for be in bodies:
            if be["index"] not in used_bodies:
                unmatched_bodies.append({"member": mi, "entry": be["index"],
                                         "kind": be["kind"], "size": be["size"]})

    manifest = {
        "dat_sha1": sha1(dat),
        "members": len(members),
        "class2_entries": total_class2,
        "vab_count": len(vabs),
        "vab_members": sorted({v["member"] for v in vabs}),
        "vabs": vabs,
        "sep_members": sep_members,
        "raw_members": raw_members,
        "unmatched_headers": unmatched_headers,
        "unmatched_bodies": unmatched_bodies,
    }
    Path(args.manifest).parent.mkdir(parents=True, exist_ok=True)
    Path(args.manifest).write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"VABs: {len(vabs)} in {len(manifest['vab_members'])} members; "
          f"class2 entries: {total_class2}; unmatched headers: {len(unmatched_headers)}, "
          f"unmatched bodies: {len(unmatched_bodies)}; SEP raw members: {len(sep_members)}; "
          f"manifest -> {args.manifest}")
    for v in vabs[:12]:
        print(f"  DAT[{v['member']:3d}] hdr{v['header_entry']:2d}/kind{v['header_kind']:x} "
              f"body[{v['body_entry']:2d}] kind=0x{v['body_kind']:04x} "
              f"slot={v['body_slot']} vabid={v['body_vabid']} v{v['version']} "
              f"progs={v['nprogs']} samples={v['nsamples']} "
              f"cmds={v['commands']} body={v['body_size']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
