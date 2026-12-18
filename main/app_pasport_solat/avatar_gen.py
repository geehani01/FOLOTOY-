#!/usr/bin/env python3
"""Generate avatar_img.c (96x96 RGB565A8 LVGL image) for Pasport Solat.

Usage: python3 avatar_gen.py <avatar.png or missing path> <output.c>

If the PNG exists it is decoded (standard library only), scaled to 96x96 with
nearest-neighbour sampling, and alpha is snapped to fully on/off so pixel art
stays crisp. If it does not exist, a built-in 32x32 placeholder is used.
Run automatically by main/CMakeLists.txt at build time.
"""
import os
import struct
import sys
import zlib

OUT = 96


# ---- minimal PNG decoder ---------------------------------------------------

def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def decode_png(path):
    """Return (width, height, rows of (r, g, b, a) tuples)."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")
    pos, idat, palette, trns = 8, b"", None, None
    width = height = depth = ctype = interlace = None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = [tuple(body[i:i + 3]) for i in range(0, len(body), 3)]
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if interlace:
        raise ValueError("interlaced PNG is not supported; re-save without interlace")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if channels is None or depth not in (1, 2, 4, 8) or (depth < 8 and ctype != 3 and ctype != 0):
        raise ValueError(f"unsupported PNG colour type {ctype} / depth {depth}")
    raw = zlib.decompress(idat)
    bits_pp = channels * depth
    stride = (width * bits_pp + 7) // 8
    bpp = max(1, bits_pp // 8)
    prev = bytearray(stride)
    rows, i = [], 0
    for _ in range(height):
        ftype = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if ftype == 1:
                line[x] = (line[x] + a) & 0xFF
            elif ftype == 2:
                line[x] = (line[x] + b) & 0xFF
            elif ftype == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                line[x] = (line[x] + _paeth(a, b, c)) & 0xFF
        prev = line
        px = []
        for x in range(width):
            if depth < 8:
                bit = x * depth
                v = (line[bit // 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1)
                if ctype == 3:
                    r, g, bl = palette[v]
                    al = trns[v] if trns and v < len(trns) else 255
                else:
                    r = g = bl = v * 255 // ((1 << depth) - 1)
                    al = 255
            else:
                o = x * channels
                if ctype == 0:
                    r = g = bl = line[o]; al = 255
                elif ctype == 4:
                    r = g = bl = line[o]; al = line[o + 1]
                elif ctype == 2:
                    r, g, bl = line[o:o + 3]; al = 255
                elif ctype == 6:
                    r, g, bl, al = line[o:o + 4]
                else:
                    v = line[o]
                    r, g, bl = palette[v]
                    al = trns[v] if trns and v < len(trns) else 255
            px.append((r, g, bl, al))
        rows.append(px)
    return width, height, rows


# ---- placeholder -----------------------------------------------------------

def placeholder():
    """32x32 pixel-art head-and-shoulders in the app palette."""
    T = (0, 0, 0, 0)
    K = (0x0D, 0x0D, 0x1F, 255)   # outline
    H = (0x3B, 0x2A, 0x1A, 255)   # hair
    S = (0xF2, 0xC4, 0x9B, 255)   # skin
    E = (0x1B, 0x1B, 0x3A, 255)   # eyes
    G = (0x5E, 0xE6, 0xA0, 255)   # shirt (accent green)
    O = (0xF2, 0xA9, 0x3B, 255)   # badge (accent orange)
    M = (0xC0, 0x50, 0x4D, 255)   # mouth
    img = [[T] * 32 for _ in range(32)]

    def rect(x0, y0, x1, y1, col):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                img[y][x] = col

    rect(4, 23, 27, 31, K)        # shoulders outline
    rect(5, 24, 26, 31, G)
    rect(13, 23, 18, 25, S)       # neck
    rect(20, 26, 23, 29, O)       # badge
    rect(8, 3, 23, 22, K)         # head outline
    rect(9, 4, 22, 21, S)
    rect(8, 2, 23, 8, K)          # hair outline
    rect(9, 3, 22, 8, H)
    rect(9, 9, 10, 12, H)         # sideburns
    rect(21, 9, 22, 12, H)
    rect(12, 12, 13, 14, E)       # eyes
    rect(18, 12, 19, 14, E)
    rect(14, 18, 17, 18, M)       # mouth
    rect(7, 12, 8, 15, S)         # ears
    rect(23, 12, 24, 15, S)
    return 32, 32, img


# ---- output ----------------------------------------------------------------

def main() -> None:
    src, dst = sys.argv[1], sys.argv[2]
    origin = "placeholder (assets/avatar.png not found)"
    if os.path.isfile(src):
        try:
            w, h, rows = decode_png(src)
            origin = f"assets/avatar.png ({w}x{h})"
        except Exception as exc:  # fall back rather than break the firmware build
            print(f"avatar_gen: cannot use {src}: {exc}; using placeholder", file=sys.stderr)
            w, h, rows = placeholder()
            origin = f"placeholder (avatar.png unreadable: {exc})"
    else:
        w, h, rows = placeholder()

    rgb, alpha = bytearray(), bytearray()
    for y in range(OUT):
        sy = y * h // OUT
        for x in range(OUT):
            r, g, b, a = rows[sy][x * w // OUT]
            v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            rgb += struct.pack("<H", v)
            alpha.append(255 if a >= 128 else 0)
    blob = rgb + alpha

    out = [
        f"// GENERATED by avatar_gen.py from {origin} -- do not edit.",
        '#include "lvgl.h"',
        "",
        "static const uint8_t avatar_map[] = {",
    ]
    for i in range(0, len(blob), 24):
        out.append("    " + ", ".join(f"0x{c:02x}" for c in blob[i:i + 24]) + ",")
    out += [
        "};",
        "",
        "const lv_image_dsc_t avatar_img = {",
        "    .header.magic = LV_IMAGE_HEADER_MAGIC,",
        "    .header.cf = LV_COLOR_FORMAT_RGB565A8,",
        f"    .header.w = {OUT},",
        f"    .header.h = {OUT},",
        f"    .header.stride = {OUT * 2},",
        "    .data_size = sizeof(avatar_map),",
        "    .data = avatar_map,",
        "};",
        "",
    ]
    tmp = dst + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    os.replace(tmp, dst)


if __name__ == "__main__":
    main()
