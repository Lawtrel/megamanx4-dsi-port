"""Byte-for-byte verification of converted X5 data images against PS1 originals.

Outputs build/native/x5-data/verify.txt and coverage.txt.
Allowed differences:
  * relocated .word entries listed in manifest pointer_offsets (4 bytes each)
  * zero-filled gaps (code/jump-table regions omitted from split data .s files)
Every other difference is reported as a failure.
"""
from pathlib import Path
from collections import defaultdict
import json
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/native/x5-data"
SDK = ROOT / "ambiente/sdk/devkitARM/bin"
OBJCOPY = SDK / "arm-none-eabi-objcopy"
PRIVATE = ROOT / "private/x5-disc"

sys.path.insert(0, str(ROOT / "native/x5"))
import x5_symbols as X

SLUS = (PRIVATE / "SLUS_013.34").read_bytes()
SLUS_CODE_OFFSET = 0x800
SLUS_MAX_OFF = len(SLUS) - SLUS_CODE_OFFSET
BIN = (PRIVATE / "ROCK_X5.BIN").read_bytes()
IDX = json.load(open(PRIVATE / "archive-index.json"))
MEMBERS = IDX["overlay_archive"]["members"]


def ranges(xs):
    out = []
    for x in xs:
        if out and x == out[-1][1]:
            out[-1][1] = x + 1
        else:
            out.append([x, x + 1])
    return out


def member_image(i):
    m = MEMBERS[i]
    return BIN[m["offset"]:m["offset"] + m["size"]]


def original_images():
    """Return {key: (bytes, note)} for all modules, using manifests for size."""
    mans = json.load(open(OUT / "manifests.json"))
    imgs = {}
    for key, m in mans.items():
        if key == "main":
            imgs[key] = SLUS[SLUS_CODE_OFFSET:SLUS_CODE_OFFSET + SLUS_MAX_OFF] + bytes(m["image_size"] - SLUS_MAX_OFF)
            continue
        if m["image_size"] == 0:
            imgs[key] = b""
            continue
        ovl = m["ovl"]
        partner = m.get("merged_partner")
        if partner is not None:
            a = member_image(ovl)
            b = member_image(partner)
            assert len(a) == 0x540, (key, len(a))
            img = a + b[0x540:]
            assert len(img) == m["image_size"], (key, len(img), m["image_size"])
            imgs[key] = img
        else:
            img = member_image(ovl)
            assert len(img) == m["image_size"], (key, len(img), m["image_size"])
            imgs[key] = img
    return imgs


def main():
    mans = json.load(open(OUT / "manifests.json"))
    origs = original_images()
    verify_lines = []
    cover_lines = []
    totals = defaultdict(int)
    failures_total = 0
    modules_bad = []
    agg_actions = defaultdict(int)

    for key in ["main"] + ["ovl%02d" % i for i in range(X.OVL_COUNT)]:
        m = mans[key]
        image_size = m["image_size"]
        obj = OUT / ("x5data_%s.o" % key)
        if image_size == 0:
            present = obj.exists()
            status = "OK" if not present else "FAIL"
            if status != "OK":
                modules_bad.append(key)
            totals["modules"] += 1
            totals["ok" if status == "OK" else "fail"] += 1
            verify_lines.append("%-7s %s image=0x000000 C-only data_object=%s" % (key, status, "PRESENT" if present else "absent"))
            cover_lines.append("%-7s size=0x000000 C-only data_object=%s" % (key, "PRESENT" if present else "absent"))
            continue
        binp = Path("/tmp") / ("x5verify_%s.bin" % key)
        subprocess.run([str(OBJCOPY), "-O", "binary", str(obj), str(binp)], check=True)
        gen = binp.read_bytes()
        binp.unlink()
        orig = origs[key]
        cover = bytearray(image_size)
        segs = m["segments"]
        for s in segs:
            o, sz = s["offset"], s["size"]
            for i in range(o, o + sz):
                cover[i] = 1
        ptrs = set(m.get("pointer_offsets", []))
        ptr_bytes = bytearray(image_size)
        for o in ptrs:
            for i in range(o, o + 4):
                if i < image_size:
                    ptr_bytes[i] = 1
        # 1. length and zero-filled gaps
        len_ok = len(gen) == image_size
        gap_nonzero_gen = 0
        gap_nonzero_orig = 0
        gap_bytes = 0
        gap_ptrs = 0
        for i in range(image_size):
            if not cover[i]:
                gap_bytes += 1
                if gen[i] != 0:
                    gap_nonzero_gen += 1
                if orig[i] != 0:
                    gap_nonzero_orig += 1
        # count aligned pointer-like words in gaps (jump table / code addresses)
        for i in range(0, image_size - 3, 4):
            if not any(cover[i:i+4]):
                v = int.from_bytes(orig[i:i+4], "little")
                if ((0x80010000 <= v < 0x800EE970) or
                        (0x800EE970 <= v < 0x80105000)):
                    gap_ptrs += 1
        # 2. compare covered segments
        mismatches = []
        ptr_diff = 0
        ptr_same = 0
        compared = 0
        bss_zero_checked = 0
        for i in range(image_size):
            if not cover[i]:
                continue
            if ptr_bytes[i]:
                continue
            if key == "main" and i >= SLUS_MAX_OFF:
                # BSS area beyond executable file: generated must be zero
                bss_zero_checked += 1
                if gen[i] != 0:
                    mismatches.append((i, orig[i], gen[i]))
                continue
            compared += 1
            if gen[i] != orig[i]:
                mismatches.append((i, orig[i], gen[i]))
        for o in sorted(ptrs):
            if o + 4 <= image_size:
                if gen[o:o+4] != orig[o:o+4]:
                    ptr_diff += 1
                else:
                    ptr_same += 1
        covered_bytes = sum(s["size"] for s in segs)
        # segment kinds
        seg_kinds = defaultdict(int)
        for s in segs:
            seg_kinds[s["kind"]] += s["size"]
        for k, v in m.get("actions", {}).items():
            agg_actions[k] += v

        status = "OK" if (len_ok and gap_nonzero_gen == 0 and not mismatches) else "FAIL"
        if status != "OK":
            modules_bad.append(key)
        failures_total += len(mismatches) + (0 if len_ok else 1) + gap_nonzero_gen
        totals["modules"] += 1
        totals["ok" if status == "OK" else "fail"] += 1
        totals["image_bytes"] += image_size
        totals["covered_bytes"] += covered_bytes
        totals["gap_bytes"] += gap_bytes
        totals["gap_nonzero_orig_bytes"] += gap_nonzero_orig
        totals["gap_nonzero_gen_bytes"] += gap_nonzero_gen
        totals["pointer_words"] += len(ptrs)
        totals["pointer_changed"] += ptr_diff
        totals["pointer_same"] += ptr_same
        totals["compared_bytes"] += compared
        totals["bss_zero_checked"] += bss_zero_checked
        totals["mismatch_bytes"] += len(mismatches)

        verify_lines.append("%-7s %s image=0x%06X segs=%4d covered=0x%06X (%.1f%%) "
                            "ptr_words=%4d (changed=%d same=%d) gaps=0x%06X "
                            "gap_orig_nz=%d gap_gen_nz=%d gap_ptr_words=%d "
                            "compared=0x%06X mismatches=%d" % (
            key, status, image_size, len(segs), covered_bytes,
            100.0 * covered_bytes / image_size if image_size else 0.0,
            len(ptrs), ptr_diff, ptr_same, gap_bytes, gap_nonzero_orig,
            gap_nonzero_gen, gap_ptrs, compared, len(mismatches)))
        if not len_ok:
            verify_lines.append("  LENGTH ERROR gen=%d expected=%d" % (len(gen), image_size))
        for i, a, b in mismatches[:20]:
            verify_lines.append("  MISMATCH off=0x%06X orig=0x%02X gen=0x%02X" % (i, a, b))
        if len(mismatches) > 20:
            verify_lines.append("  ... %d more mismatches" % (len(mismatches) - 20))
        if gap_nonzero_gen:
            bad_offs = [i for i in range(image_size) if not cover[i] and gen[i] != 0]
            verify_lines.append("  GAP NOT ZERO: %d bytes, first %s" % (
                len(bad_offs), [hex(x) for x in bad_offs[:10]]))
        cover_lines.append("%-7s size=0x%06X segs=%4d kinds=%s covered=0x%06X (%.2f%%) "
                           "gap=0x%06X (%.2f%%) gap_orig_nz=%d ptr_words=%d ptr_bytes=%d" % (
            key, image_size, len(segs),
            ",".join("%s:%d" % (k, seg_kinds[k]) for k in sorted(seg_kinds)),
            covered_bytes, 100.0 * covered_bytes / image_size,
            gap_bytes, 100.0 * gap_bytes / image_size, gap_nonzero_orig,
            len(ptrs), sum(1 for x in ptr_bytes if x)))

    verify_lines.insert(0, "X5 data byte-for-byte verification: %d modules, %d OK, %d FAIL, "
                           "unexpected mismatch bytes=%d" % (
        totals["modules"], totals["ok"], totals["fail"], totals["mismatch_bytes"]))
    verify_lines.insert(1, "Allowed: relocated pointer words=%d (changed=%d, same=%d); "
                           "zero-filled gap bytes=%d (orig nonzero=%d, pointer-like gap words=%d); "
                           "main BSS zero-checked bytes=%d" % (
        totals["pointer_words"], totals["pointer_changed"], totals["pointer_same"],
        totals["gap_bytes"], totals["gap_nonzero_orig_bytes"],
        sum(1 for _ in []), totals["bss_zero_checked"]))
    # fix summary line gap ptr count from recomputation
    gap_ptr_total = 0
    for line in verify_lines[2:]:
        if "gap_ptr_words=" in line:
            try:
                gap_ptr_total += int(line.split("gap_ptr_words=")[1].split()[0])
            except Exception:
                pass
    verify_lines[1] = ("Allowed: relocated pointer words=%d (changed=%d, same=%d); "
                       "zero-filled gap bytes=%d (orig nonzero=%d, pointer-like gap words=%d); "
                       "main BSS zero-checked bytes=%d" % (
        totals["pointer_words"], totals["pointer_changed"], totals["pointer_same"],
        totals["gap_bytes"], totals["gap_nonzero_orig_bytes"],
        gap_ptr_total, totals["bss_zero_checked"]))
    (OUT / "verify.txt").write_text("\n".join(verify_lines) + "\n")
    (OUT / "coverage.txt").write_text("\n".join(cover_lines) + "\n")

    print(verify_lines[0])
    print(verify_lines[1])
    print("totals: covered=0x%X/0x%X (%.1f%%) pointer_words=%d changed=%d same=%d "
          "gap=0x%X gap_orig_nz=%d gap_ptr_words=%d compared=0x%X bss_zero=0x%X" % (
        totals["covered_bytes"], totals["image_bytes"],
        100.0 * totals["covered_bytes"] / totals["image_bytes"],
        totals["pointer_words"], totals["pointer_changed"], totals["pointer_same"],
        totals["gap_bytes"], totals["gap_nonzero_orig_bytes"], gap_ptr_total,
        totals["compared_bytes"], totals["bss_zero_checked"]))
    print("actions:", dict(sorted(agg_actions.items(), key=lambda kv: -kv[1])))
    if modules_bad:
        print("BAD MODULES:", modules_bad)
        raise SystemExit(1)


if __name__ == "__main__":
    main()
