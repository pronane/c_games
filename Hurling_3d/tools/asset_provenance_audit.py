#!/usr/bin/env python3
"""Check the checked-in Hurling 3D visual-asset inventory and file hashes.

Use --refresh only after an intentional asset change; it updates hashes while
preserving manually reviewed provenance fields and refuses to invent entries.
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "ASSET_PROVENANCE.json"
VISUAL_SUFFIXES = {".glb", ".png", ".jpg", ".jpeg"}


def expected_assets():
    found = set()
    assets_dir = ROOT / "assets"
    for path in assets_dir.rglob("*"):
        if path.is_file() and path.suffix.lower() in VISUAL_SUFFIXES:
            found.add(path.relative_to(ROOT).as_posix())
    for path in ROOT.glob("*.jpg"):
        found.add(path.relative_to(ROOT).as_posix())
    for path in ROOT.glob("*.jpeg"):
        found.add(path.relative_to(ROOT).as_posix())
    return found


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def load_manifest():
    try:
        document = json.loads(MANIFEST.read_text(encoding="utf-8"))
        records = document["assets"]
        if not isinstance(records, list):
            raise ValueError("'assets' must be a list")
        return document, records
    except (OSError, json.JSONDecodeError, KeyError, TypeError, ValueError) as error:
        raise SystemExit(f"asset provenance manifest invalid: {error}")


def refresh():
    document, records = load_manifest()
    by_path = {record.get("path"): record for record in records}
    expected = expected_assets()
    missing = sorted(expected - set(by_path))
    stale = sorted(set(by_path) - expected)
    if missing or stale:
        if missing:
            print("unregistered visual assets (add a provenance record before refreshing):")
            print("\n".join(f"  {path}" for path in missing))
        if stale:
            print("manifest paths not found in the visual-asset inventory:")
            print("\n".join(f"  {path}" for path in stale))
        return 1
    for path, record in by_path.items():
        record["sha256"] = sha256(ROOT / path)
    document["assets"] = sorted(records, key=lambda item: item["path"])
    MANIFEST.write_text(json.dumps(document, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"refreshed hashes for {len(records)} documented visual assets")
    return 0


def check():
    document, records = load_manifest()
    if document.get("schema_version") != 1:
        print("unsupported asset provenance schema version", file=sys.stderr)
        return 1
    by_path = {}
    errors = []
    for record in records:
        path = record.get("path")
        if not isinstance(path, str) or path in by_path:
            errors.append(f"invalid or duplicate path: {path!r}")
            continue
        by_path[path] = record
        if record.get("provenance_status") not in {"generated_in_repo", "origin_unverified"}:
            errors.append(f"{path}: provenance_status must be explicit")
        if not record.get("rights_review"):
            errors.append(f"{path}: rights_review status is missing")
        target = (ROOT / path).resolve()
        if ROOT.resolve() not in target.parents:
            errors.append(f"{path}: path escapes repository")
            continue
        if not target.is_file():
            errors.append(f"{path}: file is missing")
        elif record.get("sha256") != sha256(target):
            errors.append(f"{path}: SHA-256 changed; inspect provenance then run --refresh")
    expected = expected_assets()
    for path in sorted(expected - set(by_path)):
        errors.append(f"{path}: visual asset lacks a provenance record")
    for path in sorted(set(by_path) - expected):
        errors.append(f"{path}: manifest record is outside the current visual-asset inventory")
    if errors:
        print("asset provenance audit failed:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1
    print(f"asset provenance inventory OK ({len(records)} files; rights status remains independently reviewable)")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--refresh", action="store_true", help="refresh hashes only for already-registered assets")
    args = parser.parse_args()
    return refresh() if args.refresh else check()


if __name__ == "__main__":
    raise SystemExit(main())
