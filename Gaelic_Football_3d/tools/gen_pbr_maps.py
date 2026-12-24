#!/usr/bin/env python3
"""Generate the deterministic turf normal texture for GAA 3D (kit maps come from paint_kit_sheets.py)."""
import math
import os
import struct
import sys
import zlib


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
    build_turf_normal(gf_tex)
    print("Generated turf normal map in", gf_tex)


if __name__ == "__main__":
    main()
