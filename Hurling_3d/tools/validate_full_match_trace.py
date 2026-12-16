#!/usr/bin/env python3
"""Validate the deterministic Hurling full-match JSONL trace, not its visuals."""
import argparse
import json
import re
import sys
from pathlib import Path

HASH_RE = re.compile(r"^[0-9a-fA-F]{8}$")
EXPECTED_HZ = 60
EXPECTED_TICKS = 252_000
EXPECTED_MINUTES = 70


class TraceError(Exception):
    pass


def read_trace(path: Path) -> tuple[dict, list[dict], dict]:
    try:
        lines = [line for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    except OSError as exc:
        raise TraceError(f"cannot read trace {path}: {exc}") from exc
    if len(lines) != EXPECTED_MINUTES + 2:
        raise TraceError(f"expected {EXPECTED_MINUTES + 2} non-empty JSONL records, got {len(lines)}")
    try:
        records = [json.loads(line) for line in lines]
    except json.JSONDecodeError as exc:
        raise TraceError(f"invalid JSONL at line {exc.lineno}: {exc.msg}") from exc
    if not all(isinstance(record, dict) for record in records):
        raise TraceError("each JSONL record must be an object")
    return records[0], records[1:-1], records[-1]


def validate(path: Path) -> dict:
    header, checkpoints, final = read_trace(path)
    if header.get("schema") != "hurling-full-match-trace-v2":
        raise TraceError("unsupported trace schema; expected hurling-full-match-trace-v2")
    if header.get("tick_hz") != EXPECTED_HZ or header.get("ticks") != EXPECTED_TICKS:
        raise TraceError("trace does not describe the full 70-minute 60 Hz regulation simulation")
    if header.get("visual_review") != "required" or header.get("footage") != "not_captured":
        raise TraceError("simulation trace must explicitly keep visual review required and footage not captured")

    previous_score = None
    for expected, record in enumerate(checkpoints, start=1):
        if record.get("type") != "minute_checkpoint" or record.get("match_minute") != expected:
            raise TraceError(f"checkpoint {expected} is missing or out of order")
        expected_half = 1 if expected <= 35 else 2
        expected_minute = expected if expected <= 35 else expected - 35
        if record.get("half") != expected_half or record.get("minute") != expected_minute:
            raise TraceError(f"checkpoint {expected} has an invalid half/minute label")
        if not HASH_RE.fullmatch(str(record.get("state_hash", ""))):
            raise TraceError(f"checkpoint {expected} has an invalid state hash")
        score = record.get("score")
        if not isinstance(score, dict):
            raise TraceError(f"checkpoint {expected} has no score snapshot")
        for field in ("goals", "points"):
            values = score.get(field)
            if not isinstance(values, list) or len(values) != 2 or any(type(v) is not int or v < 0 for v in values):
                raise TraceError(f"checkpoint {expected} has invalid {field} score")
        if previous_score:
            for field in ("goals", "points"):
                if any(now < before for now, before in zip(score[field], previous_score[field])):
                    raise TraceError(f"checkpoint {expected} decreases the {field} score")
        previous_score = score

    if final.get("type") != "final" or final.get("simulation_gate") != "pass":
        raise TraceError("trace is missing a passing final simulation record")
    if final.get("human_visual_gate") != "pending":
        raise TraceError("automated trace cannot mark the human visual gate as passed")
    if not HASH_RE.fullmatch(str(final.get("final_hash", ""))):
        raise TraceError("final record has an invalid state hash")
    last = checkpoints[-1]
    if final["final_hash"] != last["state_hash"]:
        raise TraceError("final hash does not match the 70th-minute checkpoint")
    for field in ("goals", "points"):
        if final.get(field) != last["score"].get(field):
            raise TraceError(f"final {field} score does not match the last checkpoint")
    events = final.get("event_counts_by_enum_id")
    if not isinstance(events, list) or any(type(value) is not int or value < 0 for value in events):
        raise TraceError("final event counts must be a list of non-negative integers")

    return {
        "seed": header.get("seed"),
        "tick_hz": header["tick_hz"],
        "ticks": header["ticks"],
        "checkpoints": len(checkpoints),
        "final_hash": final["final_hash"],
        "goals": final["goals"],
        "points": final["points"],
        "human_visual_gate": final["human_visual_gate"],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    try:
        result = validate(args.trace)
    except TraceError as exc:
        print(f"full_match_trace: FAIL: {exc}", file=sys.stderr)
        return 2
    print("full_match_trace: OK " + json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
