#!/usr/bin/env python3
"""Build the Sherrin the Aussie Rules game draws (#677 / #694).

The previous `ball.glb` was a scaled UV sphere with two hoop seams around the
tips and a row of straight boxes for laces. A match Sherrin is a prolate
ellipsoid of four leather panels: seams run from point to point, and the lace
is a short ladder on the top seam.

Dimensions are the oval profile (`shared/sports_core/params/ball_aussie_oval.txt`),
which is the real ball:

  short circumference  2 π × 87.5 mm ≈ 550 mm   (law band 545–555)
  long circumference   the meridian ellipse ≈ 724 mm   (law band 720–730)
  axis ratio           1.60

The mesh is modelled at that size. `ballRender.json` scale is 1, so the drawn
ball is the profile ball. No texture: four seam ridges and the lace are
geometry, which is cheaper on a Shield than the Gaelic ball's atlas.

    python3 aussies_rules_3d/tools/build_sherrin.py
    python3 aussies_rules_3d/tools/build_sherrin.py --check

glTF is Y-up. The long axis is +X and the laces sit on +Y, which is the axis
`BallReadability` tumbles over the top. Do not move the laces onto +Z: the
flight quaternion rotates around Z and would then leave the lace stuck out
the side.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUT = ROOT / "aussies_rules_3d/public/assets/ball.glb"
PROFILE = ROOT / "shared/sports_core/params/ball_aussie_oval.txt"

# Stitch about 7.6 mm across, sunk so it stands ~2 mm proud of the leather.
# Wider than real thread so the seam is still a line at the 1 m review camera;
# it is one ridge, not a texture sample.
SEAM_TUBE_R = 0.0038
SEAM_INSET = 0.0016

# Eight cross-stitches, 22 mm across, on the middle of the top seam.
LACE_COUNT = 8
LACE_HALF_SPAN = 0.044
LACE_ACROSS = 0.011
LACE_ALONG = 0.0023
LACE_UP = 0.0017

BODY_SEG = 40
BODY_RINGS = 32
SEAM_STEPS = 28
SEAM_AROUND = 7

# One ball. The Gaelic ball is ~3000 tris plus three textures; this stays
# under the same triangle budget with no maps, which is the Shield constraint.
TRI_BUDGET = 8000

# Daytime red leather. Night (dusk) is a runtime tint, not a second mesh.
LEATHER = (0.6392156862745098, 0.12549019607843137, 0.09411764705882353, 1.0)  # #A32018
SEAM = (0.145, 0.042, 0.034, 1.0)
LACE = (0.867, 0.788, 0.655, 1.0)

LEATHER_ROUGH = 0.58
SEAM_ROUGH = 0.74
LACE_ROUGH = 0.46


def read_profile(path=PROFILE):
    values = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if "=" not in line:
            continue
        key, value = (part.strip() for part in line.split("=", 1))
        try:
            values[key] = float(value)
        except ValueError:
            continue
    return values["radius"], values["axis_ratio"]


def ellipse_circumference(semi_major, semi_minor):
    """Ramanujan's second approximation of the meridional circumference."""
    a, b = semi_major, semi_minor
    h = ((a - b) / (a + b)) ** 2
    return math.pi * (a + b) * (1 + 3 * h / (10 + math.sqrt(4 - 3 * h)))


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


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
    length = v_len(a)
    if length < 1e-12:
        return (1.0, 0.0, 0.0)
    return (a[0] / length, a[1] / length, a[2] / length)


def surface(a, b, theta, phi):
    """Prolate ellipsoid. No panel displacement: a 2% pillow made the vertex
    normals fold and the leather shaded as two halves. The four seam ridges
    are what show the panels.
    """
    return (
        a * math.cos(theta),
        b * math.sin(theta) * math.cos(phi),
        b * math.sin(theta) * math.sin(phi),
    )


def surface_normal(a, b, theta, phi):
    point = surface(a, b, theta, phi)
    return v_norm((point[0] / (a * a), point[1] / (b * b), point[2] / (b * b)))


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def ellipsoid_frame(a, b, theta, phi):
    """Point, outward normal, tangent along the meridian, binormal across it."""
    point = (
        a * math.cos(theta),
        b * math.sin(theta) * math.cos(phi),
        b * math.sin(theta) * math.sin(phi),
    )
    normal = v_norm((point[0] / (a * a), point[1] / (b * b), point[2] / (b * b)))
    tangent = v_norm((
        -a * math.sin(theta),
        b * math.cos(theta) * math.cos(phi),
        b * math.cos(theta) * math.sin(phi),
    ))
    binormal = v_norm(v_cross(normal, tangent))
    return point, normal, tangent, binormal


def body_mesh(a, b):
    positions, normals, uvs, indices = [], [], [], []
    for i in range(BODY_RINGS + 1):
        theta = math.pi * i / BODY_RINGS
        for j in range(BODY_SEG + 1):
            phi = 2 * math.pi * j / BODY_SEG
            positions.extend(surface(a, b, theta, phi))
            normals.extend(surface_normal(a, b, theta, phi))
            uvs.extend((j / BODY_SEG, 1.0 - i / BODY_RINGS))
    for i in range(BODY_RINGS):
        for j in range(BODY_SEG):
            v0 = i * (BODY_SEG + 1) + j
            v1 = v0 + 1
            v2 = v0 + BODY_SEG + 1
            v3 = v2 + 1
            for tri in ((v0, v2, v1), (v1, v2, v3)):
                p0 = positions[tri[0] * 3:tri[0] * 3 + 3]
                p1 = positions[tri[1] * 3:tri[1] * 3 + 3]
                p2 = positions[tri[2] * 3:tri[2] * 3 + 3]
                fn = v_cross(v_sub(tuple(p1), tuple(p0)), v_sub(tuple(p2), tuple(p0)))
                centre = (
                    (p0[0] + p1[0] + p2[0]) / 3,
                    (p0[1] + p1[1] + p2[1]) / 3,
                    (p0[2] + p1[2] + p2[2]) / 3,
                )
                if v_dot(fn, centre) < 0:
                    indices.extend((tri[0], tri[2], tri[1]))
                else:
                    indices.extend(tri)
    return positions, normals, uvs, indices


def seam_mesh(a, b, phi):
    positions, normals, uvs, indices = [], [], [], []
    for i in range(SEAM_STEPS + 1):
        theta = math.pi * i / SEAM_STEPS
        point, normal, _tangent, binormal = ellipsoid_frame(a, b, theta, phi)
        centre = v_sub(point, v_scale(normal, SEAM_INSET))
        for j in range(SEAM_AROUND + 1):
            psi = 2 * math.pi * j / SEAM_AROUND
            outward = math.cos(psi)
            side = math.sin(psi)
            radial = v_add(v_scale(normal, outward), v_scale(binormal, side))
            positions.extend(v_add(centre, v_scale(radial, SEAM_TUBE_R)))
            normals.extend(v_norm(radial))
            uvs.extend((i / SEAM_STEPS, j / SEAM_AROUND))
    span = SEAM_AROUND + 1
    for i in range(SEAM_STEPS):
        for j in range(SEAM_AROUND):
            v0 = i * span + j
            v1 = v0 + span
            indices.extend((v0, v1, v0 + 1, v0 + 1, v1, v1 + 1))
    return positions, normals, uvs, indices


def lace_mesh(a, b):
    """Cross-stitches on the +Y seam, following the leather."""
    positions, normals, uvs, indices = [], [], [], []
    phi = 0.0
    for n in range(LACE_COUNT):
        if LACE_COUNT == 1:
            x = 0.0
        else:
            x = -LACE_HALF_SPAN + (2 * LACE_HALF_SPAN) * n / (LACE_COUNT - 1)
        theta = math.acos(max(-1.0, min(1.0, x / a)))
        point, normal, tangent, binormal = ellipsoid_frame(a, b, theta, phi)
        centre = v_add(point, v_scale(normal, SEAM_TUBE_R * 0.35))
        def at(sx, sy, sz):
            return v_add(
                centre,
                v_add(
                    v_scale(tangent, sx * LACE_ALONG),
                    v_add(v_scale(binormal, sy * LACE_ACROSS), v_scale(normal, sz * LACE_UP)),
                ),
            )

        # Four corners per face, so each face keeps its own outward normal.
        quads = [
            ((-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)),
            ((-1, 1, -1), (1, 1, -1), (1, -1, -1), (-1, -1, -1)),
            ((-1, 1, -1), (-1, 1, 1), (1, 1, 1), (1, 1, -1)),
            ((1, -1, -1), (1, -1, 1), (-1, -1, 1), (-1, -1, -1)),
            ((1, -1, -1), (1, 1, -1), (1, 1, 1), (1, -1, 1)),
            ((-1, -1, 1), (-1, 1, 1), (-1, 1, -1), (-1, -1, -1)),
        ]
        for quad in quads:
            pts = [at(*c) for c in quad]
            fn = v_norm(v_cross(v_sub(pts[1], pts[0]), v_sub(pts[2], pts[0])))
            base = len(positions) // 3
            for p in pts:
                positions.extend(p)
                normals.extend(fn)
                uvs.extend((0.5, 0.5))
            indices.extend((base, base + 1, base + 2, base, base + 2, base + 3))
    return positions, normals, uvs, indices


class Builder:
    def __init__(self):
        self.buffer = bytearray()
        self.accessors = []
        self.buffer_views = []
        self.primitives = []
        self.materials = []

    def _view(self, data):
        while len(self.buffer) % 4:
            self.buffer.append(0)
        offset = len(self.buffer)
        self.buffer.extend(data)
        self.buffer_views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(data)})
        return len(self.buffer_views) - 1

    def add_primitive(self, name, positions, normals, uvs, indices, colour, roughness):
        if max(indices) > 65535:
            raise ValueError(f"{name} exceeds uint16 indices")
        pos_view = self._view(struct.pack(f"<{len(positions)}f", *positions))
        self.accessors.append(
            {
                "bufferView": pos_view,
                "componentType": 5126,
                "count": len(positions) // 3,
                "type": "VEC3",
                "min": [min(positions[i::3]) for i in range(3)],
                "max": [max(positions[i::3]) for i in range(3)],
            }
        )
        position_accessor = len(self.accessors) - 1
        normal_view = self._view(struct.pack(f"<{len(normals)}f", *normals))
        self.accessors.append(
            {"bufferView": normal_view, "componentType": 5126, "count": len(normals) // 3, "type": "VEC3"}
        )
        uv_view = self._view(struct.pack(f"<{len(uvs)}f", *uvs))
        self.accessors.append(
            {"bufferView": uv_view, "componentType": 5126, "count": len(uvs) // 2, "type": "VEC2"}
        )
        index_view = self._view(struct.pack(f"<{len(indices)}H", *indices))
        self.accessors.append(
            {"bufferView": index_view, "componentType": 5123, "count": len(indices), "type": "SCALAR"}
        )
        self.materials.append(
            {
                "name": name,
                "doubleSided": False,
                "pbrMetallicRoughness": {
                    "baseColorFactor": list(colour),
                    "metallicFactor": 0.0,
                    "roughnessFactor": roughness,
                },
            }
        )
        self.primitives.append(
            {
                "attributes": {
                    "POSITION": position_accessor,
                    "NORMAL": len(self.accessors) - 3,
                    "TEXCOORD_0": len(self.accessors) - 2,
                },
                "indices": len(self.accessors) - 1,
                "material": len(self.materials) - 1,
                "mode": 4,
            }
        )

    def glb(self):
        while len(self.buffer) % 4:
            self.buffer.append(0)
        document = {
            "asset": {"version": "2.0", "generator": "aussies_rules_3d/tools/build_sherrin.py"},
            "scene": 0,
            "scenes": [{"nodes": [0]}],
            "nodes": [{"name": "Ball", "mesh": 0}],
            "meshes": [{"name": "Ball", "primitives": self.primitives}],
            "materials": self.materials,
            "accessors": self.accessors,
            "bufferViews": self.buffer_views,
            "buffers": [{"byteLength": len(self.buffer)}],
        }
        chunk = json.dumps(document, separators=(",", ":")).encode()
        chunk += b" " * ((4 - len(chunk) % 4) % 4)
        binary = bytes(self.buffer)
        total = 12 + 8 + len(chunk) + 8 + len(binary)
        return (
            struct.pack("<III", 0x46546C67, 2, total)
            + struct.pack("<II", len(chunk), 0x4E4F534A)
            + chunk
            + struct.pack("<II", len(binary), 0x004E4942)
            + binary
        )


def build(radius, axis_ratio):
    a = radius * axis_ratio
    b = radius
    builder = Builder()
    builder.add_primitive("leather", *body_mesh(a, b), LEATHER, LEATHER_ROUGH)
    for k in range(4):
        builder.add_primitive("seam", *seam_mesh(a, b, k * math.pi / 2), SEAM, SEAM_ROUGH)
    builder.add_primitive("lace", *lace_mesh(a, b), LACE, LACE_ROUGH)
    return builder.glb()


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--out", default=str(DEFAULT_OUT))
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    radius, axis_ratio = read_profile()
    data = build(radius, axis_ratio)
    out = Path(args.out)
    short_mm = 2 * math.pi * radius * 1000
    long_mm = ellipse_circumference(radius * axis_ratio, radius) * 1000
    if args.check:
        current = out.read_bytes() if out.exists() else b""
        if current != data:
            print(f"STALE {out}: {len(current)} bytes on disk, {len(data)} from the builder")
            return 1
        print(f"OK    {out}: {len(data)} bytes, {long_mm:.1f} x {short_mm:.1f} mm")
        return 0
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"wrote {out}: {len(data)} bytes, long {long_mm:.1f} mm, short {short_mm:.1f} mm")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
