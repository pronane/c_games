#!/usr/bin/env python3
"""Store every JPEG texture inside a GLB as PNG, so any raylib build can load it.

raylib 5.5 decodes JPEG by default; raylib 6.x turned SUPPORT_FILEFORMAT_JPG off. On such a
build a JPEG texture silently falls back to the 1x1 white default and every player gets plain
white skin. PNG is on by default in both.

A lossless 2048 px PNG of a skin is ~3.4 MB (nine of them blow the 12 MB image budget in
shared/arena_motion/budget_targets.json), so each one is resized to --size and written as an
indexed PNG. Texels no triangle samples (torso and feet are culled under the kit) are flattened
first, so the palette and the bytes go to the skin that shows. Geometry, animation and the
images that are already PNG are copied byte for byte.

    python3 tools/glb_skin_png.py                 # rewrite the shipped squad GLB in place
    python3 tools/glb_skin_png.py --check         # exit 1 if any embedded image is not PNG

Run it again after rebuilding the squad with aussies_rules_3d/tools/build_aaa_players.py,
which writes JPEG skins. It also refreshes the hashes in the .motion.json beside the GLB;
shared/arena_motion/runtime_inventory.json pins the same hash and must be updated with it.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import struct
import sys
from pathlib import Path

GLB = Path(__file__).resolve().parents[1] / "assets" / "models" / "gaelic_player.glb"
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
JPEG_MAGIC = b"\xff\xd8\xff"


def read_glb(path: Path) -> tuple[dict, bytes]:
    data = path.read_bytes()
    magic, version, length = struct.unpack_from("<4sII", data)
    if magic != b"glTF" or version != 2 or length != len(data):
        raise ValueError(f"{path}: not a complete GLB 2.0 file")
    size, kind = struct.unpack_from("<I4s", data, 12)
    if kind != b"JSON":
        raise ValueError(f"{path}: first chunk is not JSON")
    bsize, bkind = struct.unpack_from("<I4s", data, 20 + size)
    if bkind != b"BIN\0":
        raise ValueError(f"{path}: second chunk is not BIN")
    return json.loads(data[20:20 + size]), data[28 + size:28 + size + bsize]


def view_bytes(doc: dict, blob: bytes, index: int) -> bytes:
    view = doc["bufferViews"][index]
    start = view.get("byteOffset", 0)
    return blob[start:start + view["byteLength"]]


def not_png(doc: dict, blob: bytes) -> list[str]:
    """Names of the images whose bytes or declared type are not PNG."""
    bad = []
    for i, image in enumerate(doc.get("images", [])):
        raw = view_bytes(doc, blob, image["bufferView"]) if "bufferView" in image else b""
        if image.get("mimeType") != "image/png" or not raw.startswith(PNG_MAGIC):
            bad.append(image.get("name") or f"image {i}")
    return bad


def _array(doc: dict, blob: bytes, index: int):
    import numpy as np
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    comps = {"SCALAR": 1, "VEC2": 2}[acc["type"]]
    dtype = np.dtype({5126: "<f4", 5123: "<u2", 5125: "<u4"}[acc["componentType"]])
    if view.get("byteStride", dtype.itemsize * comps) != dtype.itemsize * comps:
        raise ValueError(f"accessor {index}: interleaved data is not supported")
    return np.frombuffer(blob, dtype, acc["count"] * comps,
                         view.get("byteOffset", 0) + acc.get("byteOffset", 0)).reshape(-1, comps)


def used_texels(doc: dict, blob: bytes, image: int, size: tuple[int, int]):
    """Mask of the texels the meshes sample from `image`, grown by 16 px for mip-map bleed."""
    from PIL import Image, ImageDraw, ImageFilter
    mask = Image.new("L", size)
    draw = ImageDraw.Draw(mask)
    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            slot = doc["materials"][prim["material"]].get("pbrMetallicRoughness", {}).get("baseColorTexture")
            if not slot or doc["textures"][slot["index"]]["source"] != image:
                continue
            uv = _array(doc, blob, prim["attributes"][f"TEXCOORD_{slot.get('texCoord', 0)}"])
            if uv.min() < 0 or uv.max() > 1:
                raise ValueError(f"mesh {mesh.get('name')!r}: UVs leave the 0..1 square")
            for tri in uv[_array(doc, blob, prim["indices"]).reshape(-1, 3)] * size:
                draw.polygon([tuple(p) for p in tri], fill=255, outline=255)
    return mask.filter(ImageFilter.MaxFilter(33))


def to_png(raw: bytes, size: int, colours: int, used=None) -> bytes:
    from PIL import Image, ImageStat
    im = Image.open(io.BytesIO(raw)).convert("RGB")
    if used is not None:
        flat = Image.new("RGB", im.size, tuple(round(v) for v in ImageStat.Stat(im, used).mean))
        im = Image.composite(im, flat, used)
    if max(im.size) > size:
        scale = size / max(im.size)
        im = im.resize((round(im.width * scale), round(im.height * scale)), Image.Resampling.LANCZOS)
    # No dithering: it adds noise that PNG cannot compress and that shimmers under mip-mapping.
    im = im.quantize(colours, method=Image.Quantize.MEDIANCUT, kmeans=2, dither=Image.Dither.NONE)
    out = io.BytesIO()
    im.save(out, "PNG", optimize=True)
    return out.getvalue()


def repin_sidecar(sidecar: Path, glb_sha256: str) -> None:
    """Record the new GLB hash, and the content hash the game checks before it trusts the file."""
    payload = json.loads(sidecar.read_text(encoding="utf-8"))
    payload.pop("content_sha256")
    payload["provenance"]["source_sha256"] = glb_sha256
    body = json.dumps(payload, sort_keys=True, separators=(",", ":"))
    payload["content_sha256"] = hashlib.sha256(body.encode("utf-8")).hexdigest()
    sidecar.write_text(json.dumps(payload, indent=1, sort_keys=True), encoding="utf-8", newline="\n")


def jpeg_size(raw: bytes) -> tuple[int, int]:
    from PIL import Image
    return Image.open(io.BytesIO(raw)).size


def convert(path: Path, size: int, colours: int) -> int:
    doc, blob = read_glb(path)
    replaced = {}
    for index, image in enumerate(doc.get("images", [])):
        if "bufferView" not in image:
            raise ValueError(f"{path}: image {image.get('name')!r} is not embedded")
        raw = view_bytes(doc, blob, image["bufferView"])
        if raw.startswith(JPEG_MAGIC):
            replaced[image["bufferView"]] = to_png(raw, size, colours,
                                                   used_texels(doc, blob, index, jpeg_size(raw)))
            image["mimeType"] = "image/png"
            print(f"  {image.get('name')}: {len(raw)} -> {len(replaced[image['bufferView']])} bytes")
    if not replaced:
        print("nothing to convert")
        return 0
    out = bytearray()
    for i, view in enumerate(doc["bufferViews"]):
        data = replaced.get(i) or view_bytes(doc, blob, i)
        view["byteOffset"], view["byteLength"] = len(out), len(data)
        out += data
        out += b"\0" * (-len(out) % 4)
    doc["buffers"][0]["byteLength"] = len(out)
    js = json.dumps(doc, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    path.write_bytes(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(out)) + struct.pack("<I4s", len(js), b"JSON")
                     + js + struct.pack("<I4s", len(out), b"BIN\0") + out)
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    sidecar = path.with_suffix(".motion.json")
    if sidecar.is_file():
        repin_sidecar(sidecar, digest)
    print(f"{path.name}: {len(replaced)} images converted, {path.stat().st_size / 2**20:.2f} MiB, sha256 {digest}")
    return len(replaced)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("glb", nargs="?", type=Path, default=GLB)
    ap.add_argument("--size", type=int, default=1536, help="longest side of a converted texture")
    ap.add_argument("--colours", type=int, default=160, help="palette size of a converted texture")
    ap.add_argument("--check", action="store_true", help="only verify that every image is PNG")
    args = ap.parse_args()
    if args.check:
        bad = not_png(*read_glb(args.glb))
        if bad:
            print(f"{args.glb}: not PNG: {', '.join(bad)}", file=sys.stderr)
        return 1 if bad else 0
    convert(args.glb, args.size, args.colours)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
