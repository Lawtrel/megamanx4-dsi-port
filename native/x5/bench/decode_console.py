#!/usr/bin/env python3
"""Decodifica o console de texto (fonte 8x8 1bpp do libnds) da tela inferior
em screenshots 272x448 do melonDS, sem dependencias externas.

Uso: python3 native/x5/bench/decode_console.py SHOT.png [...]
Precisa de build/native/x5-val/font.bin (extraido de libnds9.a,
simbolo default_font_bin, 256 glifos x 8 bytes). Gera o arquivo com:
  ar x libnds9.a default_font.bin.o
  objcopy -O binary --only-section=.rodata.default_font_bin ...
"""
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
FONT_CANDIDATES = [
    ROOT / "build/native/x5-val/font.bin",
    HERE / "font.bin",
]


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    idat = b""
    w = h = ct = bd = 0
    while pos < len(data):
        ln, typ = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _, _, _ = struct.unpack(">IIBBBBB", chunk)
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
    raw = zlib.decompress(idat)
    bpp = {2: 3, 6: 4, 0: 1, 4: 2}[ct]
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, bpp, out


def load_font():
    for p in FONT_CANDIDATES:
        if p.exists():
            f = p.read_bytes()
            if len(f) >= 2048:
                return f[:2048]
    raise SystemExit("font.bin nao encontrado (ver comentario no topo)")


def glyph_at(w, bpp, pix, x0, y0, row, col):
    bits = 0
    for y in range(8):
        v = 0
        for x in range(8):
            px = x0 + col * 8 + x
            py = y0 + row * 8 + y
            i = (py * w + px) * bpp
            if pix[i] > 100:
                v |= 1 << x   # fonte libnds: bit0 = pixel mais a esquerda
        bits = (bits << 8) | v
    return bits


def decode(path, x0=8, y0=248, cols=32, rows=24):
    w, h, bpp, pix = read_png(path)
    font = load_font()
    table = {}
    for c in range(256):
        g = int.from_bytes(font[c * 8:(c + 1) * 8], "big")
        if g not in table:
            table[g] = c
    lines = []
    unknown = 0
    for r in range(rows):
        chars = []
        for c in range(cols):
            g = glyph_at(w, bpp, pix, x0, y0, r, c)
            if g == 0:
                chars.append(" ")
            elif g in table:
                ch = table[g]
                chars.append(chr(ch) if 32 <= ch < 127 else "?")
            else:
                chars.append("#")
                unknown += 1
        lines.append("".join(chars).rstrip())
    return lines, unknown


def main():
    paths = [p for p in sys.argv[1:] if not p.startswith("--")]
    for p in paths:
        lines, unknown = decode(p)
        print("=== " + Path(p).name + (f" (unknown={unknown})" if unknown else ""))
        for ln in lines:
            if ln.strip():
                print(ln)


if __name__ == "__main__":
    main()
