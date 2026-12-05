#!/usr/bin/env python3
"""Generate deterministic PBR normal, roughness/AO, and turf normal textures for GAA 3D."""
import math
import os
import struct
import sys
import zlib


def decode_png(path):
    with open(path, "rb") as f:
        assert f.read(8) == b"\x89PNG\r\n\x1a\n", f"Not PNG: {path}"
        idat = bytearray()
        w = h = col = 0
        while True:
            hdr = f.read(8)
            if len(hdr) < 8:
                break
            ln, ct = struct.unpack(">I4s", hdr)
            dat = f.read(ln)
            f.read(4)
            if ct == b"IHDR":
                w, h, bd, col, _, _, inter = struct.unpack(">IIBBBBB", dat)
                assert bd == 8 and inter == 0 and col in (2, 6), (w, h, bd, col, inter)
            elif ct == b"IDAT":
                idat += dat
            elif ct == b"IEND":
                break
    bpp = 4 if col == 6 else 3
    raw = zlib.decompress(bytes(idat))
    stride = w * bpp
    out = bytearray(w * h * 3)
    prev = bytearray(stride)
    pos = 0
    for y in range(h):
        ftype = raw[pos]
        pos += 1
        row = bytearray(raw[pos:pos + stride])
        pos += stride
        if ftype == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        prev = row
        dst = y * w * 3
        if bpp == 3:
            out[dst:dst + w * 3] = row
        else:
            for x in range(w):
                out[dst + x * 3:dst + x * 3 + 3] = row[x * 4:x * 4 + 3]
    return w, h, out


def write_png_rgb(path, w, h, rgb_bytes):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    rows = bytearray()
    row_len = w * 3
    for y in range(h):
        rows.append(0)
        rows.extend(rgb_bytes[y * row_len:(y + 1) * row_len])
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows), 6)))
        f.write(chunk(b"IEND", b""))


def build_kit_pbr(kit_path, out_dir):
    sw, sh, src = decode_png(kit_path)
    w, h = sw // 2, sh // 2  # 1024 x 512 for crisp detail + small footprint
    lum = [0.0] * (w * h)
    is_boot = [False] * (w * h)
    is_trim = [False] * (w * h)
    for y in range(h):
        sy = y * 2
        row_off = sy * sw * 3
        for x in range(w):
            i = row_off + (x * 2) * 3
            r, g, b = src[i] / 255.0, src[i + 1] / 255.0, src[i + 2] / 255.0
            idx = y * w + x
            lum[idx] = 0.299 * r + 0.587 * g + 0.114 * b
            is_boot[idx] = (r < 0.22 and g < 0.22 and b < 0.24)
            is_trim[idx] = (r > 0.68 and g > 0.52 and b < 0.45)

    norm_rgb = bytearray(w * h * 3)
    rough_rgb = bytearray(w * h * 3)
    for y in range(h):
        ym = max(0, y - 1)
        yp = min(h - 1, y + 1)
        for x in range(w):
            xm = max(0, x - 1)
            xp = min(w - 1, x + 1)
            idx = y * w + x
            l00 = lum[ym * w + xm]
            l10 = lum[ym * w + x]
            l20 = lum[ym * w + xp]
            l01 = lum[y * w + xm]
            l21 = lum[y * w + xp]
            l02 = lum[yp * w + xm]
            l12 = lum[yp * w + x]
            l22 = lum[yp * w + xp]
            gx = (l20 + 2.0 * l21 + l22) - (l00 + 2.0 * l01 + l02)
            gy = (l02 + 2.0 * l12 + l22) - (l00 + 2.0 * l10 + l20)
            weave_x = 0.08 * math.sin(x * 1.65 + y * 0.35)
            weave_y = 0.08 * math.cos(y * 1.65 - x * 0.35)
            nx = -gx * 2.4 + weave_x
            ny = -gy * 2.4 + weave_y
            nz = 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            o = idx * 3
            norm_rgb[o] = int(max(0, min(255, (nx * inv * 0.5 + 0.5) * 255.0)))
            norm_rgb[o + 1] = int(max(0, min(255, (ny * inv * 0.5 + 0.5) * 255.0)))
            norm_rgb[o + 2] = int(max(0, min(255, (nz * inv * 0.5 + 0.5) * 255.0)))

            edge = min(1.0, math.hypot(gx, gy) * 1.8)
            if is_boot[idx]:
                rough = 0.38 + 0.06 * math.sin(x * 0.8 + y * 0.8)
            elif is_trim[idx]:
                rough = 0.46
            else:
                rough = 0.78 - 0.06 * lum[idx] + 0.04 * math.sin(x * 1.2) * math.cos(y * 1.2)
            ao = max(0.45, min(1.0, 0.76 + 0.24 * lum[idx] - 0.28 * edge))
            cavity = max(0.0, min(1.0, 1.0 - edge))
            rough_rgb[o] = int(max(0, min(255, rough * 255.0)))
            rough_rgb[o + 1] = int(max(0, min(255, ao * 255.0)))
            rough_rgb[o + 2] = int(max(0, min(255, cavity * 255.0)))

    write_png_rgb(os.path.join(out_dir, "kit_normal.png"), w, h, norm_rgb)
    write_png_rgb(os.path.join(out_dir, "kit_rough_ao.png"), w, h, rough_rgb)


def build_turf_normal(out_dir, size=512):
    rgb = bytearray(size * size * 3)
    for y in range(size):
        u_y = y / float(size)
        for x in range(size):
            u_x = x / float(size)
            # Multi-frequency tileable blade & mower-nap normals
            a1 = 2.0 * math.pi * (u_x * 29.0 + 0.15 * math.sin(2.0 * math.pi * u_y * 7.0))
            a2 = 2.0 * math.pi * (u_y * 31.0 + 0.15 * math.cos(2.0 * math.pi * u_x * 9.0))
            a3 = 2.0 * math.pi * (u_x * 67.0 - u_y * 53.0)
            nx = 0.22 * math.sin(a1) + 0.10 * math.cos(a3)
            ny = 0.22 * math.cos(a2) + 0.10 * math.sin(a3)
            nz = 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            o = (y * size + x) * 3
            rgb[o] = int(max(0, min(255, (nx * inv * 0.5 + 0.5) * 255.0)))
            rgb[o + 1] = int(max(0, min(255, (ny * inv * 0.5 + 0.5) * 255.0)))
            rgb[o + 2] = int(max(0, min(255, (nz * inv * 0.5 + 0.5) * 255.0)))
    write_png_rgb(os.path.join(out_dir, "turf_normal.png"), size, size, rgb)


def main():
    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    gf_tex = os.path.join(repo, "Gaelic_Football_3d", "assets", "textures")
    build_kit_pbr(os.path.join(gf_tex, "kit_home.png"), gf_tex)
    build_turf_normal(gf_tex)
    print("Generated PBR normal & rough/AO maps in", gf_tex)


if __name__ == "__main__":
    main()
