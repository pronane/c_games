#!/usr/bin/env python3
"""Build a procedural 18-panel Gaelic football GLB and matching PBR texture maps.

Outputs:
  - Gaelic_Football_3d/assets/models/gaelic_ball.glb
  - Gaelic_Football_3d/assets/textures/ball_normal.png
  - Gaelic_Football_3d/assets/textures/ball_rough_ao.png
"""
from __future__ import annotations

import json
import math
import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GLB_OUT = os.path.join(ROOT, "assets", "models", "gaelic_ball.glb")
NORM_OUT = os.path.join(ROOT, "assets", "textures", "ball_normal.png")
ROUGH_OUT = os.path.join(ROOT, "assets", "textures", "ball_rough_ao.png")

BALL_R = 0.110
ATLAS_COLS = 3
ATLAS_ROWS = 6
PANEL_RES = 160  # 480x960 atlas -> crisp seams & dimples well within 4 MB texture budget


def write_png_rgb(path: str, w: int, h: int, rgb: bytes) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    stride = w * 3
    raw = bytearray((stride + 1) * h)
    for y in range(h):
        dst = y * (stride + 1)
        raw[dst] = 0
        src = y * stride
        raw[dst + 1:dst + 1 + stride] = rgb[src:src + stride]
    comp = zlib.compress(bytes(raw), 6)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", comp))
        f.write(chunk(b"IEND", b""))


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def v_cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def v_len(a):
    return math.sqrt(v_dot(a, a))


def v_norm(a):
    l = v_len(a)
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-12 else (0.0, 1.0, 0.0)


def spherify_cube(x: float, y: float, z: float):
    """Everitt cube-to-sphere mapping for low distortion across 18 panels."""
    x2, y2, z2 = x * x, y * y, z * z
    sx = x * math.sqrt(max(0.0, 1.0 - y2 * 0.5 - z2 * 0.5 + (y2 * z2) / 3.0))
    sy = y * math.sqrt(max(0.0, 1.0 - z2 * 0.5 - x2 * 0.5 + (z2 * x2) / 3.0))
    sz = z * math.sqrt(max(0.0, 1.0 - x2 * 0.5 - y2 * 0.5 + (x2 * y2) / 3.0))
    return v_norm((sx, sy, sz))


def build_mesh():
    # 6 cube faces: (normal, u_axis, v_axis, swap_strips)
    faces = [
        ((0, 1, 0), (1, 0, 0), (0, 0, 1), False),
        ((0, -1, 0), (1, 0, 0), (0, 0, -1), False),
        ((1, 0, 0), (0, 0, -1), (0, 1, 0), True),
        ((-1, 0, 0), (0, 0, 1), (0, 1, 0), True),
        ((0, 0, 1), (1, 0, 0), (0, 1, 0), False),
        ((0, 0, -1), (-1, 0, 0), (0, 1, 0), False),
    ]
    nu = 6   # vertices along short strip axis (5 quads -> 5*2)
    nv = 14  # vertices along long strip axis (13 quads -> 13*2); Wait: 7x15 gives 6x14 quads -> 18*6*14*2 = 3024 tris!
    # Wait: let's use exact 7 x 15 grid per panel -> 18 * 7 * 15 = 1890 verts, 18 * 6 * 14 * 2 = 3024 tris!
    nu, nv = 7, 15

    positions = []
    uvs = []
    indices = []

    panel_idx = 0
    for f_norm, u_ax, v_ax, swap in faces:
        for strip in range(3):
            col = panel_idx % ATLAS_COLS
            row = panel_idx // ATLAS_COLS
            u0_atlas = (col + 0.03) / ATLAS_COLS
            u1_atlas = (col + 0.97) / ATLAS_COLS
            v0_atlas = (row + 0.03) / ATLAS_ROWS
            v1_atlas = (row + 0.97) / ATLAS_ROWS

            s_min = -1.0 + (2.0 * strip) / 3.0
            s_max = -1.0 + (2.0 * (strip + 1)) / 3.0
            base_v = len(positions)

            for j in range(nv):
                tj = j / (nv - 1)
                for i in range(nu):
                    ti = i / (nu - 1)
                    if not swap:
                        cx = s_min + (s_max - s_min) * ti
                        cy = -1.0 + 2.0 * tj
                    else:
                        cx = -1.0 + 2.0 * tj
                        cy = s_min + (s_max - s_min) * ti

                    p_cube = v_add(f_norm, v_add(v_scale(u_ax, cx), v_scale(v_ax, cy)))
                    n_dir = spherify_cube(*p_cube)

                    # Subtle recessed pillow bevel at panel perimeter
                    edge_u = min(ti, 1.0 - ti)
                    edge_v = min(tj, 1.0 - tj) * 2.4
                    edge = min(edge_u, edge_v)
                    bevel = min(1.0, edge / 0.085)
                    r = BALL_R * (0.985 + 0.015 * (bevel * (2.0 - bevel)))
                    pos = v_scale(n_dir, r)

                    positions.append(pos)
                    # Isotropic 3x6 atlas mapping (no 6:1 stretch)
                    uu = u0_atlas + (u1_atlas - u0_atlas) * ti
                    vv = v0_atlas + (v1_atlas - v0_atlas) * tj
                    uvs.append((uu, vv))

            for j in range(nv - 1):
                for i in range(nu - 1):
                    a = base_v + j * nu + i
                    b = a + 1
                    c = a + nu
                    d = c + 1
                    for tri in ((a, b, d), (a, d, c)):
                        pa, pb, pc = positions[tri[0]], positions[tri[1]], positions[tri[2]]
                        fn = v_cross(v_sub(pb, pa), v_sub(pc, pa))
                        cent = v_scale(v_add(pa, v_add(pb, pc)), 1.0 / 3.0)
                        if v_dot(fn, cent) < 0.0:
                            indices.extend((tri[0], tri[2], tri[1]))
                        else:
                            indices.extend(tri)

            panel_idx += 1

    # Recompute smooth vertex normals from wound triangles
    normals = [(0.0, 0.0, 0.0)] * len(positions)
    inward = 0
    for k in range(0, len(indices), 3):
        i0, i1, i2 = indices[k], indices[k + 1], indices[k + 2]
        p0, p1, p2 = positions[i0], positions[i1], positions[i2]
        fn = v_cross(v_sub(p1, p0), v_sub(p2, p0))
        cent = v_add(p0, v_add(p1, p2))
        if v_dot(fn, cent) <= 0.0:
            inward += 1
        normals[i0] = v_add(normals[i0], fn)
        normals[i1] = v_add(normals[i1], fn)
        normals[i2] = v_add(normals[i2], fn)

    normals = [v_norm(n) for n in normals]
    return positions, normals, uvs, indices, inward


def build_textures():
    w = ATLAS_COLS * PANEL_RES
    h = ATLAS_ROWS * PANEL_RES
    albedo = bytearray(w * h * 3)
    norm_buf = bytearray(w * h * 3)
    rough_buf = bytearray(w * h * 3)

    # Precompute 3x6 panel tiles
    for py in range(h):
        row = py // PANEL_RES
        ly = (py % PANEL_RES) / (PANEL_RES - 1)
        for px in range(w):
            col = px // PANEL_RES
            lx = (px % PANEL_RES) / (PANEL_RES - 1)
            panel = row * ATLAS_COLS + col

            # Border distance inside panel UV [0.03, 0.97]
            bx = min(lx - 0.03, 0.97 - lx) / 0.94
            by = min(ly - 0.03, 0.97 - ly) / 0.94
            bdist = min(bx, by)

            # Seam groove + stitching
            seam = max(0.0, min(1.0, (0.042 - bdist) / 0.042))
            stitch_phase = abs(math.sin((lx + ly) * 95.0))
            stitch = 1.0 if (0.025 < bdist < 0.055 and stitch_phase > 0.72) else 0.0

            # Pebble/dimple grip micro-height inside leather panel
            gx = math.sin(lx * 138.0 + panel * 1.7)
            gy = math.cos(ly * 138.0 + panel * 2.3)
            dimple = gx * gy

            # Tangent-space derivatives for normal map
            nx = -0.35 * (1.0 if bx < by else 0.0) * (1.0 if lx < 0.5 else -1.0) * seam
            ny = -0.35 * (1.0 if by <= bx else 0.0) * (1.0 if ly < 0.5 else -1.0) * seam
            nx += 0.12 * math.cos(lx * 138.0 + panel * 1.7) * gy * (1.0 - seam)
            ny += -0.12 * gx * math.sin(ly * 138.0 + panel * 2.3) * (1.0 - seam)
            nz = math.sqrt(max(0.05, 1.0 - nx * nx - ny * ny))

            # Classic cream-white O'Neills Gaelic leather + green/gold stripe panels on select strips
            r, g, b = 244, 240, 230
            if panel in (1, 7, 13):
                # Subtle Irish green & gold twin stripe band along center of accent panel
                if 0.41 < lx < 0.48 or 0.52 < lx < 0.59:
                    r, g, b = 22, 118, 54
                elif 0.48 <= lx <= 0.52:
                    r, g, b = 224, 180, 32
            elif panel == 4 and 0.44 < lx < 0.56 and 0.44 < ly < 0.56:
                # Inflation valve ring
                vd = math.hypot(lx - 0.5, ly - 0.5)
                if vd < 0.045:
                    r, g, b = 38, 40, 44

            # Dimple & seam shading into albedo
            shade = 1.0 - 0.68 * seam - 0.03 * max(0.0, -dimple)
            if stitch > 0.5:
                r, g, b = 212, 206, 194
            else:
                r = max(0, min(255, int(r * shade)))
                g = max(0, min(255, int(g * shade)))
                b = max(0, min(255, int(b * shade)))

            idx = (py * w + px) * 3
            albedo[idx] = r
            albedo[idx + 1] = g
            albedo[idx + 2] = b

            norm_buf[idx] = max(0, min(255, int((nx * 0.5 + 0.5) * 255)))
            norm_buf[idx + 1] = max(0, min(255, int((ny * 0.5 + 0.5) * 255)))
            norm_buf[idx + 2] = max(0, min(255, int((nz * 0.5 + 0.5) * 255)))

            rough_val = 0.48 + 0.30 * seam + 0.05 * (0.5 - 0.5 * dimple)
            if panel in (1, 7, 13) and 0.41 < lx < 0.59:
                rough_val -= 0.10
            ao_val = 1.0 - 0.72 * seam - 0.06 * max(0.0, -dimple)
            rough_buf[idx] = max(0, min(255, int(max(0.1, min(1.0, rough_val)) * 255)))
            rough_buf[idx + 1] = max(0, min(255, int(max(0.1, min(1.0, ao_val)) * 255)))
            rough_buf[idx + 2] = 0

    return w, h, bytes(albedo), bytes(norm_buf), bytes(rough_buf)


def encode_png_bytes(w: int, h: int, rgb: bytes) -> bytes:
    stride = w * 3
    raw = bytearray((stride + 1) * h)
    for y in range(h):
        dst = y * (stride + 1)
        raw[dst] = 0
        src = y * stride
        raw[dst + 1:dst + 1 + stride] = rgb[src:src + stride]
    comp = zlib.compress(bytes(raw), 6)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", comp) + chunk(b"IEND", b"")


def write_glb(path: str, positions, normals, uvs, indices, png_bytes: bytes) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_bytes = b"".join(struct.pack("<2f", u, 1.0 - v) for u, v in uvs)
    idx_bytes = b"".join(struct.pack("<H", i) for i in indices)

    def pad4(b: bytes) -> bytes:
        return b + b"\x00" * ((4 - len(b) % 4) % 4)

    off0 = 0
    b0 = pad4(pos_bytes)
    off1 = len(b0)
    b1 = pad4(nrm_bytes)
    off2 = off1 + len(b1)
    b2 = pad4(uv_bytes)
    off3 = off2 + len(b2)
    b3 = pad4(idx_bytes)
    off4 = off3 + len(b3)
    b4 = pad4(png_bytes)
    bin_blob = b0 + b1 + b2 + b3 + b4

    xs = [p[0] for p in positions]
    ys = [p[1] for p in positions]
    zs = [p[2] for p in positions]

    gltf = {
        "asset": {"version": "2.0", "generator": "Gaelic_Football_3d/tools/build_gaelic_ball.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "gaelic_ball"}],
        "meshes": [{
            "name": "gaelic_ball",
            "primitives": [{
                "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                "indices": 3,
                "material": 0,
            }],
        }],
        "materials": [{
            "name": "gaelic_leather",
            "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0},
                "metallicFactor": 0.0,
                "roughnessFactor": 0.48,
            },
        }],
        "textures": [{"source": 0, "sampler": 0}],
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 33071}],
        "images": [{"bufferView": 4, "mimeType": "image/png", "name": "ball_albedo"}],
        "buffers": [{"byteLength": len(bin_blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": off0, "byteLength": len(pos_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off1, "byteLength": len(nrm_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off2, "byteLength": len(uv_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off3, "byteLength": len(idx_bytes), "target": 34963},
            {"buffer": 0, "byteOffset": off4, "byteLength": len(png_bytes)},
        ],
        "accessors": [
            {
                "bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3",
                "min": [min(xs), min(ys), min(zs)], "max": [max(xs), max(ys), max(zs)],
            },
            {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(uvs), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
        ],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_pad = json_bytes + b" " * ((4 - len(json_bytes) % 4) % 4)
    total_len = 12 + 8 + len(json_pad) + 8 + len(bin_blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total_len))
        f.write(struct.pack("<II", len(json_pad), 0x4E4F534A))
        f.write(json_pad)
        f.write(struct.pack("<II", len(bin_blob), 0x004E4942))
        f.write(bin_blob)


def main() -> int:
    positions, normals, uvs, indices, inward = build_mesh()
    assert inward == 0, f"Inward triangles found: {inward}"
    w, h, albedo, norm_rgb, rough_rgb = build_textures()
    write_png_rgb(NORM_OUT, w, h, norm_rgb)
    write_png_rgb(ROUGH_OUT, w, h, rough_rgb)
    albedo_png = encode_png_bytes(w, h, albedo)
    write_glb(GLB_OUT, positions, normals, uvs, indices, albedo_png)
    radii = [v_len(p) for p in positions]
    print(f"gaelic_ball: verts={len(positions)} tris={len(indices)//3} inward={inward} "
          f"r=[{min(radii):.5f},{max(radii):.5f}] glb={os.path.getsize(GLB_OUT)}B "
          f"normal={os.path.getsize(NORM_OUT)}B rough_ao={os.path.getsize(ROUGH_OUT)}B")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
