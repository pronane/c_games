#!/usr/bin/env python3
"""Generate tiny synthetic analyzer fixtures; not gameplay calibration evidence."""
from __future__ import annotations

from copy import deepcopy
import json
import math
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent / "fixtures"
COMMIT = "a" * 40
TICKS = [1, 31, 61, 91, 121]
PHASES = ["live", "loose", "live", "restart", "live"]
POSSESSION = [("0-1", 0), (None, None), ("1-1", 1), ("1-1", 1), ("1-1", 1)]
ACTIVE_IDS = ("0-0", "0-1", "0-2", "0-3", "1-0", "1-1", "1-2", "1-3")
POSITIONS = {
    "0-0": (0, 1, "Full back", 20.0, 10.0),
    "0-1": (0, 8, "Midfielder", 80.0, 42.0),
    "0-2": (0, 9, "Midfielder", 90.0, 50.0),
    "0-3": (0, 12, "Full forward", 30.0, 70.0),
    "1-0": (1, 1, "Full back", 120.0, 75.0),
    "1-1": (1, 8, "Midfielder", 120.0, 42.0),
    "1-2": (1, 9, "Half forward", 40.0, 30.0),
    "1-3": (1, 12, "Midfielder", 110.0, 50.0),
}
# Complete the recorded 15-a-side rosters. These additional players are
# inactive bench/roster records, so partial-active shape accounting stays visible.
for team in (0, 1):
    for index in range(4, 15):
        pid = f"{team}-{index}"
        POSITIONS[pid] = (team, index + 1, "Roster reserve", 55.0 + index, 5.0 + index * 5.0)
SUPPORT = {"min_range": 4.5, "max_range": 42.0, "min_lane": 2.0, "min_space": 3.0}


def distance(a: dict[str, Any], b: dict[str, Any]) -> float:
    return math.hypot(a["x"] - b["x"], a["z"] - b["z"])


def segment_distance(p: dict[str, Any], a: dict[str, Any], b: dict[str, Any]) -> float:
    dx, dz = b["x"] - a["x"], b["z"] - a["z"]
    length2 = dx * dx + dz * dz
    if length2 <= 1e-12:
        return distance(p, a)
    t = max(0.0, min(1.0, ((p["x"] - a["x"]) * dx + (p["z"] - a["z"]) * dz) / length2))
    return math.hypot(p["x"] - (a["x"] + t * dx), p["z"] - (a["z"] + t * dz))


def intent_for(pid: str, index: int) -> str:
    phase = PHASES[index]
    if phase == "restart":
        return "hold_restart"
    if pid == "0-0":
        return "mark_goalside"
    if pid == "1-0":
        return "cover"
    if pid == "0-1" and index == 0:
        return "handpass"
    if pid == "1-1" and index in (2, 4):
        return "handpass"
    if pid == "0-2" and index == 0:
        return "support_close"
    if pid == "1-3" and index in (2, 4):
        return "support_close"
    if pid == "1-2" and index == 1:
        return "contest_loose"
    return "formation"


def owner_for(intent: str) -> str:
    return {
        "handpass": "carrier", "support_close": "support", "mark_goalside": "marking",
        "cover": "formation", "contest_loose": "chaser", "hold_restart": "restart",
        "formation": "formation",
    }[intent]


def observation(pid: str, intent: str, ball: dict[str, Any]) -> dict[str, Any]:
    team = POSITIONS[pid][0]
    x, z = POSITIONS[pid][3], POSITIONS[pid][4]
    result: dict[str, Any] = {
        "target_status": "observed", "target": {"x": x, "z": z}, "aim": None,
        "assignment_status": "not_applicable", "target_player": None,
    }
    if intent == "hold_restart":
        result.update(target_status="not_applicable", target=None)
    elif intent == "contest_loose":
        result["target"] = {"x": ball["x"], "z": ball["z"]}
    elif intent == "mark_goalside":
        result["target"] = {"x": x, "z": POSITIONS["1-2"][4]}
        result.update(assignment_status="observed", target_player={"team": 1, "id": "1-2"})
    elif intent == "handpass":
        mate = "0-2" if team == 0 else "1-3"
        result["target"] = {"x": POSITIONS[mate][3], "z": POSITIONS[mate][4]}
        result.update(assignment_status="observed", target_player={"team": team, "id": mate})
    return result


def base_player(pid: str, tick: int, intent: str, ball: dict[str, Any]) -> dict[str, Any]:
    team, number, role, x, z = POSITIONS[pid]
    return {
        "id": pid, "team": team, "number": number, "role": role,
        "active": pid in ACTIVE_IDS,
        "x": x, "z": z, "vx": 0.0, "vz": 0.0,
        "velocity_source": "sampled_authoritative_position_delta",
        "velocity_window_ticks": tick if tick == 1 else 30,
        "has_possession": False, "intent": intent,
        "reason": "synthetic analyzer fixture; not gameplay evidence",
        "decision_tick": tick, "decision_age_ticks": 0,
        **observation(pid, intent, ball),
        "movement_owners": [owner_for(intent)] if pid in ACTIVE_IDS else [],
        "decision_count": 1 if pid in ACTIVE_IDS else 0,
        "duplicate_decision_observations": 0,
        "physics_owners": [],
    }


def add_derived(players: list[dict[str, Any]], carrier_id: str | None) -> None:
    by_id = {player["id"]: player for player in players}
    active = [player for player in players if player["active"]]
    for player in players:
        opponents = [other for other in active if other["team"] != player["team"]]
        nearest = min(opponents, key=lambda other: (distance(player, other), other["id"]))
        nearest_distance = distance(player, nearest)
        player["nearest_opponent"] = {
            "team": nearest["team"], "id": nearest["id"], "distance_m": nearest_distance,
        }
        player["pressure"] = {
            "nearest_opponent_m": nearest_distance,
            "opponents_within_5m": sum(distance(player, other) <= 5.0 for other in opponents),
            "opponents_within_10m": sum(distance(player, other) <= 10.0 for other in opponents),
        }
        player["support_options_status"] = "observed" if player["id"] == carrier_id else "not_applicable"
        player["support_options"] = []
        if player["id"] != carrier_id:
            continue
        for mate in active:
            if mate["id"] == carrier_id or mate["team"] != player["team"]:
                continue
            d = distance(player, mate)
            lane = min(segment_distance(opponent, player, mate) for opponent in opponents)
            space = min(distance(opponent, mate) for opponent in opponents)
            player["support_options"].append({
                "team": mate["team"], "id": mate["id"], "distance_m": d,
                "lane_clearance_m": lane, "receiver_space_m": space,
                "useful": (SUPPORT["min_range"] <= d <= SUPPORT["max_range"]
                           and lane >= SUPPORT["min_lane"] and space >= SUPPORT["min_space"]),
            })
        assert carrier_id in by_id


def make_records() -> list[dict[str, Any]]:
    header = {
        "schema": "arena-match-telemetry-v1", "sport": "gaelic",
        "scenario": "synthetic-positive", "ruleset": "SYNTHETIC_ANALYZER_TEST",
        "seed": 1, "ticks": 121, "tick_hz": 30, "sample_hz": 1.0,
        "expected_active_players": 30, "expected_roster_players": 30,
        "velocity_source": "sampled_authoritative_position_delta",
        "intent_source": "synthetic_fixture_not_gameplay_evidence",
        "geometry_source": "recorded_positions", "source_commit": COMMIT,
        "configuration": {
            "sample_every_ticks": 30, "scenario_preset": "synthetic-positive",
            "input_script": "synthetic-fixture-v1", "cpu_vs_cpu": True,
            "platform": {"os": "synthetic", "arch": "synthetic"},
            "tool": {"name": "generate_fixtures.py", "version": "1"},
            "provenance": {
                "source_commit": COMMIT, "worktree_dirty": False,
                "worktree_verified_clean": True, "diagnostic_only": False,
            },
        },
        "ownership_audit": {
            "schema": "arena-tactical-ownership-audit-v1",
            "coverage": "all_simulation_ticks",
            "ticks_evaluated": 121,
            "evaluated_player_ticks": len(ACTIVE_IDS) * 121,
            "missing_owner_samples": 0,
            "multiple_owner_samples": 0,
            "multiple_decision_samples": 0,
            "decision_multiplicity_status": "measured",
            "violations": [],
            "violation_examples_truncated": False,
        },
    }
    records = [header]
    previous_phase = "initial"
    previous_possession: str | None = None
    for index, tick in enumerate(TICKS):
        carrier_id, possession_team = POSSESSION[index]
        ball = {
            "x": 50.0 if index == 1 else POSITIONS[carrier_id][3],
            "y": 1.0, "z": 40.0 if index == 1 else POSITIONS[carrier_id][4],
            "vx": 0.0, "vy": 0.0, "vz": 0.0,
            "possession_team": possession_team, "possession_player": carrier_id,
            "in_flight": index == 1,
        }
        players = [base_player(pid, tick, intent_for(pid, index), ball) for pid in POSITIONS]
        for player in players:
            player["has_possession"] = player["id"] == carrier_id
        add_derived(players, carrier_id)
        phase_changed = PHASES[index] != previous_phase
        possession_changed = carrier_id != previous_possession
        transitions = (["phase"] if phase_changed else []) + (["possession"] if possession_changed else [])
        records.append({
            "type": "sample", "tick": tick, "time_seconds": tick / 30.0,
            "phase": PHASES[index],
            "transition_phase": ("phase_and_possession_change" if len(transitions) == 2
                                 else f"{transitions[0]}_change" if transitions else "steady"),
            "transition_types": transitions, "previous_phase": previous_phase,
            "previous_possession_player": previous_possession,
            "event": "none", "ball": ball, "players": players,
        })
        previous_phase = PHASES[index]
        previous_possession = carrier_id
    return records


def write(name: str, records: list[dict[str, Any]]) -> None:
    path = ROOT / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("".join(json.dumps(record, separators=(",", ":"), allow_nan=False) + "\n"
                            for record in records))


def main() -> None:
    positive = make_records()
    write("positive/synthetic-valid.jsonl", positive)

    disabled = deepcopy(positive)
    disabled[0]["configuration"]["observations_enabled"] = False
    disabled[0]["ownership_audit"] = {
        "schema": "arena-tactical-ownership-audit-v1",
        "coverage": "observations_disabled",
        "ticks_evaluated": 0,
        "evaluated_player_ticks": 0,
        "missing_owner_samples": 0,
        "early_return_owner_samples": 0,
        "pending_observation_samples": 0,
        "invalid_observation_status_samples": 0,
        "multiple_owner_samples": 0,
        "multiple_decision_samples": None,
        "decision_multiplicity_status": "not_measured",
        "duplicate_decision_observations": 0,
        "violations": [],
        "violation_examples_truncated": False,
    }
    for frame in disabled[1:]:
        for player in frame["players"]:
            active = player["active"]
            player.update({
                "intent": "unknown" if active else "off_field",
                "reason": ("tactical observations disabled" if active
                           else "authoritative inactive player state"),
                "decision_tick": 0 if active else frame["tick"],
                "decision_age_ticks": 0,
                "target_status": "missing" if active else "not_applicable",
                "target": None, "aim": None,
                "assignment_status": "missing" if active else "not_applicable",
                "target_player": None, "movement_owners": [], "physics_owners": [],
                "decision_count": 0, "duplicate_decision_observations": 0,
                "movement_observation_status": "disabled" if active else "not_applicable",
                "movement_observation_reason": ("tactical observations disabled" if active
                                                else "authoritative inactive player state"),
            })
            player.pop("physics_observations", None)
    write("negative/disabled-observations.jsonl", disabled)

    disabled_count_lie = deepcopy(disabled)
    disabled_count_lie[0]["ownership_audit"]["ticks_evaluated"] = disabled[0]["ticks"]
    write("negative/disabled-audit-count-lie.jsonl", disabled_count_lie)

    disabled_config_lie = deepcopy(disabled)
    disabled_config_lie[0]["configuration"]["observations_enabled"] = True
    write("negative/disabled-config-lie.jsonl", disabled_config_lie)

    disabled_stale_player = deepcopy(disabled)
    stale = disabled_stale_player[3]["players"][0]
    stale.update({
        "intent": "formation", "decision_tick": disabled_stale_player[3]["tick"],
        "target_status": "observed", "target": {"x": stale["x"], "z": stale["z"]},
        "assignment_status": "not_applicable", "movement_owners": ["formation"],
        "decision_count": 1,
    })
    write("negative/disabled-stale-player.jsonl", disabled_stale_player)

    multiple = deepcopy(positive)
    multiple[3]["players"][0]["movement_owners"] = ["marking", "formation"]
    multiple[3]["players"][0]["decision_count"] = 2
    multiple[0]["ownership_audit"].update({
        "multiple_owner_samples": 1, "multiple_decision_samples": 1,
        "violations": [
            {"tick": 61, "player_id": "0-0", "kind": "multiple_owners",
             "owners": ["marking", "formation"]},
            {"tick": 61, "player_id": "0-0", "kind": "multiple_decisions",
             "owners": ["marking", "formation"]},
        ],
    })
    write("negative/multiple-owners.jsonl", multiple)

    between_samples = deepcopy(positive)
    between_samples[0]["ownership_audit"].update({
        "multiple_owner_samples": 1,
        "violations": [{"tick": 17, "player_id": "0-0", "kind": "multiple_owners",
                        "owners": ["carrier", "restart"]}],
    })
    write("negative/between-sample-owner-conflict.jsonl", between_samples)

    between_decisions = deepcopy(positive)
    between_decisions[0]["ownership_audit"].update({
        "multiple_decision_samples": 1,
        "violations": [{"tick": 17, "player_id": "0-0", "kind": "multiple_decisions",
                        "owners": ["carrier"]}],
    })
    write("negative/between-sample-decision-conflict.jsonl", between_decisions)

    unmeasured_multiplicity = deepcopy(positive)
    unmeasured_multiplicity[0]["ownership_audit"].update({
        "multiple_decision_samples": None, "decision_multiplicity_status": "not_measured",
    })
    write("negative/unmeasured-decision-multiplicity.jsonl", unmeasured_multiplicity)

    missing_audit = deepcopy(positive)
    del missing_audit[0]["ownership_audit"]
    write("negative/missing-ownership-audit.jsonl", missing_audit)

    physics_only = deepcopy(positive)
    player = physics_only[3]["players"][0]
    player["movement_owners"] = []
    player["decision_count"] = 0
    player["physics_owners"] = ["contact"]
    player["physics_observations"] = [{"owner": "contact", "reason": "synthetic contact", "tick": 61}]
    physics_only[0]["ownership_audit"].update({
        "missing_owner_samples": 1,
        "violations": [{"tick": 61, "player_id": "0-0", "kind": "missing_owner", "owners": []}],
    })
    write("negative/physics-only-owner.jsonl", physics_only)

    missing_target = deepcopy(positive)
    missing_target[3]["players"][2]["target"] = None
    write("negative/missing-target.jsonl", missing_target)

    broken_geometry = deepcopy(positive)
    broken_geometry[3]["players"][0]["nearest_opponent"]["distance_m"] += 5.0
    write("negative/broken-geometry.jsonl", broken_geometry)

    malformed_reference = deepcopy(positive)
    malformed_reference[3]["players"][0]["target_player"] = {"team": 1, "id": "not-on-roster"}
    write("negative/malformed-reference.jsonl", malformed_reference)

    wrong_commit = deepcopy(positive)
    wrong_commit[0]["source_commit"] = "b" * 40
    write("negative/wrong-commit.jsonl", wrong_commit)

    wrong_preset = deepcopy(positive)
    wrong_preset[0]["configuration"]["scenario_preset"] = "different-preset"
    write("negative/wrong-preset.jsonl", wrong_preset)

    bad_provenance = deepcopy(positive)
    bad_provenance[0]["configuration"]["provenance"].update({
        "worktree_dirty": True, "worktree_verified_clean": True, "diagnostic_only": False,
    })
    write("negative/inconsistent-provenance.jsonl", bad_provenance)

    write("negative/insufficient-samples.jsonl", deepcopy(positive[:-1]))

    invalid_value = deepcopy(positive)
    invalid_value[3]["players"][0]["x"] = "not-a-number"
    write("negative/invalid-value.jsonl", invalid_value)

    no_contest = deepcopy(positive)
    for player in no_contest[2]["players"]:
        if player["intent"] == "contest_loose":
            player["intent"] = "formation"
            player["reason"] = "synthetic no-contest mutation"
            player["movement_owners"] = ["formation"]
            player["target_status"] = "observed"
            player["target"] = {"x": player["x"], "z": player["z"]}
            player["assignment_status"] = "not_applicable"
            player["target_player"] = None
    write("negative/no-contest-evidence.jsonl", no_contest)

    manifest = {
        "schema": "synthetic-analyzer-fixtures-v1",
        "warning": "Arithmetic/schema fixtures only; not reviewed gameplay, threshold calibration, video, or authenticity evidence.",
        "fixtures": {
            "positive/synthetic-valid.jsonl": "valid full-roster schema/derived geometry; partial-active shape and absent external evidence remain incomplete",
            "negative/multiple-owners.jsonl": "sampled movement_ownership hard failure",
            "negative/between-sample-owner-conflict.jsonl": "all-tick audit hard failure despite clean sampled owner arrays",
            "negative/between-sample-decision-conflict.jsonl": "same-owner multiple decisions fail when multiplicity is measured",
            "negative/unmeasured-decision-multiplicity.jsonl": "unmeasured same-owner multiplicity keeps the hard gate incomplete",
            "negative/missing-ownership-audit.jsonl": "missing all-tick evidence fails closed",
            "negative/physics-only-owner.jsonl": "physics owner cannot substitute for tactical owner",
            "negative/missing-target.jsonl": "telemetry schema hard failure",
            "negative/broken-geometry.jsonl": "independent derived-geometry hard failure",
            "negative/malformed-reference.jsonl": "unresolvable assignment reference fails closed",
            "negative/wrong-commit.jsonl": "commit/provenance mismatch; CLI exact-commit check also rejects it",
            "negative/wrong-preset.jsonl": "rejected when the analyzer is given the synthetic-positive preset requirement",
            "negative/inconsistent-provenance.jsonl": "dirty/unverified/non-diagnostic flags fail closed",
            "negative/insufficient-samples.jsonl": "incomplete configured tick sequence fails closed",
            "negative/invalid-value.jsonl": "invalid numeric evidence produces a readable failure, not a metric crash",
            "negative/no-contest-evidence.jsonl": "contest_disposal unmeasurable; approved calibration still incomplete",
        },
    }
    (ROOT / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
