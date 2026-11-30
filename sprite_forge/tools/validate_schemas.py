#!/usr/bin/env python3
"""Validate Sprite Forge schemas, game packs, and budget definitions (#415)."""
from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Any

SF_ROOT = Path(__file__).resolve().parents[1]
SCHEMAS_DIR = SF_ROOT / "schemas"


def _check_type(val: Any, expected: str) -> bool:
    if expected == "object":
        return isinstance(val, dict)
    if expected == "array":
        return isinstance(val, list)
    if expected == "string":
        return isinstance(val, str)
    if expected == "integer":
        return isinstance(val, int) and not isinstance(val, bool)
    if expected == "number":
        return isinstance(val, (int, float)) and not isinstance(val, bool)
    if expected == "boolean":
        return isinstance(val, bool)
    return True


def validate_against_schema(data: Any, schema: dict[str, Any], path: str = "$") -> list[str]:
    errs: list[str] = []
    if "type" in schema and not _check_type(data, schema["type"]):
        return [f"{path}: expected {schema['type']}, got {type(data).__name__}"]
    if "const" in schema and data != schema["const"]:
        errs.append(f"{path}: expected const {schema['const']!r}, got {data!r}")
    if isinstance(data, str) and "minLength" in schema and len(data) < int(schema["minLength"]):
        errs.append(f"{path}: string shorter than {schema['minLength']}")
    if isinstance(data, (int, float)) and not isinstance(data, bool):
        if "minimum" in schema and data < schema["minimum"]:
            errs.append(f"{path}: {data} < minimum {schema['minimum']}")
        if "exclusiveMinimum" in schema and data <= schema["exclusiveMinimum"]:
            errs.append(f"{path}: {data} <= exclusiveMinimum {schema['exclusiveMinimum']}")
    if isinstance(data, list):
        if "minItems" in schema and len(data) < int(schema["minItems"]):
            errs.append(f"{path}: len {len(data)} < minItems {schema['minItems']}")
        if "maxItems" in schema and len(data) > int(schema["maxItems"]):
            errs.append(f"{path}: len {len(data)} > maxItems {schema['maxItems']}")
        item_schema = schema.get("items")
        if isinstance(item_schema, dict):
            for idx, item in enumerate(data):
                errs.extend(validate_against_schema(item, item_schema, f"{path}[{idx}]"))
    if isinstance(data, dict):
        for req in schema.get("required") or []:
            if req not in data:
                errs.append(f"{path}: missing required key {req!r}")
        props = schema.get("properties") or {}
        for k, sub in props.items():
            if k in data and isinstance(sub, dict):
                errs.extend(validate_against_schema(data[k], sub, f"{path}.{k}"))
    return errs


def main() -> int:
    schema_files = sorted(SCHEMAS_DIR.glob("*.schema.json"))
    assert schema_files, "No schema files found in sprite_forge/schemas/"
    for sf in schema_files:
        sc = json.loads(sf.read_text(encoding="utf-8"))
        assert "schema_version" in sc, f"{sf.name} missing schema_version"

    pack_schema = json.loads((SCHEMAS_DIR / "game_pack.schema.json").read_text(encoding="utf-8"))
    pack_files = sorted((SF_ROOT / "game_packs").glob("*.json"))
    assert pack_files, "No game_packs/*.json found"

    all_errors: list[str] = []
    for pf in pack_files:
        data = json.loads(pf.read_text(encoding="utf-8"))
        errs = validate_against_schema(data, pack_schema, pf.name)
        all_errors.extend(errs)

    budgets = json.loads((SCHEMAS_DIR / "asset_budgets.json").read_text(encoding="utf-8"))
    assert budgets.get("schema_version") == "1.0.0"
    for tier in ("web", "desktop", "mobile"):
        assert tier in budgets["tiers"], f"Missing budget tier {tier}"

    if all_errors:
        for e in all_errors[:25]:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1

    print(f"Validated {len(schema_files)} schemas and {len(pack_files)} game packs.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
