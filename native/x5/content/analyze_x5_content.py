#!/usr/bin/env python3
"""Audit Mega Man X5 standalone content coverage for the DSi port.

Reads only (never modifies) private/x5-disc, referencias/mmx5-decomp,
the read-only original dump and the generated build/native outputs.
Prints a concise report and optionally writes JSON (--json).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PRIV = ROOT / "private/x5-disc"
REF = ROOT / "referencias/mmx5-decomp"
LINK = ROOT / "build/native/x5-link-dsi"
RUNTIME = ROOT / "build/native/x5-runtime"
AUDIO = ROOT / "build/native/x5-audio"
MOVIES = ROOT / "build/native/x5-movies"
DEFAULT_DUMP = Path("/mnt/c/Users/Administrator/Documents/Dump/Mega Man X5.bin")
WIN_NDS = Path("/mnt/c/Users/Administrator/mmx5_dsi.nds")
EXE_SHA1 = "476e55ff4ac698a1ee0654c0f08804a5837bd2f3"

CD_LBA_DAT, CD_LBA_BIN = 26, 23693
CD_LBA_CAPLOGO, CD_LBA_X5OP, CD_LBA_BGM = 24369, 25305, 35289
CD_SIZE_DAT, CD_SIZE_BIN = 47935488, 1384448
CD_SIZE_CAPLOGO, CD_SIZE_X5OP, CD_SIZE_BGM = 1916928, 20447232, 397983744
STR_FILES = {
    "STR/CAPLOGO.STR": (CD_LBA_CAPLOGO, 936, 1916928, "7bc35ac7a4be10c192eab1263a1ee09bc53b5adb"),
    "STR/X5OP.STR": (CD_LBA_X5OP, 9984, 20447232, "7979db9c1254383c8589e02b85685c79f864d002"),
}
BGM_SHA1 = "6e498487697abf93a5356f72d652a4be6a2aa5d2"

DAT_TABLES = {
    "D_8006FC54 stage_b VAB packs (mode4)": (0x8006FC54, 8, "dat"),
    "g_ovl_idx_stage_b": (0x8006FC5C, 8, "bin"),
    "D_8006FC64 stage entry files": (0x8006FC64, 48, "dat"),
    "D_8006FC94 char override": (0x8006FC94, 2, "dat"),
    "D_8006FC98 stage9 file": (0x8006FC98, 3, "dat"),
    "D_8006FC9C stage9 sub": (0x8006FC9C, 3, "dat"),
    "D_8006FCA0 stage9 alt": (0x8006FCA0, 3, "dat"),
    "D_8006FCA4 stage10 file": (0x8006FCA4, 3, "dat"),
    "D_8006FCA8 stage10 sub": (0x8006FCA8, 3, "dat"),
    "D_8006FCAC stage10 alt": (0x8006FCAC, 3, "dat"),
    "D_8006FCB0 stageD files": (0x8006FCB0, 9, "dat"),
    "D_8006FCBC stageB files": (0x8006FCBC, 19, "dat"),
    "D_8006FCD0 stage sub-file A": (0x8006FCD0, 46, "dat"),
    "D_8006FD00 stage sub-file B": (0x8006FD00, 46, "dat"),
    "D_8006FD30 stageD subfile": (0x8006FD30, 9, "dat"),
    "D_8006FD3C stageB subfile": (0x8006FD3C, 19, "dat"),
    "g_ovl_idx_stage_sub": (0x8006FD50, 48, "bin"),
    "g_ovl_idx_stage_c": (0x8006FD80, 20, "bin"),
    "D_800703C8 stage entry SEPs": (0x800703C8, 2, "dat"),
    "D_80070ED0 title/menu DAT files": (0x80070ED0, 4, "dat"),
    "D_8007D758 stageC DAT VAB packs": (0x8007D758, 9, "dat"),
}


def sha1_file(p: Path) -> str:
    h = hashlib.sha1()
    with p.open("rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def sha1(b: bytes) -> str:
    return hashlib.sha1(b).hexdigest()


def exe_off(va: int) -> int:
    return va - 0x80010000 + 0x800


def parse_sym_file(path: Path):
    out = {}
    for line in path.read_text().splitlines():
        p = line.split()
        if len(p) >= 2:
            try:
                out[p[0]] = int(p[1], 16)
            except ValueError:
                pass
    return out


def raw_sector_payload(disc: Path, lba: int, sectors: int, payload: int = 2048, off: int = 24) -> bytes:
    out = bytearray()
    with disc.open("rb") as f:
        f.seek(lba * 2352)
        buf = f.read(sectors * 2352)
    for i in range(sectors):
        out += buf[i * 2352 + off:i * 2352 + off + payload]
    return bytes(out)


def audit(args):
    rep = {}
    exe = (PRIV / "SLUS_013.34").read_bytes()
    rep["exe_sha1_ok"] = sha1(exe) == EXE_SHA1
    manifest = json.loads((PRIV / "manifest.json").read_text())
    archive = json.loads((PRIV / "archive-index.json").read_text())
    dat = (PRIV / "ROCK_X5.DAT").read_bytes()
    binf = (PRIV / "ROCK_X5.BIN").read_bytes()
    rep["dat_sha1_ok"] = sha1(dat) == archive["data_archive"]["sha1"]
    rep["bin_sha1_ok"] = sha1(binf) == archive["overlay_archive"]["sha1"]
    rep["dat_size"] = len(dat)
    rep["bin_size"] = len(binf)
    rep["dat_members"] = len(archive["data_archive"]["members"])
    rep["bin_members"] = len(archive["overlay_archive"]["members"])

    # Original dump cross-check (read-only).
    dump = Path(args.dump)
    dump_ok = {}
    if dump.is_file():
        ddat = raw_sector_payload(dump, CD_LBA_DAT, CD_SIZE_DAT // 2048)
        dbin = raw_sector_payload(dump, CD_LBA_BIN, CD_SIZE_BIN // 2048)
        dump_ok["ROCK_X5.DAT"] = sha1(ddat) == archive["data_archive"]["sha1"]
        dump_ok["ROCK_X5.BIN"] = sha1(dbin) == archive["overlay_archive"]["sha1"]
        for name, (lba, sectors, iso, want) in STR_FILES.items():
            raw = []
            with dump.open("rb") as f:
                f.seek(lba * 2352)
                buf = f.read(sectors * 2352)
            h = hashlib.sha1()
            for i in range(sectors):
                h.update(buf[i * 2352 + 16:(i + 1) * 2352])
            dump_ok[name] = h.hexdigest() == want
        h = hashlib.sha1()
        with dump.open("rb") as f:
            f.seek(CD_LBA_BGM * 2352)
            left = 194328
            while left:
                n = min(left, 512)
                buf = f.read(n * 2352)
                for i in range(n):
                    h.update(buf[i * 2352 + 16:(i + 1) * 2352])
                left -= n
        dump_ok["XA/BGM.XA"] = h.hexdigest() == BGM_SHA1
        # Extracted copies present in the decomp tree (read-only).
        ext = REF / "extracted/us"
        dump_ok["extracted/STR hashes"] = (
            sha1((ext / "STR/CAPLOGO.STR").read_bytes()) == STR_FILES["STR/CAPLOGO.STR"][3] and
            sha1((ext / "STR/X5OP.STR").read_bytes()) == STR_FILES["STR/X5OP.STR"][3])
        dump_ok["extracted/BGM.XA hash"] = sha1((ext / "XA/BGM.XA").read_bytes()) == BGM_SHA1
    rep["original_dump"] = {"present": dump.is_file(), "checks": dump_ok}

    # NitroFS contents (recursive, so staged content subdirs are counted).
    nitro_dir = RUNTIME / "nitro"
    all_files = sorted(p.relative_to(nitro_dir).as_posix()
                       for p in nitro_dir.rglob("*") if p.is_file()) if nitro_dir.is_dir() else []
    files = sorted(f for f in all_files if "/" not in f)
    expected_core = ["main.bin", "ROCK_X5.DAT", "ROCK_X5.BIN"] + [f"ovl{i:02d}.bin" for i in range(59)]
    rep["nitro_files"] = {"count": len(all_files), "top_level_count": len(files),
                          "present": files,
                          "content_files": [f for f in all_files if "/" in f],
                          "missing_expected": [n for n in expected_core if n not in files],
                          "extra_files": [f for f in files if f not in set(expected_core)]}
    rep["nitro_bytes"] = sum((nitro_dir / f).stat().st_size for f in all_files) if all_files else 0
    nds = RUNTIME / "x5.nds"
    rep["build_nds"] = {"path": str(nds), "size": nds.stat().st_size if nds.is_file() else 0,
                        "sha256": hashlib.sha256(nds.read_bytes()).hexdigest() if nds.is_file() else ""}
    if WIN_NDS.is_file():
        rep["windows_nds"] = {"path": str(WIN_NDS), "size": WIN_NDS.stat().st_size,
                              "sha256": hashlib.sha256(WIN_NDS.read_bytes()).hexdigest(),
                              "matches_build": (nds.is_file() and hashlib.sha256(nds.read_bytes()).hexdigest() == hashlib.sha256(WIN_NDS.read_bytes()).hexdigest())}

    # Layout and overlay coverage.
    layout = json.loads((LINK / "layout.json").read_text())
    mods = layout["modules"]
    ovl_issues = []
    total_blob_bytes = 0
    for k, m in mods.items():
        b = LINK / m.get("blob", f"blobs/{k}.bin")
        if not b.is_file() or b.stat().st_size != m["blob_size"]:
            ovl_issues.append(f"{k}: blob missing/size")
        else:
            total_blob_bytes += b.stat().st_size
        if m.get("data_verify") != "OK":
            ovl_issues.append(f"{k}: data_verify={m.get('data_verify')}")
        if m.get("overflow"):
            ovl_issues.append(f"{k}: overflow")
        if k == "main":
            continue
        n = nitro_dir / f"{k}.bin"
        if not n.is_file() or n.stat().st_size != m["blob_size"]:
            ovl_issues.append(f"{k}: nitro missing/size")
        if m["load_size"] > m["slot_size"]:
            ovl_issues.append(f"{k}: slot overflow")
    rep["overlays"] = {
        "count": 59, "modules_total": len(mods),
        "slot_a": sum(1 for k, m in mods.items() if k != "main" and m.get("slot") == "A"),
        "slot_b": sum(1 for k, m in mods.items() if k != "main" and m.get("slot") == "B"),
        "max_slot_a_load": max(m["load_size"] for k, m in mods.items() if k != "main" and m.get("slot") == "A"),
        "max_slot_b_load": max(m["load_size"] for k, m in mods.items() if k != "main" and m.get("slot") == "B"),
        "total_blob_bytes": total_blob_bytes,
        "cache_rounded_bytes": sum((mods[f"ovl{i:02d}"]["blob_size"] + 15) & ~15 for i in range(59)),
        "layout_ok": layout.get("layout_ok"), "verify_ok": layout.get("verify_ok"),
        "issues": ovl_issues,
        "b_dispatch_count": len(layout["constants"].get("b_dispatch", {})),
        "autostub_count": len(layout["constants"].get("autostubs", {})),
    }

    # Bind table status: which services are zero/-1-return stubs today.
    svc_src = (ROOT / "native/x5/runtime/x5_services.c").read_text()
    zero_names = set(re.findall(r"X5_ZERO\((\w+)\)", svc_src)) | {"x5svc_ret0"}
    # Functions written explicitly as `int32_t x5svc_X(...) { return 0/-1; }`
    # are stubs too (e.g. x5svc_open returns -1, not 0).
    for m in re.finditer(r"int32_t\s+x5svc_(\w+)\s*\([^)]*\)\s*\{\s*return\s+(?:0|-1)\s*;[^}]*\}", svc_src):
        zero_names.add(m.group(1))
    binds_txt = (RUNTIME / "gen/x5_binds.c").read_text()
    binds = re.findall(r"\{\s*0x([0-9A-Fa-f]+)u,\s*(.+?),\s*\"([^\"]+)\"\s*\}", binds_txt)
    svc_binds = [(name, tgt.strip()) for _, tgt, name in binds if not name.startswith("x5_b_dispatch_")]
    zero_bound = []
    real_bound = []
    for name, tgt in svc_binds:
        sym = tgt.split("&")[1].rstrip(")") if "&" in tgt else tgt
        base = sym[len("x5svc_"):] if sym.startswith("x5svc_") else sym
        if base in zero_names or sym == "x5svc_ret0":
            zero_bound.append(name)
        else:
            real_bound.append(name)
    rep["binds"] = {"total": len(binds), "b_dispatch": len(binds) - len(svc_binds),
                    "psyq": len(svc_binds), "zero_stubs": len(zero_bound),
                    "zero_names": sorted(zero_bound), "real_names": sorted(real_bound)}
    # Group zero stubs by domain for readability (exact prefixes / names).
    audio_zero = sorted(n for n in zero_bound if n.startswith(("Ss", "Spu", "_Ss", "_Spu", "_spu", "dmy_")))
    movie_zero = sorted(n for n in zero_bound if re.match(r"^(DecDCT|St[A-Z]|CdData)", n))
    save_exact = {"InitCARD", "StartCARD", "_bu_init", "InitMemcards", "_card_clear",
                  "_card_info", "_card_load", "TestEvent", "WaitEvent", "open", "close",
                  "read", "write", "format", "firstfile", "nextfile"}
    save_zero = sorted(n for n in zero_bound if n in save_exact)
    other_zero = sorted(set(zero_bound) - set(audio_zero) - set(movie_zero) - set(save_zero))
    rep["binds"]["zero_groups"] = {"audio_spu": audio_zero, "movie_stream": movie_zero,
                                   "save_card_io": save_zero, "other": other_zero}

    # Stage / audio / movie tables from the executable.
    def table_bytes(va, n):
        return list(exe[exe_off(va):exe_off(va) + n])

    tables = {}
    for name, (va, n, kind) in DAT_TABLES.items():
        vals = table_bytes(va, n)
        if kind == "dat":
            bad = [v for v in vals if v != 0 and v >= 172]
        else:
            bad = [v for v in vals if v >= 59]
        tables[name] = {"va": hex(va), "values": vals, "invalid": bad}
    rep["stage_tables"] = tables
    rep["stage_b_overlay_pairs"] = list(zip(
        table_bytes(0x8006FC54, 8), table_bytes(0x8006FC5C, 8)))

    xa = [struct.unpack_from("<IIII", exe, exe_off(0x800705DC + i * 16)) for i in range(31)]
    xa_bad = [i for i, (s, e, c, f) in enumerate(xa)
              if c > 7 or s >= e or e > 194328 or (s & 7) != c or f not in (0, 1)]
    rep["xa_tracks"] = {"count": 31, "bad": xa_bad,
                        "sectors_total": sum((e - s + 7) // 8 for s, e, c, f in xa),
                        "flag0_tracks": [i for i, v in enumerate(xa) if v[3] == 0],
                        "channels": [v[2] for v in xa]}
    stage_bgm = table_bytes(0x800707CC, 0xB8)
    stage_bgm_bad = [i for i, v in enumerate(stage_bgm)
                     if (i & 1) == 0 and v >= 31]
    rep["stage_bgm_tracks"] = {"entries": 23, "bad": stage_bgm_bad,
                               "used_tracks": sorted(set(stage_bgm[0::2]))}
    stage2 = table_bytes(0x80070884, 0x2E)
    rep["stage2_bgm_tracks"] = {"entries": 23,
                                "bad": [i for i, v in enumerate(stage2) if (i & 1) == 0 and v >= 31],
                                "used_tracks": sorted(set(stage2[0::2]))}
    sound_test = table_bytes(0x80071048, 31)
    rep["sound_test"] = {"tracks": sound_test, "bad": [i for i, v in enumerate(sound_test) if v >= 31]}
    movies = [struct.unpack_from("<IHHHH", exe, exe_off(0x80070C34 + i * 12)) for i in range(2)]
    rep["movies"] = [{"index": i, "file_id": m[0], "pad": m[0] >> 16, "frames": m[1],
                      "ring_words": m[2], "flag": m[3], "skip_mask": m[4]}
                     for i, m in enumerate(movies)]

    # DAT content inventory (lightweight: packs, VABs, SEPs, raw members).
    packs = raws = 0
    pBAV_members = []
    pQES_members = []
    for m in archive["data_archive"]["members"]:
        raw = dat[m["offset"]:m["offset"] + m["size"]]
        n, total = struct.unpack_from("<II", raw, 0) if len(raw) >= 8 else (0, 0)
        if 0 < n and 8 + 8 * n <= 2048 and total == len(raw):
            packs += 1
        else:
            raws += 1
        if b"pBAV" in raw:
            pBAV_members.append(m["index"])
        if b"pQES" in raw:
            pQES_members.append(m["index"])
    rep["dat_content"] = {"packs": packs, "raws": raws,
                          "members_with_pBAV": len(pBAV_members),
                          "members_with_pQES": pQES_members}
    cat = AUDIO / "sound_catalog.json"
    if cat.is_file():
        c = json.loads(cat.read_text())
        rep["sound_catalog"] = {"vab_count": c["vab_count"], "vab_members": len(c["vab_members"]),
                                "sep_members": c["sep_members"],
                                "unmatched_headers": len(c["unmatched_headers"]),
                                "unmatched_bodies": len(c["unmatched_bodies"]),
                                "vab_versions": sorted(set(v["version"] for v in c["vabs"])),
                                "vab_total_body_bytes": sum(v["body_size"] for v in c["vabs"])}
    else:
        rep["sound_catalog"] = {"present": False}

    # Generated full-content artifacts.
    music_dir = AUDIO / "music"
    pcm = [music_dir / f"{i:02x}.pcm" for i in range(31) if (music_dir / f"{i:02x}.pcm").is_file()]
    music_mismatch = []
    mman = music_dir / "music_manifest.json"
    if mman.is_file():
        mrecs = {t["index"]: t for t in json.loads(mman.read_text()).get("tracks", [])}
        for i in range(31):
            p = music_dir / f"{i:02x}.pcm"
            if not p.is_file():
                continue
            rec = mrecs.get(i)
            if not rec or rec.get("bytes") != p.stat().st_size:
                music_mismatch.append(f"{i:02x}")
    rep["prepared_music"] = {"dir": str(music_dir), "pcm_count": len(pcm),
                             "total_bytes": sum(p.stat().st_size for p in pcm),
                             "manifest_present": mman.is_file(),
                             "manifest_size_mismatches": music_mismatch}
    movie_dir = MOVIES
    xmv = sorted(p.name for p in movie_dir.glob("*.xmv")) if movie_dir.is_dir() else []
    mpcm = sorted(p.name for p in movie_dir.glob("*.pcm")) if movie_dir.is_dir() else []
    mf = movie_dir / "manifest.json"
    movie_info = {}
    if mf.is_file():
        mj = json.loads(mf.read_text())
        movie_info = {"manifest_present": True,
                      "frames": {m["video_file"]: m.get("frames") for m in mj.get("movies", [])},
                      "total_bytes": sum(f["bytes"] for f in mj.get("files", []))}
    rep["prepared_movies"] = {
        "dir": str(movie_dir),
        "xmv": xmv, "pcm": mpcm,
        "xmv_bytes": sum((movie_dir / n).stat().st_size for n in xmv),
        "pcm_bytes": sum((movie_dir / n).stat().st_size for n in mpcm),
        **movie_info,
    }
    # unresolved categories (dead data etc.)
    unres = (LINK / "unresolved.txt").read_text()
    cats = {}
    cur = None
    for line in unres.splitlines():
        s = line.strip()
        m = re.match(r"^\[([A-Za-z0-9_]+)\]\s+(\d+)$", s)
        if m:
            cur = m.group(1)
            cats[cur] = []
        elif cur and s and not s.startswith("X5 "):
            cats[cur].append(s.split()[0])
    rep["unresolved_categories"] = {k: {"count": len(v), "names": v[:40]} for k, v in cats.items()}

    # Currently x5.nds contains none of the original CD streams.
    rep["cd_streams_in_nitrofs"] = {n: (n in files) for n in
                                    ["CAPLOGO.STR", "X5OP.STR", "BGM.XA"]}
    return rep


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dump", default=str(DEFAULT_DUMP))
    ap.add_argument("--json", default=str(AUDIO / "content_audit.json"))
    args = ap.parse_args()
    rep = audit(args)
    out = Path(args.json)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(rep, indent=2) + "\n")

    print("=== X5 standalone content audit ===")
    print(f"EXE sha1 ok: {rep['exe_sha1_ok']}  DAT ok: {rep['dat_sha1_ok']}  BIN ok: {rep['bin_sha1_ok']}")
    print(f"DAT {rep['dat_size']} B / {rep['dat_members']} members; BIN {rep['bin_size']} B / {rep['bin_members']} members")
    print(f"original dump present={rep['original_dump']['present']} checks={rep['original_dump']['checks']}")
    nf = rep["nitro_files"]
    print(f"NitroFS: {nf['count']} files ({nf['top_level_count']} top-level, {len(nf['content_files'])} content), "
          f"{rep['nitro_bytes']} B; missing={nf['missing_expected']} extra={nf['extra_files']}")
    print(f"x5.nds build: {rep['build_nds']['size']} B sha256={rep['build_nds']['sha256'][:16]}...")
    if "windows_nds" in rep:
        w = rep["windows_nds"]
        print(f"Windows mmx5_dsi.nds: {w['size']} B sha256={w['sha256'][:16]}... matches_build={w['matches_build']}")
    ov = rep["overlays"]
    print(f"Overlays: 59 blobs (A={ov['slot_a']} B={ov['slot_b']}), max loads A={ov['max_slot_a_load']} B={ov['max_slot_b_load']}, "
          f"blobs={ov['total_blob_bytes']} B cache={ov['cache_rounded_bytes']} B issues={ov['issues']}, "
          f"b_dispatch={ov['b_dispatch_count']} autostubs={ov['autostub_count']}")
    b = rep["binds"]
    print(f"Binds: {b['total']} = {b['b_dispatch']} b_dispatch + {b['psyq']} PSY-Q; zero-return stubs={b['zero_stubs']}, real={len(b['real_names'])}")
    for k, v in b["zero_groups"].items():
        print(f"  zero[{k}] ({len(v)}): {', '.join(v) if len(v) <= 24 else ', '.join(v[:24]) + ', ...'}")
    print("Stage tables:")
    for name, t in rep["stage_tables"].items():
        print(f"  {name}: {t['values']} invalid={t['invalid']}")
    print(f"  stage B overlay/VAB pairs (bin,dat): {rep['stage_b_overlay_pairs']}")
    print(f"XA tracks: 31, bad={rep['xa_tracks']['bad']}, decoded sectors={rep['xa_tracks']['sectors_total']}, flag0={rep['xa_tracks']['flag0_tracks']}")
    print(f"stage BGM tracks used: {rep['stage_bgm_tracks']['used_tracks']} (bad {rep['stage_bgm_tracks']['bad']})")
    print(f"stage2 BGM tracks used: {rep['stage2_bgm_tracks']['used_tracks']} (bad {rep['stage2_bgm_tracks']['bad']})")
    print(f"sound test tracks: {rep['sound_test']['tracks']}")
    print(f"movies: {rep['movies']}")
    print(f"DAT content: {rep['dat_content']}")
    print(f"sound catalog: {rep['sound_catalog']}")
    print(f"prepared music: {rep['prepared_music']}")
    print(f"prepared movies: {rep['prepared_movies']}")
    print(f"CD streams present in NitroFS: {rep['cd_streams_in_nitrofs']}")
    uc = rep["unresolved_categories"]
    print("unresolved: " + ", ".join(f"{k}={v['count']}" for k, v in uc.items()))
    print(f"JSON -> {out}")


if __name__ == "__main__":
    main()
