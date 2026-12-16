#!/usr/bin/env python3
"""Measure the balls the two games draw, and check them against the balls they simulate.

#694's first requirement is "distinct, high-quality meshes and materials for the AFL
oval and the Gaelic round ball". Until this file existed, nothing in the repo read
either shipped mesh: the Sherrin could have been replaced by a sphere - which is
exactly the bug that opened the issue - and every test would still pass, because the
shape lived only in a GLB nobody measured and a scale constant in `main.ts`.

So this is the contract, in numbers a reviewer can check:

  oval   the body primitive's long:short ratio is the profile's `axis_ratio`
         (shared/sports_core/params/ball_aussie_oval.txt), and its world size is that
         profile's 280 x 175 mm once the game's own render scale is applied
  round  the body primitive is a sphere, and its diameter is the radius the Gaelic
         game rests the ball on (`GAME_BALL_REST` in Gaelic_Football_3d/src/game.h)
  both   the ball is not one flat colour: either an accent material that differs from
         the body by a visible margin, or a texture with panels in it
  apart  the two silhouettes cannot be confused: ratio >= 1.35 against <= 1.05
  sliotar  the Hurling ball is a 73 mm sphere (GAME_BALL_REST in Hurling_3d/src/game.h)
         with a raised seam whose material differs from the leather by a visible
         margin, and the contract reports how close a viewer has to be for that seam
         to be more than a smudge on screen (#704)

It is dependency-free and reads only the shipped files, so it runs anywhere python3
does - no renderer, no GPU, no captured frame. It measures the *body* primitive for
shape: a seam band standing proud of the leather is a surface feature, and measuring
the union of the two would call a correct Sherrin "too fat".

Usage:
    python3 shared/sports_capture/ball_assets.py            # both balls, defaults
    python3 shared/sports_capture/ball_assets.py --json     # machine-readable

Exit code 0 when every check passes, 1 otherwise.
"""

from __future__ import annotations

import json
import math
import re
import struct
import sys

GLB_MAGIC = 0x46546C67
CHUNK_JSON = 0x4E4F534A

# Defaults are the shipped files, so CI needs no arguments.
AUSSIE_GLB = "aussies_rules_3d/public/assets/ball.glb"
GAELIC_GLB = "Gaelic_Football_3d/assets/models/gaelic_ball.glb"
AUSSIE_RENDER = "aussies_rules_3d/src/render/ballRender.json"
AUSSIE_PROFILE = "shared/sports_core/params/ball_aussie_oval.txt"
GAELIC_HEADER = "Gaelic_Football_3d/src/game.h"
HURLING_GLB = "Hurling_3d/assets/sliotar.glb"
HURLING_HEADER = "Hurling_3d/src/game.h"

# Tolerances. The two GLBs are modelled independently of the physics profiles and
# brought to world size by a render scale, so they cannot be expected to agree to the
# millimetre; they can be expected not to drift into each other's shape.
RATIO_TOLERANCE = 0.05
LENGTH_TOLERANCE = 0.05
MINOR_TOLERANCE = 0.06
ROUND_TOLERANCE = 0.05
SPHERE_RATIO_MAX = 1.05
OVAL_RATIO_MIN = 1.35
SEPARATION_MIN = 0.40
# Minimum channel difference for "these two materials read as different colours".
COLOUR_SEPARATION_MIN = 0.20
# A sliotar's seam is stitched and stands proud of the leather; a painted line would
# not catch the light low down, which is most of the time a hurling ball is seen.
SLIOTAR_SEAM_PROUD_MIN = 1.03
# Two balls are different balls. A sliotar is 73 mm and a Gaelic football 220 mm, so
# there is no honest way to confuse them by size; this is the assertion that says so.
SLIOTAR_DIAMETER_SEPARATION_MIN = 2.0
# Where the seam has to survive as a line on screen, and how many pixels that is.
# The hurling camera runs 30-40 degrees vertical over 720 lines in the CI capture
# (Hurling_3d/src/main.c), and a reviewer can get within about 3 m of the ball in a
# close shot - which is the only place a 5 mm ridge can be judged at all.
SEAM_READ_DISTANCE_M = 3.0
SEAM_READ_MIN_PX = 1.5
REFERENCE_FOVY_DEG = 36.0
REFERENCE_LINES = 720

IDENTITY = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0)


# --------------------------------------------------------------------------- glb


def _read_chunks(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if len(data) < 12:
        raise ValueError(f"{path}: not a GLB (too short)")
    magic, version, length = struct.unpack("<III", data[:12])
    if magic != GLB_MAGIC:
        raise ValueError(f"{path}: not a GLB")
    if version != 2:
        raise ValueError(f"{path}: GLB version {version}, expected 2")
    offset = 12
    document = None
    binary = b""
    while offset < min(length, len(data)):
        chunk_length, chunk_type = struct.unpack("<II", data[offset : offset + 8])
        chunk = data[offset + 8 : offset + 8 + chunk_length]
        if chunk_type == CHUNK_JSON:
            document = json.loads(chunk)
        elif chunk_type == 0x004E4942:
            binary = chunk
        offset += 8 + chunk_length
    if document is None:
        raise ValueError(f"{path}: no JSON chunk")
    return document, binary


def _multiply(a, b):
    out = [0.0] * 16
    for row in range(4):
        for col in range(4):
            out[row * 4 + col] = sum(a[row * 4 + k] * b[k * 4 + col] for k in range(4))
    return tuple(out)


def _node_matrix(node):
    if "matrix" in node:
        # glTF stores column-major; transpose into row-major for our maths.
        m = node["matrix"]
        return tuple(m[col * 4 + row] for row in range(4) for col in range(4))
    tx, ty, tz = node.get("translation", (0.0, 0.0, 0.0))
    qx, qy, qz, qw = node.get("rotation", (0.0, 0.0, 0.0, 1.0))
    sx, sy, sz = node.get("scale", (1.0, 1.0, 1.0))
    rot = (
        1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw), 0.0,
        2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw), 0.0,
        2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy), 0.0,
        0.0, 0.0, 0.0, 1.0,
    )
    scale = (sx, 0.0, 0.0, 0.0, 0.0, sy, 0.0, 0.0, 0.0, 0.0, sz, 0.0, 0.0, 0.0, 0.0, 1.0)
    translate = (1.0, 0.0, 0.0, tx, 0.0, 1.0, 0.0, ty, 0.0, 0.0, 1.0, tz, 0.0, 0.0, 0.0, 1.0)
    return _multiply(translate, _multiply(rot, scale))


def _apply(m, x, y, z):
    return (
        m[0] * x + m[1] * y + m[2] * z + m[3],
        m[4] * x + m[5] * y + m[6] * z + m[7],
        m[8] * x + m[9] * y + m[10] * z + m[11],
    )


def measure(path):
    """Every drawable primitive in a GLB, with a world-space bounding box."""
    document, _ = _read_chunks(path)
    nodes = document.get("nodes", [])
    meshes = document.get("meshes", [])
    materials = document.get("materials", [])
    accessors = document.get("accessors", [])
    textures = document.get("textures", [])

    primitives = []

    def walk(index, parent):
        node = nodes[index]
        matrix = _multiply(parent, _node_matrix(node))
        if "mesh" in node:
            for primitive in meshes[node["mesh"]].get("primitives", []):
                accessor = accessors[primitive["attributes"]["POSITION"]]
                low, high = accessor["min"], accessor["max"]
                corners = [
                    _apply(matrix, x, y, z)
                    for x in (low[0], high[0])
                    for y in (low[1], high[1])
                    for z in (low[2], high[2])
                ]
                lo = [min(c[i] for c in corners) for i in range(3)]
                hi = [max(c[i] for c in corners) for i in range(3)]
                material = materials[primitive["material"]] if "material" in primitive else {}
                pbr = material.get("pbrMetallicRoughness", {})
                primitives.append(
                    {
                        "material": material.get("name", "unnamed"),
                        "vertices": accessor["count"],
                        "size": tuple(round(hi[i] - lo[i], 6) for i in range(3)),
                        "centre": tuple(round((hi[i] + lo[i]) / 2, 6) for i in range(3)),
                        "volume": (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]),
                        "base_colour": pbr.get("baseColorFactor"),
                        "textured": "baseColorTexture" in pbr,
                        "metallic": pbr.get("metallicFactor"),
                        "roughness": pbr.get("roughnessFactor"),
                    }
                )
        for child in node.get("children", []):
            walk(child, matrix)

    scene = document.get("scenes", [{}])[document.get("scene", 0)]
    for root in scene.get("nodes", []):
        walk(root, IDENTITY)
    if not primitives:
        raise ValueError(f"{path}: no drawable primitives")
    return {"path": path, "primitives": primitives, "textures": len(textures)}


# ------------------------------------------------------------------- expectations


def read_key_values(path):
    values = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            line = line.split("#", 1)[0].strip()
            if "=" not in line:
                continue
            key, value = (part.strip() for part in line.split("=", 1))
            try:
                values[key] = float(value)
            except ValueError:
                continue
    return values


def read_ball_rest(path):
    """`GAME_BALL_REST` from a game header: the radius the game rests the ball on."""
    with open(path, encoding="utf-8") as handle:
        text = handle.read()
    match = re.search(r"#define\s+GAME_BALL_REST\s+([0-9.]+)f", text)
    if not match:
        raise ValueError(f"{path}: GAME_BALL_REST not found")
    return float(match.group(1))


def read_gaelic_radius(path=GAELIC_HEADER):
    return read_ball_rest(path)


def read_render(path=AUSSIE_RENDER):
    with open(path, encoding="utf-8") as handle:
        return json.load(handle)


def hex_colour(value):
    value = value.lstrip("#")
    return tuple(int(value[i : i + 2], 16) / 255.0 for i in (0, 2, 4))


# ----------------------------------------------------------------------- contract


def body_primitive(measurement):
    """The primitive that is the ball itself: the largest by bounding volume.

    A seam band or a lace sits on the surface and inflates the union of the mesh, so
    measuring all of them together would call a correct 280 x 175 mm Sherrin fat.
    """
    return max(measurement["primitives"], key=lambda p: p["volume"])


def proud_of_body(primitive, body):
    """How far a surface feature reaches beyond the body, per axis, at most.

    A seam band that stands 16% beyond the leather is what makes the ball read as a
    Sherrin at broadcast size; one buried inside the silhouette would be invisible,
    which is worth reporting rather than assuming.
    """
    return round(
        max(
            (abs(primitive["centre"][i]) + primitive["size"][i] / 2) / (body["size"][i] / 2)
            for i in range(3)
        ),
        3,
    )


def _fmt(value):
    return f"{value:.4f}"


def check_oval(measurement, profile, render):
    """Checks for the AFL Sherrin. Returns (violations, facts)."""
    radius = profile["radius"]
    axis_ratio = profile["axis_ratio"]
    scale = render["scale"]
    body = body_primitive(measurement)
    length = max(body["size"]) * scale
    minor = min(body["size"]) * scale
    ratio = length / minor
    expected_length = 2 * radius * axis_ratio
    expected_minor = 2 * radius

    violations = []
    if abs(ratio - axis_ratio) / axis_ratio > RATIO_TOLERANCE:
        violations.append(
            f"oval body ratio {ratio:.3f} is not the profile's axis_ratio {axis_ratio:.3f} "
            f"(tolerance {RATIO_TOLERANCE:.0%})"
        )
    if abs(length - expected_length) / expected_length > LENGTH_TOLERANCE:
        violations.append(
            f"oval world length {_fmt(length)} m is not the profile's {_fmt(expected_length)} m "
            f"(tolerance {LENGTH_TOLERANCE:.0%})"
        )
    if abs(minor - expected_minor) / expected_minor > MINOR_TOLERANCE:
        violations.append(
            f"oval world minor axis {_fmt(minor)} m is not the profile's {_fmt(expected_minor)} m "
            f"(tolerance {MINOR_TOLERANCE:.0%})"
        )
    if ratio < OVAL_RATIO_MIN:
        violations.append(f"oval is not oval: ratio {ratio:.3f} < {OVAL_RATIO_MIN}")

    # The bands have to read, so the ball cannot be one flat colour.
    runtime = hex_colour(render["leatherColor"])
    accents = [p for p in measurement["primitives"] if p["material"] != body["material"]]
    reading = [
        p
        for p in accents
        if p["base_colour"] is not None
        and max(abs(runtime[i] - p["base_colour"][i]) for i in range(3)) >= COLOUR_SEPARATION_MIN
    ]
    if not reading and not any(p["textured"] for p in measurement["primitives"]):
        violations.append(
            f"no accent material reads against the runtime leather {render['leatherColor']} "
            f"(needs a channel difference of {COLOUR_SEPARATION_MIN}) and no texture"
        )

    facts = {
        "body_material": body["material"],
        "drawn_length_m": round(length, 4),
        "drawn_minor_m": round(minor, 4),
        "drawn_ratio": round(ratio, 3),
        "profile_length_m": round(expected_length, 4),
        "profile_minor_m": round(expected_minor, 4),
        "profile_ratio": axis_ratio,
        "runtime_leather": render["leatherColor"],
        "accents": [
            {
                "material": p["material"],
                "colour": [round(c, 3) for c in p["base_colour"]] if p["base_colour"] else None,
                "proud_of_body": proud_of_body(p, body),
            }
            for p in accents
        ],
    }
    return violations, facts


def check_round(measurement, radius):
    """Checks for the Gaelic ball. Returns (violations, facts)."""
    body = body_primitive(measurement)
    high, low = max(body["size"]), min(body["size"])
    ratio = high / low
    expected = 2 * radius
    violations = []
    if ratio > SPHERE_RATIO_MAX:
        violations.append(f"round ball is not round: bounding ratio {ratio:.3f} > {SPHERE_RATIO_MAX}")
    if abs(high - expected) / expected > ROUND_TOLERANCE:
        violations.append(
            f"round ball diameter {_fmt(high)} m is not the game's {_fmt(expected)} m "
            f"(tolerance {ROUND_TOLERANCE:.0%})"
        )
    if not any(p["textured"] for p in measurement["primitives"]) and len(measurement["primitives"]) < 2:
        violations.append("round ball has neither a texture nor an accent material: it is one flat colour")
    facts = {
        "body_material": body["material"],
        "drawn_diameter_m": round(high, 4),
        "expected_diameter_m": round(expected, 4),
        "drawn_ratio": round(ratio, 3),
        "textures": measurement["textures"],
    }
    return violations, facts


def pixels_for(width_m, distance_m, fovy_deg=REFERENCE_FOVY_DEG, lines=REFERENCE_LINES):
    """How many pixels `width_m` covers at `distance_m` on a `lines`-high frame."""
    m_per_px = 2 * distance_m * math.tan(math.radians(fovy_deg) / 2) / lines
    return width_m / m_per_px


def readable_distance(width_m, target_px, fovy_deg=REFERENCE_FOVY_DEG, lines=REFERENCE_LINES):
    """The furthest distance at which `width_m` still covers `target_px`."""
    return width_m * lines / (2 * target_px * math.tan(math.radians(fovy_deg) / 2))


def check_sliotar(measurement, radius):
    """Checks for the Hurling sliotar (#704). Returns (violations, facts).

    Round, the size the game plays it at, and with a seam that is a different colour
    from the leather and stands proud of it. The seam's pixels at distance are reported
    rather than asserted: a 5 mm ridge on a 73 mm ball cannot read at fifteen metres,
    and a contract that pretended otherwise would be the same mistake as claiming a
    capture proved a look.
    """
    body = body_primitive(measurement)
    high, low = max(body["size"]), min(body["size"])
    ratio = high / low
    expected = 2 * radius
    violations = []
    if ratio > SPHERE_RATIO_MAX:
        violations.append(f"sliotar is not round: bounding ratio {ratio:.3f} > {SPHERE_RATIO_MAX}")
    if abs(high - expected) / expected > ROUND_TOLERANCE:
        violations.append(
            f"sliotar diameter {_fmt(high)} m is not the game's {_fmt(expected)} m "
            f"(tolerance {ROUND_TOLERANCE:.0%}, GAME_BALL_REST)"
        )

    leather = body["base_colour"]
    accents = [p for p in measurement["primitives"] if p["material"] != body["material"]]
    seams = [
        p
        for p in accents
        if p["base_colour"] is not None
        and leather is not None
        and max(abs(leather[i] - p["base_colour"][i]) for i in range(3)) >= COLOUR_SEPARATION_MIN
    ]
    if not seams:
        violations.append(
            "the sliotar has no seam that reads against its leather: no accent material "
            f"differs from it by {COLOUR_SEPARATION_MIN} of a channel and no texture carries one"
        )
    facts = {
        "body_material": body["material"],
        "drawn_diameter_m": round(high, 4),
        "expected_diameter_m": round(expected, 4),
        "drawn_ratio": round(ratio, 3),
        "seam": None,
    }
    if seams:
        seam = max(seams, key=lambda p: p["volume"])
        proud = proud_of_body(seam, body)
        width_m = min(seam["size"])
        if proud < SLIOTAR_SEAM_PROUD_MIN:
            violations.append(
                f"sliotar seam stands only {proud:.3f}x the leather radius; "
                f"a {SLIOTAR_SEAM_PROUD_MIN:.2f}x ridge is what catches the light"
            )
        at_distance = pixels_for(width_m, SEAM_READ_DISTANCE_M)
        if at_distance < SEAM_READ_MIN_PX:
            violations.append(
                f"sliotar seam is {_fmt(width_m * 1000)} mm wide, which is {at_distance:.2f} px at "
                f"{SEAM_READ_DISTANCE_M:.0f} m - under the {SEAM_READ_MIN_PX} px that makes a line"
            )
        facts["seam"] = {
            "material": seam["material"],
            "colour": [round(c, 3) for c in seam["base_colour"]],
            "proud_of_body": proud,
            "width_mm": round(width_m * 1000, 2),
            "pixels_at_3m": round(at_distance, 2),
            "pixels_at_6m": round(pixels_for(width_m, 6.0), 2),
            "pixels_at_10m": round(pixels_for(width_m, 10.0), 2),
            "reads_to_m": round(readable_distance(width_m, SEAM_READ_MIN_PX), 2),
        }
    return violations, facts


def check_apart(oval_facts, round_facts, sliotar_facts=None):
    violations = []
    separation = oval_facts["drawn_ratio"] - round_facts["drawn_ratio"]
    if separation < SEPARATION_MIN:
        violations.append(
            f"the two silhouettes are {separation:.3f} apart in axis ratio, "
            f"less than the {SEPARATION_MIN} that keeps them distinguishable"
        )
    if oval_facts["drawn_ratio"] < OVAL_RATIO_MIN:
        violations.append("the AFL ball is not oval enough to be told from the round one")
    if round_facts["drawn_ratio"] > SPHERE_RATIO_MAX:
        violations.append("the Gaelic ball is not round enough to be told from the oval one")
    if sliotar_facts is not None:
        # Both are spheres; what tells them apart is size, and by three times over.
        size_separation = round_facts["drawn_diameter_m"] / sliotar_facts["drawn_diameter_m"]
        if size_separation < SLIOTAR_DIAMETER_SEPARATION_MIN:
            violations.append(
                f"the Gaelic ball is only {size_separation:.2f}x the sliotar across, less than "
                f"the {SLIOTAR_DIAMETER_SEPARATION_MIN}x that keeps two spheres apart"
            )
        if sliotar_facts["drawn_ratio"] > SPHERE_RATIO_MAX:
            violations.append("the sliotar is not round enough to be a sliotar")
    return violations


# ---------------------------------------------------------------------------- cli


def main(argv):
    import argparse

    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--aussie", default=AUSSIE_GLB)
    parser.add_argument("--gaelic", default=GAELIC_GLB)
    parser.add_argument("--aussie-profile", default=AUSSIE_PROFILE)
    parser.add_argument("--aussie-render", default=AUSSIE_RENDER)
    parser.add_argument("--gaelic-header", default=GAELIC_HEADER)
    parser.add_argument("--sliotar", default=HURLING_GLB)
    parser.add_argument("--hurling-header", default=HURLING_HEADER)
    parser.add_argument("--json", action="store_true", help="print the measurements as JSON")
    args = parser.parse_args(argv)

    profile = read_key_values(args.aussie_profile)
    for key in ("radius", "axis_ratio"):
        if key not in profile:
            print(f"::error::{args.aussie_profile}: missing {key}")
            return 1
    render = read_render(args.aussie_render)
    gaelic_radius = read_gaelic_radius(args.gaelic_header)
    hurling_radius = read_ball_rest(args.hurling_header)

    oval = measure(args.aussie)
    round_ball = measure(args.gaelic)
    sliotar_ball = measure(args.sliotar)
    oval_violations, oval_facts = check_oval(oval, profile, render)
    round_violations, round_facts = check_round(round_ball, gaelic_radius)
    sliotar_violations, sliotar_facts = check_sliotar(sliotar_ball, hurling_radius)
    apart_violations = check_apart(oval_facts, round_facts, sliotar_facts)
    violations = (
        [f"oval: {v}" for v in oval_violations]
        + [f"round: {v}" for v in round_violations]
        + [f"sliotar: {v}" for v in sliotar_violations]
        + [f"apart: {v}" for v in apart_violations]
    )

    if args.json:
        print(
            json.dumps(
                {"oval": oval_facts, "round": round_facts, "sliotar": sliotar_facts, "violations": violations},
                indent=2,
            )
        )
    else:
        print(f"oval   {args.aussie}")
        print(
            f"  drawn   {oval_facts['drawn_length_m']:.4f} x {oval_facts['drawn_minor_m']:.4f} m"
            f"  ratio {oval_facts['drawn_ratio']:.3f}  ({oval_facts['body_material']},"
            f" render scale {render['scale']})"
        )
        print(
            f"  profile {oval_facts['profile_length_m']:.4f} x {oval_facts['profile_minor_m']:.4f} m"
            f"  ratio {oval_facts['profile_ratio']:.3f}  ({args.aussie_profile})"
        )
        for accent in oval_facts["accents"]:
            print(f"  accent  {accent['material']}: {accent['colour']}, proud by {accent['proud_of_body']:.2f}x")
        print(f"round  {args.gaelic}")
        print(
            f"  drawn   diameter {round_facts['drawn_diameter_m']:.4f} m"
            f"  ratio {round_facts['drawn_ratio']:.3f}  ({round_facts['body_material']},"
            f" {round_facts['textures']} texture(s))"
        )
        print(f"  profile diameter {round_facts['expected_diameter_m']:.4f} m  (GAME_BALL_REST)")
        print(f"sliotar {args.sliotar}")
        print(
            f"  drawn   diameter {sliotar_facts['drawn_diameter_m']:.4f} m"
            f"  ratio {sliotar_facts['drawn_ratio']:.3f}  ({sliotar_facts['body_material']})"
        )
        seam = sliotar_facts["seam"]
        if seam:
            print(
                f"  seam    {seam['material']}: {seam['width_mm']:.1f} mm wide, proud by"
                f" {seam['proud_of_body']:.3f}x, {seam['pixels_at_3m']:.2f} px at 3 m,"
                f" {seam['pixels_at_10m']:.2f} px at 10 m (reads to {seam['reads_to_m']:.1f} m)"
            )
        else:
            print("  seam    none")
        print(
            f"  profile diameter {sliotar_facts['expected_diameter_m']:.4f} m  (GAME_BALL_REST, Hurling_3d)"
        )
        if violations:
            for violation in violations:
                print(f"FAIL {violation}")
        else:
            print("OK     every check passed")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
