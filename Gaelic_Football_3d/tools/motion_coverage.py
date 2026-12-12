#!/usr/bin/env python3
"""Inventory metadata coverage, not measured contact or motion quality (#692)."""
from __future__ import annotations

import json
import math
import struct
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parent


def glb_animations(path: Path) -> list[str]:
    """Read only the JSON chunk; do not load the model's binary mesh data."""
    with path.open("rb") as stream:
        header = stream.read(20)
        if len(header) != 20:
            raise ValueError("truncated GLB header")
        magic, version, total, length, chunk_type = struct.unpack("<4sIIII", header)
        if magic != b"glTF" or version != 2 or chunk_type != 0x4E4F534A or length > total - 20:
            raise ValueError("invalid GLB JSON header")
        data = stream.read(length)
        if len(data) != length:
            raise ValueError("truncated GLB JSON chunk")
    animations = json.loads(data).get("animations", [])
    names = [a.get("name") for a in animations]
    if any(not isinstance(n, str) or not n for n in names) or len(set(names)) != len(names):
        raise ValueError("animation names must be nonempty and unique")
    return names


def glb_name(clip_id: str) -> str:
    if clip_id == "mz_aussie_sprint":
        return "mz_sprint"
    return "mz_" + clip_id[len("mz_gaelic_"):] if clip_id.startswith("mz_gaelic_") else clip_id


def contact(value: object) -> float | None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    value = float(value)
    return value if math.isfinite(value) and 0 <= value <= 1 else None


def inventory(names: list[str], manifest: dict, meshy: dict) -> dict:
    """Keep sources separate: a missing contact is not necessarily an error."""
    by_name: dict[str, list[dict]] = {}
    for clip in manifest["clips"]:
        name = glb_name(clip["clip_id"])
        by_name.setdefault(name, []).append(clip)
    meshy_clips = meshy["clips"]
    rows = []
    for name in sorted(names):
        entries = by_name.get(name, [])
        rows.append({
            "glb_clip": name,
            "manifest": [{"clip_id": c["clip_id"], "root_motion": c.get("root_motion"),
                          "trajectory_samples": len((c.get("root_trajectory") or {}).get("samples") or []),
                          "ball_contact_frac": contact((c.get("events") or {}).get("ball_contact_frac"))}
                         for c in entries],
            "meshy_record": name in meshy_clips,
            "meshy_contact_frac": contact(meshy_clips.get(name, {}).get("contact_frac")),
        })
    name_set = set(names)
    missing_glb = sorted(c["clip_id"] for c in manifest["clips"] if glb_name(c["clip_id"]) not in name_set)
    return {"scope": "GLB animation names and metadata presence only; not contact or trajectory accuracy",
            "glb_count": len(names), "clips": rows, "manifest_clip_ids_not_in_glb": missing_glb,
            "meshy_clip_names_not_in_glb": sorted(set(meshy_clips) - name_set)}


def main() -> None:
    model = glb_animations(GAME / "assets/models/gaelic_player.glb")
    manifest = json.loads((REPO / "shared/arena_motion/manifests/gaelic.manifest.json").read_text(encoding="utf-8"))
    meshy = json.loads((GAME / "assets/models/meshy_clips.json").read_text(encoding="utf-8"))
    print(json.dumps(inventory(model, manifest, meshy), indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
