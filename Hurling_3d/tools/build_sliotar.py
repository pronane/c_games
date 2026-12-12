#!/usr/bin/env python3
"""Build the sliotar the Hurling game draws (#704).

The game has looked for `assets/sliotar.glb` since it was written and fallen back to
a plain sphere when it was not there - which it never was, so the hurling ball has
always been a beige ball with a faint wireframe over it. `ball_assets.py` had no
sliotar to measure for the same reason.

This writes the missing asset: a 73 mm sphere of white leather with one raised seam
running round it, in two materials, modelled at the size the game plays the ball at
(`GAME_BALL_REST` in `src/game.h`), because `DrawModel(ballModel, p, 1.0f, ...)`
applies no scale.

No dependencies, no renderer: a glTF 2.0 binary is a JSON document and a buffer.

    python3 Hurling_3d/tools/build_sliotar.py            # writes assets/sliotar.glb
    python3 Hurling_3d/tools/build_sliotar.py --check    # rebuild and compare

The seam is one great circle, as a sliotar's is: a raised stitched ridge dividing the
ball into two halves. It is a torus of minor radius `SEAM_HALF_WIDTH` centred on the
leather, so it stands `SEAM_HALF_WIDTH` proud and sinks the same amount in - real
stitching, not a painted line.
"""

from __future__ import annotations

import argparse
import json
import math
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUT = ROOT / "Hurling_3d/assets/sliotar.glb"
GAME_HEADER = ROOT / "Hurling_3d/src/game.h"

# The ball the game plays. Read from the header rather than typed again.
DEFAULT_RADIUS_M = 0.0365

# 5.2 mm of stitching on a 73 mm ball. Any thinner and the ridge is sub-pixel at the
# distance a reviewer can stand from the ball; see `ball_assets.py --json`, which
# reports exactly where it stops reading.
SEAM_HALF_WIDTH = 0.0026

LEATHER = (0.933, 0.910, 0.839, 1.0)   # the fallback sphere's colour, kept
SEAM = (0.620, 0.110, 0.100, 1.0)      # red thread: 0.31 from the leather on red

SPHERE_SEGMENTS = 48
SPHERE_RINGS = 32
SEAM_MAJOR = 96
SEAM_MINOR = 12


def read_radius(path=GAME_HEADER):
    text = Path(path).read_text(encoding="utf-8")
    match = re.search(r"#define\s+GAME_BALL_REST\s+([0-9.]+)f", text)
    return float(match.group(1)) if match else DEFAULT_RADIUS_M


def sphere(radius, segments, rings):
    """UV sphere, counter-clockwise seen from outside, with equirectangular UVs."""
    positions, normals, uvs, indices = [], [], [], []
    for ring in range(rings + 1):
        theta = math.pi * ring / rings
        for segment in range(segments + 1):
            phi = 2 * math.pi * segment / segments
            x = math.sin(theta) * math.cos(phi)
            y = math.cos(theta)
            z = math.sin(theta) * math.sin(phi)
            positions.extend((x * radius, y * radius, z * radius))
            normals.extend((x, y, z))
            uvs.extend((segment / segments, 1.0 - ring / rings))
    for ring in range(rings):
        for segment in range(segments):
            a = ring * (segments + 1) + segment
            b = a + segments + 1
            indices.extend((a, b, a + 1, a + 1, b, b + 1))
    return positions, normals, uvs, indices


def seam(radius, half_width, major, minor):
    """A torus round the equator, half sunk into the leather."""
    positions, normals, uvs, indices = [], [], [], []
    for i in range(major + 1):
        phi = 2 * math.pi * i / major
        for j in range(minor + 1):
            psi = 2 * math.pi * j / minor
            # Tube around a circle of `radius` in the XZ plane.
            outward = math.cos(psi)
            up = math.sin(psi)
            x = math.cos(phi) * (radius + half_width * outward)
            z = math.sin(phi) * (radius + half_width * outward)
            y = half_width * up
            positions.extend((x, y, z))
            normals.extend((math.cos(phi) * outward, up, math.sin(phi) * outward))
            uvs.extend((i / major, j / minor))
    for i in range(major):
        for j in range(minor):
            a = i * (minor + 1) + j
            b = a + minor + 1
            indices.extend((a, b, a + 1, a + 1, b, b + 1))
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
        normal_accessor = len(self.accessors) - 1
        index_view = self._view(struct.pack(f"<{len(indices)}H", *indices))
        self.accessors.append(
            {"bufferView": index_view, "componentType": 5123, "count": len(indices), "type": "SCALAR"}
        )
        index_accessor = len(self.accessors) - 1
        # Texcoords as well: the material has no texture, but a mesh with no UVs at all
        # leaves raylib binding attribute slot 0 and any shader that samples a map
        # reading whatever is there (#704).
        uv_view = self._view(struct.pack(f"<{len(uvs)}f", *uvs))
        self.accessors.append(
            {"bufferView": uv_view, "componentType": 5126, "count": len(uvs) // 2, "type": "VEC2"}
        )
        uv_accessor = len(self.accessors) - 1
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
                    "NORMAL": normal_accessor,
                    "TEXCOORD_0": uv_accessor,
                },
                "indices": index_accessor,
                "material": len(self.materials) - 1,
                "mode": 4,
            }
        )

    def glb(self):
        while len(self.buffer) % 4:
            self.buffer.append(0)
        document = {
            "asset": {"version": "2.0", "generator": "Hurling_3d/tools/build_sliotar.py"},
            "scene": 0,
            "scenes": [{"nodes": [0]}],
            "nodes": [{"name": "sliotar", "mesh": 0}],
            "meshes": [{"name": "sliotar", "primitives": self.primitives}],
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


def build(radius=DEFAULT_RADIUS_M):
    builder = Builder()
    builder.add_primitive("leather", *sphere(radius, SPHERE_SEGMENTS, SPHERE_RINGS), LEATHER, 0.62)
    builder.add_primitive(
        "seam", *seam(radius, SEAM_HALF_WIDTH, SEAM_MAJOR, SEAM_MINOR), SEAM, 0.45
    )
    return builder.glb()


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--out", default=str(DEFAULT_OUT))
    parser.add_argument("--radius", type=float, default=None)
    parser.add_argument("--check", action="store_true", help="rebuild and compare with the file on disk")
    args = parser.parse_args(argv)

    radius = args.radius if args.radius is not None else read_radius()
    data = build(radius)
    out = Path(args.out)
    if args.check:
        current = out.read_bytes() if out.exists() else b""
        if current != data:
            print(f"STALE {out}: {len(current)} bytes on disk, {len(data)} from the builder")
            return 1
        print(f"OK    {out}: {len(data)} bytes, {radius * 2000:.1f} mm, matches the builder")
        return 0
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"wrote {out}: {len(data)} bytes, {radius * 2000:.1f} mm across")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
