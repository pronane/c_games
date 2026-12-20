"""Read and validate the shared match-telemetry JSONL schema.

The validator deliberately returns located errors instead of silently repairing
samples. Adapters must emit authoritative intent/target data; the analyzer never
infers an AI reason from a player's displacement.
"""

from __future__ import annotations

from dataclasses import dataclass
import json
import math
from pathlib import Path
import re
from typing import Any

from . import TELEMETRY_SCHEMA


MOVEMENT_OBSERVATION_STATUSES = frozenset({
    "pending", "recorded", "missing_after_full_tick",
    "not_reached_early_return", "disabled", "not_applicable",
})
OWNERSHIP_VIOLATION_COUNT_FIELDS = {
    "missing_owner": "missing_owner_samples",
    "owner_unmeasurable_early_return": "early_return_owner_samples",
    "pending_observation_status": "pending_observation_samples",
    "invalid_observation_status": "invalid_observation_status_samples",
    "multiple_owners": "multiple_owner_samples",
    "multiple_decisions": "multiple_decision_samples",
}


class TelemetryError(ValueError):
    """The trace container or JSONL encoding is invalid."""


@dataclass
class Trace:
    header: dict[str, Any]
    frames: list[dict[str, Any]]
    errors: list[dict[str, Any]]
    sha256: str


def _finite(value: Any) -> bool:
    return type(value) in (int, float) and math.isfinite(value)


def _error(errors: list[dict[str, Any]], message: str, *, tick: Any = None,
           player: Any = None, field: str | None = None) -> None:
    item: dict[str, Any] = {"message": message}
    if tick is not None:
        item["tick"] = tick
    if player is not None:
        item["player_id"] = player
    if field is not None:
        item["field"] = field
    errors.append(item)


def validate_ownership_audit(header: dict[str, Any], errors: list[dict[str, Any]]) -> None:
    """Require explicit all-tick coverage or an exact disabled/not-measured audit."""
    audit = header.get("ownership_audit")
    prefix = "ownership_audit"
    if not isinstance(audit, dict):
        _error(errors, "ownership_audit is required for every telemetry trace", field=prefix)
        return
    if audit.get("schema") != "arena-tactical-ownership-audit-v1":
        _error(errors, "unsupported ownership audit schema", field=f"{prefix}.schema")
    configuration = header.get("configuration", {})
    observations_disabled = (isinstance(configuration, dict)
                             and configuration.get("observations_enabled") is False)
    coverage = audit.get("coverage")
    if coverage not in ("all_simulation_ticks", "observations_disabled"):
        _error(errors, "ownership audit coverage must be all_simulation_ticks or observations_disabled",
               field=f"{prefix}.coverage")
        return
    if observations_disabled and coverage != "observations_disabled":
        _error(errors, "disabled observations cannot claim all-tick ownership coverage",
               field=f"{prefix}.coverage")
    elif not observations_disabled and coverage == "observations_disabled":
        _error(errors, "observations_disabled audit requires configuration.observations_enabled=false",
               field=f"{prefix}.coverage")
    if coverage == "observations_disabled":
        expected = {
            "ticks_evaluated": 0,
            "evaluated_player_ticks": 0,
            "missing_owner_samples": 0,
            "multiple_owner_samples": 0,
            "multiple_decision_samples": None,
            "decision_multiplicity_status": "not_measured",
            "duplicate_decision_observations": 0,
            "violations": [],
            "violation_examples_truncated": False,
        }
        for field, expected_value in expected.items():
            value = audit.get(field)
            valid = (value is None if expected_value is None else
                     type(value) is type(expected_value) and value == expected_value)
            if not valid:
                _error(errors, f"observations_disabled audit requires {field}={expected_value!r}",
                       field=f"{prefix}.{field}")
        for field in ("early_return_owner_samples", "pending_observation_samples",
                      "invalid_observation_status_samples"):
            if field in audit and (type(audit[field]) is not int or audit[field] != 0):
                _error(errors, f"observations_disabled audit requires {field}=0 when present",
                       field=f"{prefix}.{field}")
        return
    for field in ("ticks_evaluated", "evaluated_player_ticks", "missing_owner_samples",
                  "multiple_owner_samples"):
        if type(audit.get(field)) is not int or audit[field] < 0:
            _error(errors, f"{field} must be a non-negative integer", field=f"{prefix}.{field}")
    for field in ("early_return_owner_samples", "pending_observation_samples",
                  "invalid_observation_status_samples"):
        if field in audit and (type(audit[field]) is not int or audit[field] < 0):
            _error(errors, f"{field} must be a non-negative integer when present",
                   field=f"{prefix}.{field}")
    if (type(audit.get("ticks_evaluated")) is int and type(header.get("ticks")) is int
            and audit["ticks_evaluated"] != header["ticks"]):
        _error(errors, "ownership audit tick count differs from the configured simulation ticks",
               field=f"{prefix}.ticks_evaluated", tick=audit["ticks_evaluated"])
    multiplicity_status = audit.get("decision_multiplicity_status")
    multiplicity = audit.get("multiple_decision_samples")
    if multiplicity_status == "measured":
        if type(multiplicity) is not int or multiplicity < 0:
            _error(errors, "measured decision multiplicity requires a non-negative integer count",
                   field=f"{prefix}.multiple_decision_samples")
    elif multiplicity_status == "not_measured":
        if multiplicity is not None:
            _error(errors, "not_measured decision multiplicity must be null",
                   field=f"{prefix}.multiple_decision_samples")
    else:
        _error(errors, "decision_multiplicity_status must be measured or not_measured",
               field=f"{prefix}.decision_multiplicity_status")
    duplicate_decisions = audit.get("duplicate_decision_observations")
    if duplicate_decisions is not None and (type(duplicate_decisions) is not int or duplicate_decisions < 0):
        _error(errors, "duplicate_decision_observations must be a non-negative integer when present",
               field=f"{prefix}.duplicate_decision_observations")
    violations = audit.get("violations")
    if not isinstance(violations, list):
        _error(errors, "ownership audit violations must be an array", field=f"{prefix}.violations")
        return
    movement_owners = {"formation", "chaser", "support", "marking", "carrier", "restart",
                       "shared_ai", "human", "other_ai"}
    for violation in violations:
        if not isinstance(violation, dict):
            _error(errors, "ownership violation must be an object", field=f"{prefix}.violations")
            continue
        tick = violation.get("tick")
        if type(tick) is not int or tick <= 0 or (type(header.get("ticks")) is int and tick > header["ticks"]):
            _error(errors, "ownership violation tick is outside the simulation", field=f"{prefix}.violations.tick")
        if not isinstance(violation.get("player_id"), str) or not violation.get("player_id"):
            _error(errors, "ownership violation player_id must be a non-empty string",
                   field=f"{prefix}.violations.player_id")
        kind = violation.get("kind")
        if kind not in OWNERSHIP_VIOLATION_COUNT_FIELDS:
            _error(errors, "ownership violation kind is invalid", field=f"{prefix}.violations.kind")
        owners = violation.get("owners")
        if (not isinstance(owners, list)
                or any(not isinstance(owner, str) or owner not in movement_owners for owner in owners)
                or len(set(owners)) != len(owners)):
            _error(errors, "ownership violation owners must be unique schema-known names",
                   field=f"{prefix}.violations.owners")
        if "observation_status" in violation:
            status = violation["observation_status"]
            if status not in MOVEMENT_OBSERVATION_STATUSES or status in ("not_applicable", "disabled"):
                _error(errors, "ownership violation has an invalid active-player observation status",
                       field=f"{prefix}.violations.observation_status")
            expected_status = {
                "missing_owner": "missing_after_full_tick",
                "owner_unmeasurable_early_return": "not_reached_early_return",
                "pending_observation_status": "pending",
            }.get(kind)
            if expected_status is not None and status != expected_status:
                _error(errors, "ownership violation kind and observation status disagree",
                       field=f"{prefix}.violations.observation_status")
        if ("observation_reason" in violation
                and (not isinstance(violation["observation_reason"], str)
                     or not violation["observation_reason"].strip())):
            _error(errors, "ownership violation observation_reason must be a non-empty string",
                   field=f"{prefix}.violations.observation_reason")
    truncated = audit.get("violation_examples_truncated")
    if type(truncated) is not bool:
        _error(errors, "violation_examples_truncated must be boolean",
               field=f"{prefix}.violation_examples_truncated")
        return
    counts = [audit.get(field) for field in ("missing_owner_samples", "multiple_owner_samples")]
    counts.extend(audit.get(field, 0) for field in (
        "early_return_owner_samples", "pending_observation_samples",
        "invalid_observation_status_samples",
    ))
    if multiplicity_status == "measured" and type(multiplicity) is int:
        counts.append(multiplicity)
    if all(type(count) is int and count >= 0 for count in counts):
        total = sum(counts)
        if ((not truncated and len(violations) != total)
                or (truncated and len(violations) > total)):
            _error(errors, "ownership violation examples disagree with audit counts",
                   field=f"{prefix}.violations")
    for kind, field in OWNERSHIP_VIOLATION_COUNT_FIELDS.items():
        count = multiplicity if kind == "multiple_decisions" else audit.get(field, 0)
        if type(count) is not int or count < 0:
            continue
        examples = sum(isinstance(violation, dict) and violation.get("kind") == kind
                       for violation in violations)
        if ((not truncated and examples != count) or (truncated and examples > count)):
            _error(errors, f"{kind} examples disagree with {field}",
                   field=f"{prefix}.violations")
    if multiplicity_status == "not_measured" and any(
            isinstance(violation, dict) and violation.get("kind") == "multiple_decisions"
            for violation in violations):
        _error(errors, "not_measured decision multiplicity cannot contain decision violations",
               field=f"{prefix}.violations")


def validate_header(header: Any, errors: list[dict[str, Any]]) -> None:
    if not isinstance(header, dict):
        _error(errors, "header must be a JSON object")
        return
    if header.get("schema") != TELEMETRY_SCHEMA:
        _error(errors, f"unsupported schema; expected {TELEMETRY_SCHEMA}", field="schema")
    if header.get("sport") not in ("gaelic", "hurling", "aussie"):
        _error(errors, "sport must be gaelic, hurling or aussie", field="sport")
    for field in ("scenario", "ruleset", "velocity_source"):
        if not isinstance(header.get(field), str) or not header.get(field):
            _error(errors, f"{field} must be a non-empty string", field=field)
    for field in ("seed", "ticks", "expected_active_players", "expected_roster_players"):
        if type(header.get(field)) is not int or header.get(field) < 0:
            _error(errors, f"{field} must be a non-negative integer", field=field)
    if type(header.get("ticks")) is int and header["ticks"] <= 0:
        _error(errors, "ticks must be positive", field="ticks")
    if type(header.get("expected_active_players")) is int and header["expected_active_players"] <= 0:
        _error(errors, "expected_active_players must be positive", field="expected_active_players")
    if type(header.get("expected_roster_players")) is int and header["expected_roster_players"] <= 0:
        _error(errors, "expected_roster_players must be positive", field="expected_roster_players")
    if not isinstance(header.get("source_commit"), str) or not re.fullmatch(
            r"[0-9a-f]{40}", header.get("source_commit", "")):
        _error(errors, "source_commit must be an exact lowercase 40-character commit SHA",
               field="source_commit")
    for field in ("intent_source", "geometry_source"):
        if not isinstance(header.get(field), str) or not header.get(field):
            _error(errors, f"{field} must be a non-empty string", field=field)
    for field in ("tick_hz", "sample_hz"):
        if not _finite(header.get(field)) or header[field] <= 0:
            _error(errors, f"{field} must be finite and positive", field=field)
    configuration = header.get("configuration")
    if not isinstance(configuration, dict):
        _error(errors, "configuration must be an object", field="configuration")
    else:
        if (type(configuration.get("sample_every_ticks")) is not int
                or configuration["sample_every_ticks"] <= 0):
            _error(errors, "configuration.sample_every_ticks must be a positive integer",
                   field="configuration.sample_every_ticks")
        if ("observations_enabled" in configuration
                and type(configuration["observations_enabled"]) is not bool):
            _error(errors, "configuration.observations_enabled must be boolean when present",
                   field="configuration.observations_enabled")
    if isinstance(configuration, dict) and "provenance" in configuration and not isinstance(configuration["provenance"], dict):
        _error(errors, "configuration.provenance must be an object", field="configuration.provenance")
    validate_ownership_audit(header, errors)


def validate_player(player: Any, errors: list[dict[str, Any]], tick: Any, *,
                    observations_disabled: bool = False) -> None:
    if not isinstance(player, dict):
        _error(errors, "player must be an object", tick=tick)
        return
    pid = player.get("id", "<missing>")
    if not isinstance(pid, str) or not pid:
        _error(errors, "player id must be a non-empty string", tick=tick, player=pid, field="id")
    if player.get("team") not in (0, 1):
        _error(errors, "team must be 0 or 1", tick=tick, player=pid, field="team")
    if type(player.get("number")) is not int:
        _error(errors, "number must be an integer", tick=tick, player=pid, field="number")
    if not isinstance(player.get("role"), str) or not player.get("role"):
        _error(errors, "role must be a non-empty string", tick=tick, player=pid, field="role")
    if type(player.get("active")) is not bool:
        _error(errors, "active must be boolean", tick=tick, player=pid, field="active")
    for field in ("x", "z", "vx", "vz"):
        if not _finite(player.get(field)):
            _error(errors, f"{field} must be finite", tick=tick, player=pid, field=field)
    if type(player.get("has_possession")) is not bool:
        _error(errors, "has_possession must be boolean", tick=tick, player=pid, field="has_possession")
    intent = player.get("intent")
    active = player.get("active") is True
    if observations_disabled and active:
        if intent != "unknown":
            _error(errors, "disabled active-player observation must have intent=unknown",
                   tick=tick, player=pid, field="intent")
    elif (not isinstance(intent, str) or not intent.strip()
            or intent.strip().lower() in ("unknown", "missing")):
        _error(errors, "authoritative intent is missing", tick=tick, player=pid, field="intent")
    reason = player.get("reason")
    if not isinstance(reason, str) or not reason.strip():
        _error(errors, "reason must be a non-empty string or an explicit unknown reason",
               tick=tick, player=pid, field="reason")
    for field in ("decision_tick", "decision_age_ticks"):
        if type(player.get(field)) is not int or player[field] < 0:
            _error(errors, f"{field} must be a non-negative integer", tick=tick,
                   player=pid, field=field)
    if (type(tick) is int and type(player.get("decision_tick")) is int
            and type(player.get("decision_age_ticks")) is int
            and not (observations_disabled and active)):
        if player["decision_tick"] > tick or player["decision_age_ticks"] != tick - player["decision_tick"]:
            _error(errors, "decision age must equal sample tick minus decision tick", tick=tick,
                   player=pid, field="decision_age_ticks")
    target = player.get("target")
    aim = player.get("aim")
    for field, value in (("target", target), ("aim", aim)):
        if value is not None:
            if not isinstance(value, dict) or not _finite(value.get("x")) or not _finite(value.get("z")):
                _error(errors, f"{field} must be null or a finite {{x,z}} object",
                       tick=tick, player=pid, field=field)
    target_status = player.get("target_status")
    valid_target_statuses = ("observed", "direction_only", "not_applicable", "missing")
    if target_status not in valid_target_statuses:
        _error(errors, "target_status is required and must be observed, direction_only, not_applicable or missing",
               tick=tick, player=pid, field="target_status")
    if target_status == "observed" and target is None:
        _error(errors, "observed target is missing", tick=tick, player=pid, field="target")
    elif target_status == "direction_only" and aim is None:
        _error(errors, "direction-only aim is missing", tick=tick, player=pid, field="aim")
    elif target_status == "missing" and not (observations_disabled and active):
        _error(errors, "authoritative target is explicitly missing",
               tick=tick, player=pid, field="target")
    assignment = player.get("target_player")
    assignment_status = player.get("assignment_status")
    valid_assignment_statuses = ("observed", "not_applicable", "unavailable", "missing")
    if assignment_status not in valid_assignment_statuses:
        _error(errors, "assignment_status is required and must be observed, not_applicable, unavailable or missing",
               tick=tick, player=pid, field="assignment_status")
    if assignment is not None:
        if (not isinstance(assignment, dict) or assignment.get("team") not in (0, 1)
                or not isinstance(assignment.get("id"), str) or not assignment.get("id")):
            _error(errors, "target_player must be null or {team,id}",
                   tick=tick, player=pid, field="target_player")
    if assignment_status == "observed" and assignment is None:
        _error(errors, "observed assignment is missing", tick=tick, player=pid, field="target_player")
    if assignment_status in ("not_applicable", "unavailable", "missing") and assignment is not None:
        _error(errors, "assignment status and target_player disagree", tick=tick,
               player=pid, field="target_player")
    if not isinstance(player.get("velocity_source"), str) or not player.get("velocity_source"):
        _error(errors, "velocity_source must be a non-empty string", tick=tick,
               player=pid, field="velocity_source")
    if player.get("velocity_source") == "sampled_authoritative_position_delta":
        if type(player.get("velocity_window_ticks")) is not int or player.get("velocity_window_ticks", 0) <= 0:
            _error(errors, "sampled velocity requires a positive velocity_window_ticks", tick=tick,
                   player=pid, field="velocity_window_ticks")
    owner_vocabularies = {
        "movement_owners": {"formation", "chaser", "support", "marking", "carrier", "restart",
                            "shared_ai", "human", "other_ai"},
        "physics_owners": {"contact", "restart_placement", "discipline", "other_physics", "boundary_clamp"},
    }
    for field, vocabulary in owner_vocabularies.items():
        owners = player.get(field)
        if (not isinstance(owners, list)
                or any(not isinstance(owner, str) or owner not in vocabulary for owner in owners)
                or len(set(owners)) != len(owners)):
            _error(errors, f"{field} must be an array of unique schema-known owner names",
                   tick=tick, player=pid, field=field)
    decision_count = player.get("decision_count")
    duplicate_decisions = player.get("duplicate_decision_observations")
    if decision_count is not None:
        if type(decision_count) is not int or decision_count < 0:
            _error(errors, "decision_count must be a non-negative integer when present",
                   tick=tick, player=pid, field="decision_count")
        elif player.get("active") is True and isinstance(player.get("movement_owners"), list):
            owners = player["movement_owners"]
            if decision_count == 0 and owners:
                _error(errors, "positive movement owners require a positive decision_count",
                       tick=tick, player=pid, field="decision_count")
            elif decision_count > 0 and not owners:
                _error(errors, "positive decision_count requires a recorded movement owner",
                       tick=tick, player=pid, field="decision_count")
            elif len(owners) > decision_count:
                _error(errors, "movement owner count cannot exceed decision_count",
                       tick=tick, player=pid, field="decision_count")
    if duplicate_decisions is not None:
        if (type(duplicate_decisions) is not int or duplicate_decisions < 0
                or (type(decision_count) is int and duplicate_decisions > decision_count)):
            _error(errors, "duplicate_decision_observations must be non-negative and no greater than decision_count",
                   tick=tick, player=pid, field="duplicate_decision_observations")
    observation_status = player.get("movement_observation_status")
    if observation_status is not None:
        if observation_status not in MOVEMENT_OBSERVATION_STATUSES:
            _error(errors, "movement_observation_status is not schema-known",
                   tick=tick, player=pid, field="movement_observation_status")
        observation_reason = player.get("movement_observation_reason")
        if not isinstance(observation_reason, str) or not observation_reason.strip():
            _error(errors, "movement_observation_reason must be a non-empty string when status is present",
                   tick=tick, player=pid, field="movement_observation_reason")
        owners = player.get("movement_owners")
        if not active:
            if observation_status != "not_applicable":
                _error(errors, "inactive player observation status must be not_applicable",
                       tick=tick, player=pid, field="movement_observation_status")
        elif observation_status == "recorded":
            if type(decision_count) is not int or decision_count <= 0 or not owners:
                _error(errors, "recorded observation status requires decisions and a movement owner",
                       tick=tick, player=pid, field="movement_observation_status")
        elif observation_status in ("missing_after_full_tick", "not_reached_early_return"):
            if decision_count != 0 or owners:
                _error(errors, "ownerless observation status requires zero decisions and no movement owners",
                       tick=tick, player=pid, field="movement_observation_status")
        elif observation_status == "disabled" and not observations_disabled:
            _error(errors, "disabled observation status requires observations_enabled=false",
                   tick=tick, player=pid, field="movement_observation_status")
        elif observation_status == "not_applicable":
            _error(errors, "active player observation status cannot be not_applicable",
                   tick=tick, player=pid, field="movement_observation_status")
        if observations_disabled and active and observation_status != "disabled":
            _error(errors, "disabled observations require active-player status=disabled",
                   tick=tick, player=pid, field="movement_observation_status")
    if observations_disabled:
        expected = {
            "intent": "unknown" if active else "off_field",
            "decision_tick": 0 if active else tick,
            "decision_age_ticks": 0,
            "target_status": "missing" if active else "not_applicable",
            "target": None,
            "aim": None,
            "assignment_status": "missing" if active else "not_applicable",
            "target_player": None,
            "movement_owners": [],
            "physics_owners": [],
            "decision_count": 0,
            "duplicate_decision_observations": 0,
        }
        for field, expected_value in expected.items():
            value = player.get(field)
            valid = (value is None if expected_value is None else
                     type(value) is type(expected_value) and value == expected_value)
            if not valid:
                _error(errors, f"disabled observation requires {field}={expected_value!r}",
                       tick=tick, player=pid, field=field)
    observations = player.get("physics_observations")
    if observations is not None:
        valid_observations = isinstance(observations, list)
        observation_owners: set[str] = set()
        observation_identities: set[tuple[str, str, int]] = set()
        if valid_observations:
            for observation in observations:
                if (not isinstance(observation, dict)
                        or not isinstance(observation.get("owner"), str)
                        or observation.get("owner") not in owner_vocabularies["physics_owners"]
                        or not isinstance(observation.get("reason"), str) or not observation.get("reason")
                        or type(observation.get("tick")) is not int or observation["tick"] < 0
                        or (type(tick) is int and observation["tick"] > tick)):
                    valid_observations = False
                    continue
                identity = (observation["owner"], observation["reason"], observation["tick"])
                if identity in observation_identities:
                    valid_observations = False
                observation_identities.add(identity)
                observation_owners.add(observation["owner"])
        if not valid_observations:
            _error(errors, "physics_observations must contain unique {owner,reason,tick} records",
                   tick=tick, player=pid, field="physics_observations")
        elif (isinstance(player.get("physics_owners"), list)
              and all(isinstance(owner, str) for owner in player["physics_owners"])
              and observation_owners != set(player["physics_owners"])):
            _error(errors, "physics_owners must equal the unique physics_observations owners",
                   tick=tick, player=pid, field="physics_owners")
    _validate_geometry(player, errors, tick)


def _validate_geometry(player: dict[str, Any], errors: list[dict[str, Any]], tick: Any) -> None:
    """Validate required derived geometry without treating it as intent evidence."""
    pid = player.get("id", "<missing>")
    nearest = player.get("nearest_opponent")
    if "nearest_opponent" not in player:
        _error(errors, "nearest_opponent is required (null when no opponent exists)",
               tick=tick, player=pid, field="nearest_opponent")
    elif nearest is not None:
        if (not isinstance(nearest, dict) or nearest.get("team") not in (0, 1)
                or not isinstance(nearest.get("id"), str) or not nearest.get("id")
                or not _finite(nearest.get("distance_m")) or nearest["distance_m"] < 0):
            _error(errors, "nearest_opponent must be null or {team,id,distance_m}",
                   tick=tick, player=pid, field="nearest_opponent")
    pressure = player.get("pressure")
    if not isinstance(pressure, dict):
        _error(errors, "pressure must be an object", tick=tick, player=pid, field="pressure")
    else:
        distance = pressure.get("nearest_opponent_m")
        if "nearest_opponent_m" not in pressure or (
                distance is not None and (not _finite(distance) or distance < 0)):
            _error(errors, "pressure.nearest_opponent_m must be null or finite and non-negative",
                   tick=tick, player=pid, field="pressure.nearest_opponent_m")
        for field in ("opponents_within_5m", "opponents_within_10m"):
            if type(pressure.get(field)) is not int or pressure[field] < 0:
                _error(errors, f"pressure.{field} must be a non-negative integer",
                       tick=tick, player=pid, field=f"pressure.{field}")
    status = player.get("support_options_status")
    if status not in ("observed", "not_applicable", "unavailable", "missing"):
        _error(errors, "support_options_status is required and invalid", tick=tick,
               player=pid, field="support_options_status")
    options = player.get("support_options")
    if not isinstance(options, list):
        _error(errors, "support_options must be an array", tick=tick, player=pid,
               field="support_options")
        return
    if status in ("not_applicable", "unavailable", "missing") and options:
        _error(errors, "support option status and array disagree", tick=tick,
               player=pid, field="support_options")
    ids: set[str] = set()
    for option in options:
        if not isinstance(option, dict):
            _error(errors, "support option must be an object", tick=tick, player=pid,
                   field="support_options")
            continue
        oid = option.get("id")
        if (not isinstance(oid, str) or not oid or oid in ids
                or option.get("team") not in (0, 1)):
            _error(errors, "support option ids must be unique non-empty strings with team 0 or 1",
                   tick=tick, player=pid, field="support_options.id")
        ids.add(oid if isinstance(oid, str) else "<invalid>")
        distance = option.get("distance_m")
        if not _finite(distance) or distance < 0:
            _error(errors, "support option distance_m must be finite and non-negative",
                   tick=tick, player=pid, field="support_options.distance_m")
        unopposed = option.get("unopposed", False)
        if type(unopposed) is not bool:
            _error(errors, "support option unopposed must be boolean when present",
                   tick=tick, player=pid, field="support_options.unopposed")
        for field in ("lane_clearance_m", "receiver_space_m"):
            value = option.get(field)
            valid = (value is None if unopposed is True else _finite(value) and value >= 0)
            if not valid:
                _error(errors, f"support option {field} must be null when unopposed, otherwise finite/non-negative",
                       tick=tick, player=pid, field=f"support_options.{field}")
        if type(option.get("useful")) is not bool:
            _error(errors, "support option useful must be boolean", tick=tick,
                   player=pid, field="support_options.useful")
        elif unopposed is True and option["useful"]:
            _error(errors, "unopposed support geometry cannot be marked useful",
                   tick=tick, player=pid, field="support_options.useful")


def validate_frame(frame: Any, errors: list[dict[str, Any]], index: int, *,
                   observations_disabled: bool = False) -> None:
    if not isinstance(frame, dict):
        _error(errors, "sample must be an object", tick=index)
        return
    tick = frame.get("tick", index)
    if frame.get("type") != "sample":
        _error(errors, "record type must be sample", tick=tick, field="type")
    if type(frame.get("tick")) is not int or frame.get("tick", 0) <= 0:
        _error(errors, "tick must be a positive integer", tick=tick, field="tick")
    if not _finite(frame.get("time_seconds")) or frame.get("time_seconds", -1) < 0:
        _error(errors, "time_seconds must be finite and non-negative", tick=tick, field="time_seconds")
    for field in ("phase", "transition_phase", "previous_phase"):
        if not isinstance(frame.get(field), str) or not frame.get(field):
            _error(errors, f"{field} must be a non-empty string", tick=tick, field=field)
    if ("previous_possession_player" not in frame
            or (frame.get("previous_possession_player") is not None
                and not isinstance(frame.get("previous_possession_player"), str))):
        _error(errors, "previous_possession_player must be present and null or a string",
               tick=tick, field="previous_possession_player")
    transitions = frame.get("transition_types")
    if (not isinstance(transitions, list)
            or any(item not in ("phase", "possession") for item in transitions)
            or len(set(transitions)) != len(transitions)):
        _error(errors, "transition_types must contain unique phase/possession values",
               tick=tick, field="transition_types")
    ball = frame.get("ball")
    if not isinstance(ball, dict):
        _error(errors, "ball must be an object", tick=tick, field="ball")
    else:
        for field in ("x", "y", "z", "vx", "vy", "vz"):
            if not _finite(ball.get(field)):
                _error(errors, f"ball {field} must be finite", tick=tick, field=f"ball.{field}")
        if ball.get("possession_player") is not None and not isinstance(ball.get("possession_player"), str):
            _error(errors, "ball possession_player must be null or a string",
                   tick=tick, field="ball.possession_player")
        if type(ball.get("in_flight")) is not bool:
            _error(errors, "ball in_flight must be boolean", tick=tick, field="ball.in_flight")
        if ball.get("possession_team") not in (None, 0, 1):
            _error(errors, "ball possession_team must be null, 0 or 1",
                   tick=tick, field="ball.possession_team")
    players = frame.get("players")
    if not isinstance(players, list):
        _error(errors, "players must be an array", tick=tick, field="players")
        return
    ids: set[str] = set()
    roster: dict[str, dict[str, Any]] = {}
    for player in players:
        validate_player(player, errors, tick, observations_disabled=observations_disabled)
        if isinstance(player, dict) and isinstance(player.get("id"), str):
            if player["id"] in ids:
                _error(errors, "duplicate player id in sample", tick=tick, player=player["id"], field="id")
            ids.add(player["id"])
            roster[player["id"]] = player
    for player in players:
        if not isinstance(player, dict):
            continue
        pid = player.get("id", "<missing>")
        assignment = player.get("target_player")
        if isinstance(assignment, dict):
            assigned = roster.get(assignment.get("id")) if isinstance(assignment.get("id"), str) else None
            if assigned is None or assigned.get("team") != assignment.get("team"):
                _error(errors, "target_player does not resolve to the recorded roster/team",
                       tick=tick, player=pid, field="target_player")
        nearest = player.get("nearest_opponent")
        if isinstance(nearest, dict):
            opponent = roster.get(nearest.get("id")) if isinstance(nearest.get("id"), str) else None
            if (opponent is None or opponent.get("team") != nearest.get("team")
                    or opponent.get("team") == player.get("team") or opponent.get("active") is not True):
                _error(errors, "nearest_opponent does not resolve to an active opponent",
                       tick=tick, player=pid, field="nearest_opponent")
        recorded_options = player.get("support_options")
        for option in recorded_options if isinstance(recorded_options, list) else []:
            if not isinstance(option, dict):
                continue
            mate = roster.get(option.get("id")) if isinstance(option.get("id"), str) else None
            if (mate is None or mate.get("team") != option.get("team")
                    or mate.get("team") != player.get("team") or mate.get("active") is not True
                    or mate is player):
                _error(errors, "support option does not resolve to another active teammate",
                       tick=tick, player=pid, field="support_options.id")
        if player.get("has_possession") is True and player.get("support_options_status") != "observed":
            _error(errors, "carrier must record observed support options", tick=tick,
                   player=pid, field="support_options_status")
        if player.get("has_possession") is not True and player.get("support_options_status") == "observed":
            _error(errors, "non-carrier cannot record carrier support options", tick=tick,
                   player=pid, field="support_options_status")
    if isinstance(ball, dict):
        carriers = [p for p in players if isinstance(p, dict) and p.get("has_possession") is True]
        possession_id = ball.get("possession_player")
        possession_team = ball.get("possession_team")
        if any(p.get("active") is not True for p in carriers):
            _error(errors, "inactive player cannot record possession", tick=tick,
                   field="players.has_possession")
        if possession_team is None and carriers:
            _error(errors, "ball has no possession team but a player records possession",
                   tick=tick, field="ball.possession_team")
        if possession_team is not None and len(carriers) != 1:
            _error(errors, "possession team requires exactly one active carrier", tick=tick,
                   field="ball.possession_team")
        if len(carriers) == 1 and carriers[0].get("team") != possession_team:
            _error(errors, "carrier team differs from ball possession_team", tick=tick,
                   player=carriers[0].get("id"), field="ball.possession_team")
        if possession_id is not None:
            matching = [p for p in carriers if p.get("id") == possession_id]
            if len(matching) != 1 or len(carriers) != 1:
                _error(errors, "ball possession_player does not match exactly one carrier",
                       tick=tick, player=possession_id, field="ball.possession_player")
        elif carriers:
            _error(errors, "carrier is missing ball possession_player", tick=tick,
                   field="ball.possession_player")


def load_trace(path: str | Path) -> Trace:
    """Load JSONL and return all validation errors with tick/player locations."""
    import hashlib

    source = Path(path)
    try:
        raw = source.read_bytes()
    except OSError as exc:
        raise TelemetryError(f"cannot read trace {source}: {exc}") from exc
    digest = hashlib.sha256(raw).hexdigest()
    lines = raw.splitlines()
    if not lines:
        raise TelemetryError(f"empty telemetry trace: {source}")
    records: list[Any] = []
    for line_number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            records.append(json.loads(line))
        except json.JSONDecodeError as exc:
            raise TelemetryError(f"invalid JSONL at line {line_number}: {exc.msg}") from exc
    if not records:
        raise TelemetryError(f"empty telemetry trace: {source}")
    raw_header = records[0]
    frames = records[1:]
    errors: list[dict[str, Any]] = []
    validate_header(raw_header, errors)
    header = raw_header if isinstance(raw_header, dict) else {}
    if not frames:
        _error(errors, "trace contains no samples")

    configuration = header.get("configuration", {})
    observations_disabled = (isinstance(configuration, dict)
                             and configuration.get("observations_enabled") is False)
    sample_every = configuration.get("sample_every_ticks") if isinstance(configuration, dict) else None
    ticks = header.get("ticks")
    tick_hz = header.get("tick_hz")
    sample_hz = header.get("sample_hz")
    sampling_valid = (type(sample_every) is int and sample_every > 0
                      and type(ticks) is int and ticks > 0
                      and _finite(tick_hz) and tick_hz > 0)
    if sampling_valid and _finite(sample_hz) and sample_hz > 0:
        expected_hz = tick_hz / sample_every
        if not math.isclose(sample_hz, expected_hz, rel_tol=1e-6, abs_tol=1e-6):
            _error(errors, "sample_hz does not equal tick_hz / sample_every_ticks", field="sample_hz")
    expected_count = (ticks - 1) // sample_every + 1 if sampling_valid else None

    previous_frame: dict[str, Any] | None = None
    previous_tick = 0
    for index, frame in enumerate(frames):
        validate_frame(frame, errors, index, observations_disabled=observations_disabled)
        if not isinstance(frame, dict):
            continue
        tick = frame.get("tick")
        if type(tick) is int:
            if tick <= previous_tick:
                _error(errors, "sample ticks must be strictly increasing", tick=tick)
            previous_tick = tick
            if sampling_valid and tick != 1 + index * sample_every:
                _error(errors, "sample tick does not match the complete tick-1-aligned sequence",
                       tick=tick, field="tick")
            if _finite(tick_hz) and tick_hz > 0 and _finite(frame.get("time_seconds")):
                expected_time = tick / tick_hz
                if not math.isclose(frame["time_seconds"], expected_time, rel_tol=1e-6, abs_tol=1e-6):
                    _error(errors, "time_seconds does not equal tick / tick_hz",
                           tick=tick, field="time_seconds")
        players = frame.get("players")
        if isinstance(players, list):
            for player in players:
                if (isinstance(player, dict) and player.get("velocity_source") != header.get("velocity_source")):
                    _error(errors, "player velocity_source differs from header velocity_source",
                           tick=tick, player=player.get("id"), field="velocity_source")
        ball = frame.get("ball")
        if isinstance(ball, dict):
            previous_phase = frame.get("previous_phase")
            if index == 0 and previous_phase != "initial":
                _error(errors, "first sample previous_phase must be initial", tick=tick,
                       field="previous_phase")
            if previous_frame is not None and previous_phase != previous_frame.get("phase"):
                _error(errors, "previous_phase does not match the preceding sample", tick=tick,
                       field="previous_phase")
            phase_changed = frame.get("phase") != previous_phase
            possession_changed = (ball.get("possession_player")
                                  != frame.get("previous_possession_player"))
            expected_transitions = (["phase"] if phase_changed else []) + (["possession"] if possession_changed else [])
            if frame.get("transition_types") != expected_transitions:
                _error(errors, "transition_types disagree with phase/possession deltas", tick=tick,
                       field="transition_types")
            expected_transition_phase = ("phase_and_possession_change" if len(expected_transitions) == 2
                                         else f"{expected_transitions[0]}_change" if expected_transitions else "steady")
            if frame.get("transition_phase") != expected_transition_phase:
                _error(errors, "transition_phase disagrees with transition_types", tick=tick,
                       field="transition_phase")
        previous_frame = frame
    if expected_count is not None and len(frames) != expected_count:
        _error(errors, "sample count does not match the complete configured tick sequence",
               field="samples")
    return Trace(header=header, frames=frames, errors=errors, sha256=digest)
