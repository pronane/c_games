"""Explainable team-shape metrics for shared match telemetry (#1007).

All geometry is derived from observed simulation samples. Intent, targets,
marking assignments and movement owners come from the adapter; they are never
reverse-engineered from movement after the fact.
"""

from __future__ import annotations

from copy import deepcopy
from datetime import date
import math
import re
from statistics import median
from typing import Any, Iterable

from . import REPORT_SCHEMA
from .telemetry import MOVEMENT_OBSERVATION_STATUSES, Trace


DEFENDER_ROLES = {"fullback", "keyDefender", "halfBack", "Full back", "Half back"}
FORWARD_ROLES = {"halfForward", "keyForward", "fullForward", "Half forward", "Full forward"}
MIDFIELD_ROLES = {"midfielder", "ruck", "Midfielder"}


def _finite(value: Any) -> bool:
    return type(value) in (int, float) and math.isfinite(value)


def _dist(ax: float, az: float, bx: float, bz: float) -> float:
    return math.hypot(ax - bx, az - bz)


def _point_segment_distance(px: float, pz: float, ax: float, az: float,
                            bx: float, bz: float) -> float:
    dx, dz = bx - ax, bz - az
    length2 = dx * dx + dz * dz
    if length2 <= 1e-12:
        return _dist(px, pz, ax, az)
    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / length2))
    return _dist(px, pz, ax + t * dx, az + t * dz)


def _mean(values: Iterable[float]) -> float | None:
    items = list(values)
    return sum(items) / len(items) if items else None


def _ratio(numerator: int, denominator: int) -> float | None:
    return numerator / denominator if denominator else None


def _percentile(values: list[float], fraction: float) -> float | None:
    if not values:
        return None
    ordered = sorted(values)
    index = max(0, min(len(ordered) - 1, math.ceil(fraction * len(ordered)) - 1))
    return ordered[index]


def _rounded(value: Any) -> Any:
    if isinstance(value, float):
        return round(value, 6) if math.isfinite(value) else None
    if isinstance(value, dict):
        return {key: _rounded(child) for key, child in value.items()}
    if isinstance(value, (list, tuple)):
        return [_rounded(child) for child in value]
    return value


def _players(frame: dict[str, Any]) -> list[dict[str, Any]]:
    records = frame.get("players", []) if isinstance(frame, dict) else []
    if not isinstance(records, list):
        return []
    return [p for p in records
            if isinstance(p, dict) and p.get("active") is True
            and _finite(p.get("x")) and _finite(p.get("z"))]


def _player_id(player: dict[str, Any]) -> str:
    return str(player.get("id", "<missing>"))


def _intent_name(player: dict[str, Any]) -> str:
    """Normalize adapter spelling without inventing a tactical decision."""
    return str(player.get("intent", "")).strip().lower().replace("-", "_")


def _nested_value(data: Any, path: str) -> Any:
    current = data
    for part in path.split("."):
        if not isinstance(current, dict) or part not in current:
            return None
        current = current[part]
    return current


def _json_equal(observed: Any, expected: Any) -> bool:
    if isinstance(expected, bool) or isinstance(observed, bool):
        return type(observed) is type(expected) and observed == expected
    return observed == expected


def _provenance(trace: Trace) -> dict[str, Any]:
    configuration = trace.header.get("configuration", {})
    provenance = configuration.get("provenance", {}) if isinstance(configuration, dict) else {}
    return provenance if isinstance(provenance, dict) else {}


def _is_diagnostic(trace: Trace) -> bool:
    provenance = _provenance(trace)
    return provenance.get("diagnostic_only") is True or provenance.get("worktree_dirty") is True


def _observations_disabled(trace: Trace) -> bool:
    configuration = trace.header.get("configuration", {})
    return (isinstance(configuration, dict)
            and configuration.get("observations_enabled") is False)


class Family:
    def __init__(self, gate: bool, basis: str, max_examples: int):
        self.gate = gate
        self.basis = basis
        self.max_examples = max_examples
        self.failures: list[dict[str, Any]] = []
        self.failure_count = 0
        self.unmeasurable_reasons: list[str] = []
        self.skip_reason: str | None = None
        self.skip_not_applicable = False

    def unmeasurable(self, reason: str) -> None:
        if reason not in self.unmeasurable_reasons:
            self.unmeasurable_reasons.append(reason)

    def skip(self, reason: str, *, not_applicable: bool = False) -> None:
        self.skip_reason = reason
        self.skip_not_applicable = not_applicable

    def fail(self, message: str, *, tick: Any = None, player: Any = None,
             team: Any = None, observed: Any = None, threshold: Any = None,
             **extra: Any) -> None:
        self.failure_count += 1
        if len(self.failures) >= self.max_examples:
            return
        item: dict[str, Any] = {"message": message}
        if tick is not None:
            item["tick"] = tick
        if player is not None:
            item["player_id"] = player
        if team is not None:
            item["team"] = team
        if observed is not None:
            item["observed"] = _rounded(observed)
        if threshold is not None:
            item["threshold"] = _rounded(threshold)
        item.update({key: _rounded(value) for key, value in extra.items()})
        self.failures.append(item)

    def compare(self, condition: bool, message: str, *, observed: Any,
                threshold: Any, tick: Any = None, **extra: Any) -> None:
        if not condition:
            self.fail(message, tick=tick, observed=observed, threshold=threshold, **extra)

    def result(self, values: dict[str, Any] | None = None) -> dict[str, Any]:
        status = ("fail" if self.failure_count else
                  "unmeasurable" if self.unmeasurable_reasons else
                  "skipped" if self.skip_reason else "pass")
        result: dict[str, Any] = {
            "status": status,
            "gate": self.gate,
            "basis": self.basis,
            "failure_count": self.failure_count,
            "failures": self.failures,
            "failures_truncated": max(0, self.failure_count - len(self.failures)),
            "unmeasurable_reasons": self.unmeasurable_reasons,
            "skip_reason": self.skip_reason,
            "skip_not_applicable": self.skip_not_applicable,
        }
        if values:
            result["values"] = {key: _rounded(value) for key, value in values.items()}
        return result


def _telemetry_family(trace: Trace, config: dict[str, Any], max_examples: int) -> Family:
    family = Family(True, "shared schema; missing or invalid evidence fails closed", max_examples)
    for error in trace.errors:
        family.fail(error["message"], tick=error.get("tick"), player=error.get("player_id"),
                    field=error.get("field"))
    expected_active = config["expected_active_players"]
    expected_roster = config.get("expected_roster_players", expected_active)
    header = trace.header
    if header.get("expected_active_players") != expected_active:
        family.fail("header active-player expectation differs from the sport profile",
                    observed=header.get("expected_active_players"), threshold=expected_active)
    if "expected_roster_players" in header and header.get("expected_roster_players") != expected_roster:
        family.fail("header roster expectation differs from the sport profile",
                    observed=header.get("expected_roster_players"), threshold=expected_roster)
    for path, expected in config.get("required_header", {}).items():
        observed = _nested_value(header, path)
        if not _json_equal(observed, expected):
            family.fail("trace does not match the calibrated header preset", field=path,
                        observed=observed, threshold=expected)
    configuration = header.get("configuration", {})
    for path, expected in config.get("required_configuration", {}).items():
        observed = _nested_value(configuration, path)
        if not _json_equal(observed, expected):
            family.fail("trace does not match the calibrated configuration preset", field=path,
                        observed=observed, threshold=expected)
    provenance = _provenance(trace)
    diagnostic = _is_diagnostic(trace)
    if provenance:
        for field in ("worktree_dirty", "diagnostic_only", "worktree_verified_clean"):
            if field in provenance and type(provenance[field]) is not bool:
                family.fail("provenance flag must be boolean", field=f"configuration.provenance.{field}",
                            observed=provenance[field])
        if provenance.get("source_commit") != header.get("source_commit"):
            family.fail("provenance commit differs from trace source_commit",
                        observed=provenance.get("source_commit"), threshold=header.get("source_commit"))
        if provenance.get("worktree_dirty") is True and provenance.get("diagnostic_only") is not True:
            family.fail("dirty worktree is not marked diagnostic_only")
        if provenance.get("worktree_dirty") is True and provenance.get("worktree_verified_clean") is True:
            family.fail("dirty worktree cannot be marked verified clean")
    if config.get("require_verified_provenance") and not diagnostic:
        if not provenance:
            family.fail("calibrated gate requires explicit worktree provenance")
        else:
            if provenance.get("worktree_dirty") is not False:
                family.fail("calibrated gate requires a clean worktree",
                            observed=provenance.get("worktree_dirty"), threshold=False)
            if provenance.get("diagnostic_only") is not False:
                family.fail("calibrated gate requires non-diagnostic provenance",
                            observed=provenance.get("diagnostic_only"), threshold=False)
            if provenance.get("worktree_verified_clean") is not True:
                family.fail("calibrated gate requires verified-clean provenance",
                            observed=provenance.get("worktree_verified_clean"), threshold=True)
    previous_frame: dict[str, Any] | None = None
    for frame in trace.frames:
        if not isinstance(frame, dict):
            continue
        records = frame.get("players", [])
        players = _players(frame)
        if isinstance(records, list) and "expected_roster_players" in header:
            if len(records) != expected_roster:
                family.fail("recorded roster count differs from the sport profile",
                            tick=frame.get("tick"), observed=len(records), threshold=expected_roster)
        if len(players) > expected_active:
            family.fail("active player count exceeds the sport profile", tick=frame.get("tick"),
                        observed=len(players), threshold=expected_active)
        if config.get("require_full_active", False) and len(players) != expected_active:
            family.fail("active player count differs from the sport profile", tick=frame.get("tick"),
                        observed=len(players), threshold=expected_active)
        for team in (0, 1):
            count = sum(p.get("team") == team for p in players)
            if count > config.get("expected_per_team", expected_active // 2):
                family.fail("too many active players on one team", tick=frame.get("tick"), team=team,
                            observed=count, threshold=config.get("expected_per_team"))
        carriers = [p for p in players if p.get("has_possession") is True]
        if len(carriers) > 1:
            family.fail("more than one player records possession", tick=frame.get("tick"),
                        observed=[_player_id(p) for p in carriers], threshold=1)

        def close(observed: Any, expected: float, tolerance: float = 0.001) -> bool:
            return _finite(observed) and math.isclose(observed, expected, rel_tol=1e-5, abs_tol=tolerance)

        previous_players = ({_player_id(p): p for p in _players(previous_frame)}
                            if previous_frame is not None else {})
        previous_tick = previous_frame.get("tick") if previous_frame is not None else 0
        for player in players:
            pid = _player_id(player)
            tick = frame.get("tick")
            if header.get("velocity_source") == "sampled_authoritative_position_delta":
                expected_window = tick - previous_tick if type(tick) is int and type(previous_tick) is int else None
                if player.get("velocity_window_ticks") != expected_window:
                    family.fail("sampled velocity window does not match adjacent sample ticks",
                                tick=tick, player=pid, observed=player.get("velocity_window_ticks"),
                                threshold=expected_window)
                previous = previous_players.get(pid)
                if previous is not None and _finite(frame.get("time_seconds")) \
                        and _finite(previous_frame.get("time_seconds")):
                    dt = frame["time_seconds"] - previous_frame["time_seconds"]
                    if dt > 0:
                        for field, coordinate in (("vx", "x"), ("vz", "z")):
                            expected = (player[coordinate] - previous[coordinate]) / dt
                            if not close(player.get(field), expected):
                                family.fail("sampled velocity disagrees with authoritative position delta",
                                            tick=tick, player=pid, field=field,
                                            observed=player.get(field), threshold=expected)
            opponents = [other for other in players if other.get("team") != player.get("team")]
            nearest = player.get("nearest_opponent")
            pressure = player.get("pressure")
            if opponents:
                distances = [_dist(player["x"], player["z"], other["x"], other["z"])
                             for other in opponents]
                expected_nearest = min(distances)
                if isinstance(nearest, dict):
                    recorded_opponent = next((other for other in opponents
                                              if _player_id(other) == nearest.get("id")
                                              and other.get("team") == nearest.get("team")), None)
                    if recorded_opponent is None:
                        pass  # The schema validator supplies the located reference error.
                    else:
                        actual = _dist(player["x"], player["z"], recorded_opponent["x"], recorded_opponent["z"])
                        if not close(nearest.get("distance_m"), actual) or not close(actual, expected_nearest):
                            family.fail("recorded nearest opponent/distance is not the geometric minimum",
                                        tick=tick, player=pid, observed=nearest,
                                        threshold=expected_nearest)
                if isinstance(pressure, dict):
                    if not close(pressure.get("nearest_opponent_m"), expected_nearest):
                        family.fail("pressure nearest-opponent distance is incorrect", tick=tick,
                                    player=pid, observed=pressure.get("nearest_opponent_m"),
                                    threshold=expected_nearest)
                    for radius, field in ((5.0, "opponents_within_5m"), (10.0, "opponents_within_10m")):
                        expected_count = sum(distance <= radius for distance in distances)
                        if pressure.get(field) != expected_count:
                            family.fail("pressure opponent count disagrees with recorded positions",
                                        tick=tick, player=pid, field=field,
                                        observed=pressure.get(field), threshold=expected_count)
            else:
                if nearest is not None:
                    family.fail("nearest opponent must be null when no opponent exists", tick=tick, player=pid)
                if isinstance(pressure, dict) and (pressure.get("nearest_opponent_m") is not None
                                                   or pressure.get("opponents_within_5m") != 0
                                                   or pressure.get("opponents_within_10m") != 0):
                    family.fail("pressure must be empty when no opponent exists", tick=tick, player=pid)
        previous_frame = frame
    return family


def _spacing_frame_allowed(frame: dict[str, Any], config: dict[str, Any]) -> bool:
    cfg = config.get("spacing", {})
    phase = frame.get("phase")
    if phase in set(cfg.get("excluded_phases", [])):
        return False
    included = cfg.get("included_phases")
    return not included or phase in set(included)


def _sample_seconds(frames: list[dict[str, Any]], header: dict[str, Any]) -> float:
    sample_seconds = 1.0 / header["sample_hz"]
    times = [f["time_seconds"] for f in frames if _finite(f.get("time_seconds"))]
    if len(times) > 1:
        deltas = [b - a for a, b in zip(times, times[1:]) if b > a]
        if deltas:
            sample_seconds = median(deltas)
    return sample_seconds


def _comparison_ok(value: float | None, limit: float, operator: str) -> bool:
    if value is None:
        return False
    if operator == "lt":
        return value < limit
    if operator == "le":
        return value <= limit
    if operator == "gt":
        return value > limit
    if operator == "ge":
        return value >= limit
    raise ValueError(f"unknown threshold comparison {operator!r}")


def _spacing_family(trace: Trace, config: dict[str, Any], max_examples: int) -> Family:
    cfg = config["spacing"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    radius = cfg["radius_m"]
    within_values: list[int] = []
    nearest_values: list[float] = []
    long_values: list[float] = []
    lat_values: list[float] = []
    comparisons = cfg.get("comparisons", {})
    for frame in trace.frames:
        if not _spacing_frame_allowed(frame, config):
            continue
        players = _players(frame)
        if not players:
            continue
        ball = frame.get("ball", {})
        if not all(_finite(ball.get(key)) for key in ("x", "z")):
            continue
        bx, bz = ball["x"], ball["z"]
        within = sum(_dist(p["x"], p["z"], bx, bz) <= radius for p in players)
        within_values.append(within)
        family.compare(_comparison_ok(float(within), cfg["max_within"],
                                      comparisons.get("max_within", "le")),
                       "too many players inside the ball radius", tick=frame.get("tick"),
                       observed=within, threshold=cfg["max_within"], radius_m=radius)
        nearest: list[float] = []
        for player in players:
            distances = [_dist(player["x"], player["z"], other["x"], other["z"])
                         for other in players if other is not player]
            if distances:
                nearest.append(min(distances))
        if nearest:
            nearest_values.append(sum(nearest) / len(nearest))
        for team in (0, 1):
            team_players = [p for p in players if p.get("team") == team]
            if not team_players:
                continue
            xs = [p["x"] for p in team_players]
            zs = [p["z"] for p in team_players]
            long_values.append(max(xs) - min(xs))
            lat_values.append(max(zs) - min(zs))
    mean_within = _mean(within_values)
    mean_nearest = _mean(nearest_values)
    min_long = min(long_values) if long_values else None
    min_lat = min(lat_values) if lat_values else None
    if not within_values:
        family.unmeasurable("no usable spacing samples in an applicable scenario")
        return family
    if "min_sample_count_exclusive" in cfg:
        family.compare(len(within_values) > cfg["min_sample_count_exclusive"],
                       "calibrated spacing preset has too few eligible samples",
                       observed=len(within_values), threshold=cfg["min_sample_count_exclusive"],
                       comparison="sample_count > threshold")
    family.compare(_comparison_ok(mean_within, cfg["max_mean_within"],
                                  comparisons.get("mean_within", "lt")),
                   "mean players inside ball radius exceeds limit", observed=mean_within,
                   threshold=cfg["max_mean_within"])
    family.compare(_comparison_ok(mean_nearest, cfg["min_mean_nearest_m"],
                                  comparisons.get("mean_nearest", "gt")),
                   "mean nearest-neighbour distance is below limit", observed=mean_nearest,
                   threshold=cfg["min_mean_nearest_m"])
    family.compare(_comparison_ok(min_long, cfg["min_longitudinal_spread_m"],
                                  comparisons.get("longitudinal_spread", "gt")),
                   "minimum team longitudinal spread is below limit", observed=min_long,
                   threshold=cfg["min_longitudinal_spread_m"])
    family.compare(_comparison_ok(min_lat, cfg["min_lateral_spread_m"],
                                  comparisons.get("lateral_spread", "gt")),
                   "minimum team lateral spread is below limit", observed=min_lat,
                   threshold=cfg["min_lateral_spread_m"])
    return family


def spacing_values(trace: Trace, config: dict[str, Any] | None = None) -> dict[str, Any]:
    """Recompute compact spacing values for baseline comparison."""
    config = config or {"spacing": {}}
    cfg = config["spacing"]
    radius = cfg.get("radius_m", 5.0)
    outer = cfg.get("outer_radius_m", 10.0)
    swarm_count = cfg.get("swarm_player_count", 6)
    within: list[int] = []
    outer_values: list[int] = []
    nearest: list[float] = []
    longs: list[float] = []
    lats: list[float] = []
    swarm_streak = 0
    max_swarm_streak = 0
    eligible_frames = 0
    for frame in trace.frames:
        allowed = _spacing_frame_allowed(frame, config)
        players = _players(frame)
        ball = frame.get("ball", {})
        usable = allowed and players and _finite(ball.get("x")) and _finite(ball.get("z"))
        if not usable:
            swarm_streak = 0
            continue
        eligible_frames += 1
        bx, bz = ball["x"], ball["z"]
        count = sum(_dist(p["x"], p["z"], bx, bz) <= radius for p in players)
        within.append(count)
        outer_values.append(sum(_dist(p["x"], p["z"], bx, bz) <= outer for p in players))
        if count >= swarm_count:
            swarm_streak += 1
            max_swarm_streak = max(max_swarm_streak, swarm_streak)
        else:
            swarm_streak = 0
        for team in (0, 1):
            group = [p for p in players if p.get("team") == team]
            if group:
                longs.append(max(p["x"] for p in group) - min(p["x"] for p in group))
                lats.append(max(p["z"] for p in group) - min(p["z"] for p in group))
        values = []
        for p in players:
            distances = [_dist(p["x"], p["z"], q["x"], q["z"]) for q in players if q is not p]
            if distances:
                values.append(min(distances))
        if values:
            nearest.append(sum(values) / len(values))
    sample_seconds = _sample_seconds(trace.frames, trace.header)
    return {
        "mean_within_5m": _mean(within),
        "max_within_5m": max(within) if within else None,
        "mean_nearest_neighbour_m": _mean(nearest),
        "min_longitudinal_spread_m": min(longs) if longs else None,
        "min_lateral_spread_m": min(lats) if lats else None,
        "p95_within_5m": _percentile([float(v) for v in within], 0.95),
        "within_5m_distribution": _distribution(float(v) for v in within),
        "nearest_neighbour_distribution_m": _distribution(nearest),
        "longitudinal_spread_distribution_m": _distribution(longs),
        "lateral_spread_distribution_m": _distribution(lats),
        "mean_within_outer_radius": _mean(outer_values),
        "max_swarm_seconds_sampled": max_swarm_streak * sample_seconds,
        "swarm_sample_seconds": sample_seconds,
        "sample_count": eligible_frames,
        "min_sample_count_exclusive": cfg.get("min_sample_count_exclusive"),
        "sample_count_requirement_met": (eligible_frames > cfg["min_sample_count_exclusive"]
                                                  if "min_sample_count_exclusive" in cfg else None),
        "duration_precision": "sampled_estimate_not_continuous_proof",
    }


def _cluster_family(trace: Trace, config: dict[str, Any], max_examples: int) -> tuple[Family, dict[str, Any]]:
    cfg = config["cluster"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    values = spacing_values(trace, config)
    comparisons = cfg.get("comparisons", {})
    mean_outer = values["mean_within_outer_radius"]
    max_swarm = values["max_swarm_seconds_sampled"]
    result_values = {
        "mean_within_outer_radius": mean_outer,
        "max_swarm_seconds_sampled": max_swarm,
        "swarm_sample_seconds": values["swarm_sample_seconds"],
        "duration_precision": values["duration_precision"],
        "sample_count": values["sample_count"],
    }
    if not values["sample_count"]:
        family.unmeasurable("no eligible cluster samples in an applicable scenario")
        return family, result_values
    family.compare(_comparison_ok(mean_outer, cfg["max_mean_within_outer"],
                                  comparisons.get("mean_outer", "le")),
                   "mean players inside outer ball radius exceeds limit",
                   observed=mean_outer, threshold=cfg["max_mean_within_outer"])
    family.compare(_comparison_ok(max_swarm, cfg["max_swarm_seconds"],
                                  comparisons.get("swarm_duration", "le")),
                   "swarm cluster duration exceeds limit", observed=max_swarm,
                   threshold=cfg["max_swarm_seconds"],
                   swarm_player_count=config["spacing"]["swarm_player_count"])
    return family, result_values


def _lane_option(carrier: dict[str, Any], receiver_x: float, receiver_z: float,
                 players: list[dict[str, Any]], cfg: dict[str, Any]) -> dict[str, Any]:
    distance = _dist(carrier["x"], carrier["z"], receiver_x, receiver_z)
    opponents = [p for p in players if p.get("team") != carrier.get("team")]
    lane = min((_point_segment_distance(p["x"], p["z"], carrier["x"], carrier["z"],
                                       receiver_x, receiver_z) for p in opponents),
               default=None)
    space = min((_dist(p["x"], p["z"], receiver_x, receiver_z) for p in opponents),
                default=None)
    useful = (bool(opponents) and cfg["min_range_m"] <= distance <= cfg["max_range_m"]
              and lane >= cfg["min_lane_clearance_m"]
              and space >= cfg["min_receiver_space_m"])
    return {"distance_m": distance, "lane_clearance_m": lane,
            "receiver_space_m": space, "unopposed": not opponents, "useful": useful}


def _support_family(trace: Trace, config: dict[str, Any], max_examples: int) -> tuple[Family, dict[str, Any]]:
    cfg = config["support"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    excluded = set(cfg["excluded_phases"])
    support_intents = {str(intent).lower().replace("-", "_")
                       for intent in cfg["support_intents"]}
    carrier_samples = 0
    no_option_samples = 0
    option_counts: list[int] = []
    declared_total = 0
    declared_useful = 0
    worst: list[dict[str, Any]] = []
    declared_examples: list[dict[str, Any]] = []
    derived_options_checked = 0

    for frame in trace.frames:
        if frame.get("phase") in excluded:
            continue
        players = _players(frame)
        carriers = [p for p in players if p.get("has_possession") is True]
        if len(carriers) != 1:
            continue
        carrier = carriers[0]
        carrier_samples += 1
        options: list[dict[str, Any]] = []
        computed_options: dict[str, dict[str, Any]] = {}
        for mate in players:
            if mate is carrier or mate.get("team") != carrier.get("team"):
                continue
            option = _lane_option(carrier, mate["x"], mate["z"], players, cfg)
            computed_options[_player_id(mate)] = option
            if option["useful"]:
                options.append({"player_id": _player_id(mate), **option})
        option_counts.append(len(options))
        recorded_options = carrier.get("support_options")
        if isinstance(recorded_options, list):
            recorded_ids = [option.get("id") for option in recorded_options if isinstance(option, dict)]
            valid_recorded_ids = [value for value in recorded_ids if isinstance(value, str)]
            if (len(valid_recorded_ids) != len(recorded_ids)
                    or len(valid_recorded_ids) != len(set(valid_recorded_ids))
                    or set(valid_recorded_ids) != set(computed_options)):
                family.fail("recorded support-option roster disagrees with active teammates",
                            tick=frame.get("tick"), player=_player_id(carrier),
                            team=carrier.get("team"), observed=recorded_ids,
                            threshold=sorted(computed_options))
            for recorded in recorded_options:
                if (not isinstance(recorded, dict) or not isinstance(recorded.get("id"), str)
                        or recorded.get("id") not in computed_options):
                    continue
                derived_options_checked += 1
                computed = computed_options[recorded["id"]]
                for field in ("distance_m", "lane_clearance_m", "receiver_space_m"):
                    observed = recorded.get(field)
                    expected = computed[field]
                    matches = (observed is None and expected is None) or (
                        _finite(observed) and _finite(expected)
                        and math.isclose(observed, expected, rel_tol=1e-5, abs_tol=0.001))
                    if not matches:
                        family.fail("recorded support geometry disagrees with recorded positions",
                                    tick=frame.get("tick"), player=_player_id(carrier),
                                    field=f"support_options.{field}", observed=observed, threshold=expected)
                if recorded.get("unopposed", False) is not computed["unopposed"]:
                    family.fail("recorded support unopposed flag disagrees with active opponents",
                                tick=frame.get("tick"), player=_player_id(carrier),
                                observed=recorded.get("unopposed", False), threshold=computed["unopposed"],
                                option_player_id=recorded.get("id"))
                if recorded.get("useful") is not computed["useful"]:
                    family.fail("recorded support useful flag disagrees with threshold geometry",
                                tick=frame.get("tick"), player=_player_id(carrier),
                                observed=recorded.get("useful"), threshold=computed["useful"],
                                option_player_id=recorded.get("id"))
        if not options:
            no_option_samples += 1
        worst.append({"tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                      "carrier_id": _player_id(carrier), "useful_options": len(options),
                      "option_player_ids": [option["player_id"] for option in options]})
        for mate in players:
            if mate is carrier or mate.get("team") != carrier.get("team"):
                continue
            if _intent_name(mate) not in support_intents:
                continue
            declared_total += 1
            target = mate.get("target")
            if not isinstance(target, dict) or not _finite(target.get("x")) or not _finite(target.get("z")):
                family.fail("declared support run has no authoritative target", tick=frame.get("tick"),
                            player=_player_id(mate))
                continue
            option = _lane_option(carrier, target["x"], target["z"], players, cfg)
            if option["useful"]:
                declared_useful += 1
            else:
                declared_examples.append({
                    "tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                    "player_id": _player_id(mate), "team": mate.get("team"),
                    "intent": mate.get("intent"), "target": target, "observed": option,
                })

    mean_options = _mean(option_counts)
    no_option_ratio = _ratio(no_option_samples, carrier_samples)
    declared_ratio = _ratio(declared_useful, declared_total)
    if carrier_samples == 0:
        family.unmeasurable("no eligible carrier samples; support lanes are unmeasured")
    if declared_total == 0:
        family.unmeasurable("no declared support-run targets; destination usefulness is unmeasured")
    if carrier_samples:
        family.compare(mean_options is not None and mean_options >= cfg["min_mean_useful_options"],
                       "mean useful support options is below limit", observed=mean_options,
                       threshold=cfg["min_mean_useful_options"])
        family.compare(no_option_ratio is not None and no_option_ratio <= cfg["max_no_option_ratio"],
                       "carrier samples without a useful option exceed limit", observed=no_option_ratio,
                       threshold=cfg["max_no_option_ratio"])
    if declared_total:
        family.compare(declared_ratio is not None and declared_ratio >= cfg["min_declared_target_useful_ratio"],
                       "useful declared support-target ratio is below limit", observed=declared_ratio,
                       threshold=cfg["min_declared_target_useful_ratio"])
    worst.sort(key=lambda item: (item["useful_options"], item["tick"]))
    values = {
        "carrier_samples": carrier_samples,
        "derived_support_options_checked": derived_options_checked,
        "samples_without_useful_option": no_option_samples,
        "no_option_ratio": no_option_ratio,
        "mean_useful_options": mean_options,
        "max_useful_options": max(option_counts) if option_counts else None,
        "useful_option_count_distribution": _distribution(option_counts),
        "declared_support_targets": declared_total,
        "useful_declared_support_targets": declared_useful,
        "declared_target_useful_ratio": declared_ratio,
        "lowest_option_frames": worst[:10],
        "unsuitable_declared_target_examples": declared_examples[:max_examples],
    }
    values.update(_support_run_values(trace, config, max_examples))
    return family, values


def _support_run_values(trace: Trace, config: dict[str, Any], max_examples: int) -> dict[str, Any]:
    """Summarize observed support episodes; frequency is descriptive, not a quota."""
    cfg = config["support"]
    excluded = set(cfg["excluded_phases"])
    support_intents = {str(intent).lower().replace("-", "_")
                       for intent in cfg["support_intents"]}
    active: dict[str, dict[str, Any]] = {}
    episodes: list[dict[str, Any]] = []
    decision_ages: list[int] = []

    def finish(run: dict[str, Any]) -> None:
        episodes.append(run)
        active.pop(run["player_id"], None)

    for index, frame in enumerate(trace.frames):
        current: set[str] = set()
        if frame.get("phase") not in excluded:
            players = _players(frame)
            for player in players:
                intent = _intent_name(player)
                if intent not in support_intents:
                    continue
                pid = _player_id(player)
                current.add(pid)
                age = player.get("decision_age_ticks")
                if type(age) is int and age >= 0:
                    decision_ages.append(age)
                run = active.get(pid)
                if run is not None and run["last_index"] == index - 1 and run["intent"] == intent:
                    run["last_index"] = index
                    run["last_tick"] = frame.get("tick")
                    run["last_time"] = frame.get("time_seconds")
                    run["sample_count"] += 1
                    continue
                if run is not None:
                    finish(run)
                target = player.get("target")
                destination: dict[str, Any] = {"status": "missing"}
                if isinstance(target, dict) and _finite(target.get("x")) and _finite(target.get("z")):
                    carriers = [p for p in players if p.get("has_possession") is True
                                and p.get("team") == player.get("team")]
                    if len(carriers) == 1:
                        option = _lane_option(carriers[0], target["x"], target["z"], players, cfg)
                        destination = {"status": "observed", "useful": option["useful"],
                                       "geometry": option}
                    else:
                        destination = {"status": "no_unique_carrier"}
                active[pid] = {
                    "player_id": pid, "team": player.get("team"), "intent": intent,
                    "start_index": index, "last_index": index,
                    "start_tick": frame.get("tick"), "last_tick": frame.get("tick"),
                    "start_time": frame.get("time_seconds"), "last_time": frame.get("time_seconds"),
                    "sample_count": 1, "target": deepcopy(target), "destination": destination,
                }
        for pid in list(active):
            if pid not in current:
                finish(active[pid])
    for run in list(active.values()):
        finish(run)

    elapsed: list[float] = []
    sample_counts: list[int] = []
    intent_counts: dict[str, int] = {}
    observed_destinations = 0
    useful_destinations = 0
    examples: list[dict[str, Any]] = []
    for run in episodes:
        intent_counts[run["intent"]] = intent_counts.get(run["intent"], 0) + 1
        sample_counts.append(run["sample_count"])
        if _finite(run["start_time"]) and _finite(run["last_time"]):
            elapsed.append(run["last_time"] - run["start_time"])
        destination = run["destination"]
        if destination.get("status") == "observed":
            observed_destinations += 1
            if destination.get("useful") is True:
                useful_destinations += 1
        if len(examples) < max_examples:
            examples.append({key: value for key, value in run.items()
                             if key not in ("start_index", "last_index")})
    sample_seconds = _sample_seconds(trace.frames, trace.header)
    finite_times = [frame["time_seconds"] for frame in trace.frames if _finite(frame.get("time_seconds"))]
    observed_seconds = (max(finite_times) - min(finite_times) + sample_seconds) if finite_times else 0.0
    return {
        "off_ball_run_episodes": len(episodes),
        "off_ball_run_episode_intent_counts": intent_counts,
        "off_ball_runs_per_minute_observed": len(episodes) / (observed_seconds / 60.0) if observed_seconds > 0 else None,
        "off_ball_run_elapsed_seconds_sampled": _distribution(elapsed),
        "off_ball_run_sample_counts": _distribution(sample_counts),
        "off_ball_support_decision_age_ticks": _distribution(decision_ages),
        "off_ball_run_start_destinations_observed": observed_destinations,
        "off_ball_run_start_destinations_useful": useful_destinations,
        "off_ball_run_start_destination_useful_ratio": _ratio(useful_destinations, observed_destinations),
        "off_ball_run_examples": examples,
        "off_ball_frequency_interpretation": "descriptive_observed_frequency_no_artificial_quota",
        "duration_precision": "sampled_episode_estimates_not_continuous_proof",
    }


def _goal_side_delta(x: float, opponent_x: float, defend_goal_x: float) -> float:
    direction = 1.0 if defend_goal_x > opponent_x else -1.0
    return (x - opponent_x) * direction


def _marking_family(trace: Trace, config: dict[str, Any], max_examples: int) -> tuple[Family, dict[str, Any]]:
    cfg = config["marking"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    assignments = 0
    target_good = 0
    current_good = 0
    unavailable = 0
    intent_counts: dict[str, int] = {}
    marking_intents = {str(intent).lower().replace("-", "_") for intent in cfg["intents"]}
    for frame in trace.frames:
        players = _players(frame)
        by_id = {_player_id(p): p for p in players}
        for player in players:
            intent = _intent_name(player)
            if intent not in marking_intents:
                continue
            intent_counts[intent] = intent_counts.get(intent, 0) + 1
            assignment = player.get("target_player")
            assignment_status = player.get("assignment_status")
            if not isinstance(assignment, dict):
                if assignment_status in ("unavailable", "missing") or assignment_status is None:
                    unavailable += 1
                    family.fail("marking assignment is unavailable or missing",
                                tick=frame.get("tick"), player=_player_id(player),
                                team=player.get("team"), observed=assignment_status or "missing",
                                threshold="observed target_player")
                continue
            assignments += 1
            opponent = by_id.get(assignment.get("id"))
            if opponent is None or opponent.get("team") != assignment.get("team"):
                family.fail("marking assignment does not resolve to the recorded opponent",
                            tick=frame.get("tick"), player=_player_id(player), observed=assignment)
                continue
            if opponent.get("team") == player.get("team"):
                family.fail("marking assignment targets a teammate", tick=frame.get("tick"),
                            player=_player_id(player), observed=assignment)
                continue
            defend_goal = config["pitch"]["defend_goal_x_m"][player["team"]]
            target = player.get("target")
            if not isinstance(target, dict) or not _finite(target.get("x")):
                family.fail("marking assignment has no authoritative target", tick=frame.get("tick"),
                            player=_player_id(player))
            else:
                delta = _goal_side_delta(target["x"], opponent["x"], defend_goal)
                if delta >= -cfg["tolerance_m"]:
                    target_good += 1
                else:
                    family.fail("marking target is not goal-side", tick=frame.get("tick"),
                                player=_player_id(player), team=player.get("team"),
                                observed=delta, threshold=-cfg["tolerance_m"],
                                opponent_id=_player_id(opponent), target_x=target["x"],
                                opponent_x=opponent["x"])
            delta = _goal_side_delta(player["x"], opponent["x"], defend_goal)
            if delta >= -cfg["tolerance_m"]:
                current_good += 1
    target_ratio = _ratio(target_good, assignments)
    current_ratio = _ratio(current_good, assignments)
    if assignments == 0:
        family.unmeasurable("no resolved marking assignments; goal-side behaviour is unmeasured")
    else:
        family.compare(target_ratio is not None and target_ratio >= cfg["min_target_goal_side_ratio"],
                       "goal-side marking-target ratio is below limit", observed=target_ratio,
                       threshold=cfg["min_target_goal_side_ratio"])
    values = {
        "assignments": assignments,
        "unavailable_or_missing_assignments": unavailable,
        "goal_side_targets": target_good,
        "target_goal_side_ratio": target_ratio,
        "current_goal_side_ratio_informational": current_ratio,
        "intent_counts": intent_counts,
    }
    return family, values


def _shape_family(trace: Trace, config: dict[str, Any], max_examples: int) -> tuple[Family, dict[str, Any]]:
    cfg = config["shape"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    applicable = cfg.get("applicable_scenarios")
    if applicable and trace.header.get("scenario") not in applicable:
        family.skip(f"shape type {cfg['type']!r} is not applicable to scenario {trace.header.get('scenario')!r}",
                    not_applicable=True)
        return family, {"applicable": False, "scenario": trace.header.get("scenario")}
    if cfg["type"] == "half_occupancy":
        return _half_shape_family(trace, config, family, cfg)
    if cfg["type"] == "hurling_formation":
        return _hurling_shape_family(trace, config, family, cfg)
    if cfg["type"] == "six_six_six_restart":
        return _six_shape_family(trace, config, family, cfg)
    family.fail(f"unknown shape metric type {cfg['type']!r}")
    return family, {}


def _hurling_shape_family(trace: Trace, config: dict[str, Any], family: Family,
                          cfg: dict[str, Any]) -> tuple[Family, dict[str, Any]]:
    """Hurling-specific line/sweeper targets, not Gaelic half occupancy."""
    excluded = set(cfg.get("excluded_phases", ["restart", "throw_in"]))
    tolerance = cfg["tolerance_m"]
    width = config["pitch"]["width_m"]
    length = config["pitch"]["length_m"]
    evaluated = 0
    target_good = 0
    current_good = 0
    incomplete = 0
    unchecked = 0
    checked_numbers: set[int] = set()
    target_violation_examples: list[dict[str, Any]] = []

    def role_target_ok(player: dict[str, Any], x: float, z: float) -> bool | None:
        team = player["team"]
        number = player["number"]
        own_goal = config["pitch"]["defend_goal_x_m"][team]
        attack_goal = length - own_goal
        if 2 <= number <= 4:
            return x <= 66.0 + tolerance if team == 0 else x >= length - 66.0 - tolerance
        if 13 <= number <= 15 and number not in cfg["inside_forward_player_numbers"]:
            return x >= length - 66.0 - tolerance if team == 0 else x <= 66.0 + tolerance
        if number == cfg["sweeper_player_number"]:
            distance = abs(x - own_goal)
            return cfg["sweeper_min_goal_distance_m"] - tolerance <= distance <= cfg["sweeper_max_goal_distance_m"] + tolerance
        if number in cfg["inside_forward_player_numbers"]:
            expected_z = (25.0 if number == 13 else width - 25.0) if team == 0 else (width - 25.0 if number == 13 else 25.0)
            return (abs(abs(x - attack_goal) - cfg["inside_forward_goal_distance_m"]) <= tolerance
                    and abs(z - expected_z) <= tolerance)
        return None

    for frame in trace.frames:
        if frame.get("phase") in excluded:
            continue
        players = _players(frame)
        for team in (0, 1):
            group = [p for p in players if p.get("team") == team]
            if len(group) != config["expected_per_team"]:
                incomplete += 1
                continue
            for player in group:
                if _intent_name(player) != "formation":
                    continue
                checked = role_target_ok(player, player["x"], player["z"])
                if checked is None:
                    unchecked += 1
                    continue
                target = player.get("target")
                if not isinstance(target, dict) or not _finite(target.get("x")) or not _finite(target.get("z")):
                    family.fail("formation role has no authoritative target", tick=frame.get("tick"),
                                player=_player_id(player), team=team, observed=player.get("target_status"))
                    continue
                evaluated += 1
                checked_numbers.add(player["number"])
                target_ok = role_target_ok(player, target["x"], target["z"])
                if target_ok:
                    target_good += 1
                else:
                    target_violation_examples.append({
                        "tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                        "player_id": _player_id(player), "team": team,
                        "number": player["number"], "target": target,
                    })
                if checked:
                    current_good += 1
    ratio = _ratio(target_good, evaluated)
    values = {
        "applicable": True,
        "evaluated_role_samples": evaluated,
        "target_role_samples": target_good,
        "target_role_ratio": ratio,
        "current_role_ratio_informational": _ratio(current_good, evaluated),
        "checked_player_numbers": sorted(checked_numbers),
        "unchecked_formation_samples": unchecked,
        "skipped_incomplete_team_samples": incomplete,
        "target_violation_examples": target_violation_examples[:family.max_examples],
    }
    if not evaluated:
        family.unmeasurable("no eligible Hurling sweeper/line formation targets")
    else:
        family.compare(ratio is not None and ratio >= cfg["min_target_role_ratio"],
                       "Hurling formation-target role ratio is below limit", observed=ratio,
                       threshold=cfg["min_target_role_ratio"])
    return family, values


def _half_shape_family(trace: Trace, config: dict[str, Any], family: Family,
                       cfg: dict[str, Any]) -> tuple[Family, dict[str, Any]]:
    excluded = set(cfg["excluded_phases"])
    half_x = config["pitch"]["half_x_m"]
    tolerance = cfg["tolerance_m"]
    expected = config["expected_per_team"]
    evaluated = 0
    violations = 0
    skipped = 0
    minimum_own = None
    minimum_opposite = None
    violation_examples: list[dict[str, Any]] = []
    for frame in trace.frames:
        if frame.get("phase") in excluded:
            continue
        players = _players(frame)
        for team in (0, 1):
            group = [p for p in players if p.get("team") == team]
            if len(group) != expected:
                skipped += 1
                continue
            evaluated += 1
            if team == 0:
                own = sum(p["x"] <= half_x + tolerance for p in group)
            else:
                own = sum(p["x"] >= half_x - tolerance for p in group)
            opposite = len(group) - own
            minimum_own = own if minimum_own is None else min(minimum_own, own)
            minimum_opposite = opposite if minimum_opposite is None else min(minimum_opposite, opposite)
            if own < cfg["min_players_per_half"] or opposite < cfg["min_players_per_half"]:
                violations += 1
                violation_examples.append({
                    "tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                    "team": team, "own_half": own, "opposite_half": opposite,
                    "threshold_per_half": cfg["min_players_per_half"],
                })
    ratio = _ratio(violations, evaluated)
    values = {"evaluated_team_samples": evaluated, "violating_team_samples": violations,
              "violation_ratio": ratio, "skipped_incomplete_team_samples": skipped,
              "minimum_own_half_players": minimum_own,
              "minimum_opposite_half_players": minimum_opposite,
              "violation_examples": violation_examples[:family.max_examples]}
    if evaluated == 0:
        family.unmeasurable("no full-lineup samples; half occupancy is unmeasured")
        return family, values
    family.compare(ratio is not None and ratio <= cfg["max_violation_ratio"],
                   "half-occupancy violation ratio exceeds limit", observed=ratio,
                   threshold=cfg["max_violation_ratio"])
    return family, values


def _six_shape_family(trace: Trace, config: dict[str, Any], family: Family,
                      cfg: dict[str, Any]) -> tuple[Family, dict[str, Any]]:
    pitch = config["pitch"]
    arc = pitch["arc_radius_m"]
    tolerance = cfg["tolerance_m"]
    expected = config["expected_per_team"]
    evaluated_players = 0
    violations = 0
    evaluated_frames = 0
    skipped_frames = 0
    violation_examples: list[dict[str, Any]] = []
    for frame in trace.frames:
        if frame.get("phase") != cfg["phase"]:
            continue
        players = _players(frame)
        if any(sum(p.get("team") == team for p in players) != expected for team in (0, 1)):
            skipped_frames += 1
            continue
        evaluated_frames += 1
        for player in players:
            team = player["team"]
            role = player.get("role")
            if role not in DEFENDER_ROLES | FORWARD_ROLES | MIDFIELD_ROLES:
                continue
            evaluated_players += 1
            attack_x = pitch["attack_goal_x_m"][team]
            defend_x = pitch["defend_goal_x_m"][team]
            attack_distance = _dist(player["x"], player["z"], attack_x, 0.0)
            defend_distance = _dist(player["x"], player["z"], defend_x, 0.0)
            if role in DEFENDER_ROLES:
                valid = defend_distance <= arc + tolerance
                expectation = f"inside defensive arc <= {arc + tolerance} m"
            elif role in FORWARD_ROLES:
                valid = attack_distance <= arc + tolerance
                expectation = f"inside attacking arc <= {arc + tolerance} m"
            else:
                valid = attack_distance > arc - tolerance and defend_distance > arc - tolerance
                expectation = f"outside both arcs (> {arc - tolerance} m)"
            if not valid:
                violations += 1
                violation_examples.append({
                    "tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                    "player_id": _player_id(player), "team": team, "role": role,
                    "attack_arc_distance_m": attack_distance,
                    "defend_arc_distance_m": defend_distance, "threshold": expectation,
                })
    ratio = _ratio(violations, evaluated_players)
    values = {"evaluated_restart_frames": evaluated_frames,
              "skipped_incomplete_restart_frames": skipped_frames,
              "evaluated_players": evaluated_players, "violations": violations,
              "violation_ratio": ratio,
              "violation_examples": violation_examples[:family.max_examples]}
    if evaluated_frames == 0 or evaluated_players == 0:
        family.unmeasurable("no full-lineup centreBallUp samples; 6-6-6 occupancy is unmeasured")
        return family, values
    family.compare(ratio is not None and ratio <= cfg["max_violation_ratio"],
                   "6-6-6 role-zone violation ratio exceeds limit", observed=ratio,
                   threshold=cfg["max_violation_ratio"])
    return family, values


def _distribution(values: Iterable[float]) -> dict[str, Any]:
    items = [float(value) for value in values]
    if not items:
        return {"count": 0, "min": None, "mean": None, "p50": None, "p95": None, "max": None}
    return {
        "count": len(items), "min": min(items), "mean": _mean(items),
        "p50": _percentile(items, 0.50), "p95": _percentile(items, 0.95), "max": max(items),
    }


def _defensive_coverage_family(trace: Trace, config: dict[str, Any],
                               max_examples: int) -> tuple[Family, dict[str, Any]]:
    cfg = config["defensive_coverage"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    marking_intents = {str(intent).lower().replace("-", "_")
                       for intent in config["marking"]["intents"]}
    tolerance = config["marking"]["tolerance_m"]
    marking_deltas: list[float] = []
    cover_deltas: list[float] = []
    examples: list[dict[str, Any]] = []
    for frame in trace.frames:
        players = _players(frame)
        by_id = {_player_id(player): player for player in players}
        ball = frame.get("ball", {})
        possession_team = ball.get("possession_team")
        for player in players:
            intent = _intent_name(player)
            team = player.get("team")
            if team not in (0, 1):
                continue
            defend_goal = config["pitch"]["defend_goal_x_m"][team]
            delta: float | None = None
            kind = ""
            opponent_id: str | None = None
            if intent in marking_intents:
                assignment = player.get("target_player")
                opponent = by_id.get(assignment.get("id")) if isinstance(assignment, dict) else None
                if opponent is None or opponent.get("team") == team:
                    continue
                kind = "executed_marking"
                opponent_id = _player_id(opponent)
                delta = _goal_side_delta(player["x"], opponent["x"], defend_goal)
                marking_deltas.append(delta)
            elif intent == "cover" and possession_team not in (None, team) and _finite(ball.get("x")):
                target = player.get("target")
                if not isinstance(target, dict) or not _finite(target.get("x")):
                    family.fail("defensive cover has no authoritative target", tick=frame.get("tick"),
                                player=_player_id(player), team=team)
                    continue
                kind = "cover_target"
                delta = _goal_side_delta(target["x"], ball["x"], defend_goal)
                cover_deltas.append(delta)
            if delta is not None and delta < -tolerance:
                examples.append({
                    "tick": frame.get("tick"), "time_seconds": frame.get("time_seconds"),
                    "player_id": _player_id(player), "team": team, "kind": kind,
                    "opponent_id": opponent_id, "goal_side_delta_m": delta,
                    "shortfall_beyond_tolerance_m": max(0.0, -delta - tolerance),
                })

    def values_for(deltas: list[float]) -> dict[str, Any]:
        good = sum(delta >= -tolerance for delta in deltas)
        shortfalls = [max(0.0, -delta - tolerance) for delta in deltas]
        return {
            "samples": len(deltas),
            "goal_side_ratio": _ratio(good, len(deltas)),
            "goal_side_delta_m": _distribution(deltas),
            "shortfall_beyond_tolerance_m": _distribution(shortfalls),
            "mean_shortfall_m": _mean(shortfalls),
        }

    marking = values_for(marking_deltas)
    cover = values_for(cover_deltas)
    values = {
        "tolerance_m": tolerance,
        "executed_marking": marking,
        "cover_targets": cover,
        "unsuitable_position_examples": examples[:max_examples],
    }
    if not marking_deltas and not cover_deltas:
        family.unmeasurable("no executed marking or defensive-cover samples")
        return family, values
    for label, measured in (("executed marking", marking), ("defensive cover target", cover)):
        if not measured["samples"]:
            continue
        family.compare(measured["goal_side_ratio"] >= cfg["min_current_goal_side_ratio"],
                       f"{label} goal-side ratio is below limit",
                       observed=measured["goal_side_ratio"], threshold=cfg["min_current_goal_side_ratio"])
        family.compare(measured["mean_shortfall_m"] <= cfg["max_mean_goal_side_shortfall_m"],
                       f"{label} mean goal-side shortfall exceeds limit",
                       observed=measured["mean_shortfall_m"],
                       threshold=cfg["max_mean_goal_side_shortfall_m"])
    return family, values


def _transition_recovery_family(trace: Trace, config: dict[str, Any],
                                max_examples: int) -> tuple[Family, dict[str, Any]]:
    """Measure defender recovery and account for restart-shape coverage.

    Possession loss starts the recovery window, including when the ball is loose
    before the new carrier appears. Only defensive roles contribute to goal-side
    geometry; formation width of the whole team is not a recovery defect score.
    """
    cfg = config["transition_recovery"]
    family = Family(cfg["gate"], cfg["basis"], max_examples)
    restart_phases = set(cfg["restart_phases"])
    live_phases = set(cfg["live_phases"])
    window = cfg["recovery_window_seconds"]
    tolerance = cfg["goal_side_tolerance_m"]
    frames = trace.frames
    turnovers: list[dict[str, Any]] = []
    last_possession_team: Any = None
    pending_loss: tuple[int, dict[str, Any]] | None = None
    restart_phase_samples: dict[str, int] = {}
    restart_durations: list[float] = []
    restart_examples: list[dict[str, Any]] = []
    restart_start: dict[str, Any] | None = None
    open_restarts = 0
    covered_restart_phases: set[str] = set()
    uncovered_restart_phases: dict[str, int] = {}

    shape_cfg = config["shape"]
    shape_scenarios = shape_cfg.get("applicable_scenarios")
    shape_scenario_ok = not shape_scenarios or trace.header.get("scenario") in shape_scenarios

    for index, frame in enumerate(frames):
        ball = frame.get("ball", {})
        team = ball.get("possession_team")
        if team in (0, 1):
            if last_possession_team in (0, 1) and team != last_possession_team:
                start_index, start_frame = pending_loss or (index, frame)
                turnovers.append({
                    "index": start_index, "frame": start_frame,
                    "detected_index": index, "detected_frame": frame,
                    "from": last_possession_team, "to": team,
                })
                pending_loss = None
            elif last_possession_team in (0, 1):
                # A loose-ball interval followed by the same team regaining it
                # is not a turnover.
                pending_loss = None
            last_possession_team = team
        elif last_possession_team in (0, 1) and pending_loss is None:
            pending_loss = (index, frame)

        phase = frame.get("phase")
        if phase in restart_phases:
            restart_phase_samples[phase] = restart_phase_samples.get(phase, 0) + 1
            if restart_start is None:
                restart_start = {"index": index, "time": frame.get("time_seconds"),
                                 "tick": frame.get("tick"), "phase": phase}
            shape_phase_ok = False
            if shape_scenario_ok:
                if shape_cfg["type"] == "six_six_six_restart":
                    shape_phase_ok = phase == shape_cfg.get("phase")
                else:
                    shape_phase_ok = phase not in set(shape_cfg.get("excluded_phases", []))
            if shape_phase_ok:
                covered_restart_phases.add(phase)
            else:
                uncovered_restart_phases[phase] = uncovered_restart_phases.get(phase, 0) + 1
        elif restart_start is not None:
            start_time = restart_start["time"]
            end_time = frame.get("time_seconds")
            if phase in live_phases and _finite(start_time) and _finite(end_time) and end_time >= start_time:
                duration = end_time - start_time
                restart_durations.append(duration)
                restart_examples.append({
                    "start_tick": restart_start["tick"], "end_tick": frame.get("tick"),
                    "phase": restart_start["phase"], "observed_seconds": duration,
                })
            else:
                open_restarts += 1
            restart_start = None
    if restart_start is not None:
        open_restarts += 1

    def recovery_snapshot(frame: dict[str, Any], team: int) -> dict[str, Any] | None:
        ball = frame.get("ball", {})
        if not _finite(ball.get("x")) or not _finite(ball.get("z")):
            return None
        defenders = [player for player in _players(frame)
                     if player.get("team") == team and player.get("role") in DEFENDER_ROLES]
        if not defenders:
            return None
        defend_goal = config["pitch"]["defend_goal_x_m"][team]
        deltas = [_goal_side_delta(player["x"], ball["x"], defend_goal) for player in defenders]
        shortfalls = [max(0.0, -delta - tolerance) for delta in deltas]
        return {
            "defender_samples": len(defenders),
            "goal_side_ratio": _ratio(sum(delta >= -tolerance for delta in deltas), len(deltas)),
            "mean_shortfall_m": _mean(shortfalls),
            "mean_distance_to_ball_m": _mean(
                _dist(player["x"], player["z"], ball["x"], ball["z"]) for player in defenders
            ),
            "deltas": deltas,
            "shortfalls": shortfalls,
        }

    initial_deltas: list[float] = []
    recovery_deltas: list[float] = []
    initial_shortfalls: list[float] = []
    recovery_shortfalls: list[float] = []
    recovery_distances: list[float] = []
    actual_windows: list[float] = []
    incomplete_recoveries = 0
    recovery_intent_counts: dict[str, int] = {}
    turnover_examples: list[dict[str, Any]] = []
    for turnover in turnovers:
        index = turnover["index"]
        frame = turnover["frame"]
        start_time = frame.get("time_seconds")
        defending_team = turnover["from"]
        initial = recovery_snapshot(frame, defending_team)
        recovery_index = next((candidate for candidate in range(index + 1, len(frames))
                               if _finite(frames[candidate].get("time_seconds"))
                               and _finite(start_time)
                               and frames[candidate]["time_seconds"] - start_time >= window
                               and frames[candidate].get("phase") in live_phases), None)
        recovery = (recovery_snapshot(frames[recovery_index], defending_team)
                    if recovery_index is not None else None)
        if initial is None or recovery is None or recovery_index is None:
            incomplete_recoveries += 1
            continue
        recovery_frame = frames[recovery_index]
        actual_window = recovery_frame["time_seconds"] - start_time
        actual_windows.append(actual_window)
        initial_deltas.extend(initial["deltas"])
        recovery_deltas.extend(recovery["deltas"])
        initial_shortfalls.extend(initial["shortfalls"])
        recovery_shortfalls.extend(recovery["shortfalls"])
        if recovery["mean_distance_to_ball_m"] is not None:
            recovery_distances.append(recovery["mean_distance_to_ball_m"])
        for player in _players(recovery_frame):
            if player.get("team") != defending_team:
                continue
            intent = _intent_name(player)
            recovery_intent_counts[intent] = recovery_intent_counts.get(intent, 0) + 1
        if len(turnover_examples) < max_examples:
            turnover_examples.append({
                "start_tick": frame.get("tick"), "start_time_seconds": start_time,
                "detected_tick": turnover["detected_frame"].get("tick"),
                "from_team": defending_team, "to_team": turnover["to"],
                "recovery_tick": recovery_frame.get("tick"),
                "recovery_time_seconds": recovery_frame.get("time_seconds"),
                "actual_window_seconds": actual_window,
                "initial": {key: value for key, value in initial.items()
                            if key not in ("deltas", "shortfalls")},
                "recovery": {key: value for key, value in recovery.items()
                             if key not in ("deltas", "shortfalls")},
            })

    if not turnovers:
        family.unmeasurable("no sampled possession turnovers; defensive recovery is unmeasured")
    if incomplete_recoveries:
        family.unmeasurable(f"{incomplete_recoveries} turnover windows lack complete defender/live-phase samples")
    if not restart_phase_samples:
        family.unmeasurable("no sampled restart phases; restart shape is unmeasured")
    if open_restarts:
        family.unmeasurable(f"{open_restarts} restart intervals are open or lack a valid live-phase endpoint")
    for phase in sorted(uncovered_restart_phases):
        family.unmeasurable(f"restart phase {phase!r} has no applicable sport/scenario shape metric")

    def pooled(deltas: list[float], shortfalls: list[float]) -> dict[str, Any]:
        return {
            "defender_samples": len(deltas),
            "goal_side_ratio": _ratio(sum(delta >= -tolerance for delta in deltas), len(deltas)),
            "goal_side_delta_m": _distribution(deltas),
            "shortfall_beyond_tolerance_m": _distribution(shortfalls),
            "mean_shortfall_m": _mean(shortfalls),
        }

    initial_pooled = pooled(initial_deltas, initial_shortfalls)
    recovery_pooled = pooled(recovery_deltas, recovery_shortfalls)
    if recovery_deltas:
        family.compare(recovery_pooled["goal_side_ratio"] >= cfg["min_recovery_goal_side_ratio"],
                       "post-turnover defender goal-side ratio is below limit",
                       observed=recovery_pooled["goal_side_ratio"],
                       threshold=cfg["min_recovery_goal_side_ratio"])
        family.compare(recovery_pooled["mean_shortfall_m"] <= cfg["max_mean_goal_side_shortfall_m"],
                       "post-turnover defender mean goal-side shortfall exceeds limit",
                       observed=recovery_pooled["mean_shortfall_m"],
                       threshold=cfg["max_mean_goal_side_shortfall_m"])
    values = {
        "turnover_count": len(turnovers),
        "complete_recovery_windows": len(actual_windows),
        "incomplete_recovery_windows": incomplete_recoveries,
        "configured_recovery_window_seconds": window,
        "actual_recovery_window_seconds": _distribution(actual_windows),
        "goal_side_tolerance_m": tolerance,
        "initial_defenders": initial_pooled,
        "recovery_defenders": recovery_pooled,
        "recovery_mean_shortfall_change_m": (
            recovery_pooled["mean_shortfall_m"] - initial_pooled["mean_shortfall_m"]
            if recovery_pooled["mean_shortfall_m"] is not None
            and initial_pooled["mean_shortfall_m"] is not None else None
        ),
        "recovery_defender_distance_to_ball_m": _distribution(recovery_distances),
        "recovery_intent_counts": recovery_intent_counts,
        "turnover_examples": turnover_examples,
        "restart_phase_samples": restart_phase_samples,
        "restart_phases_covered_by_shape_metric": sorted(covered_restart_phases),
        "restart_phase_samples_without_shape_metric": uncovered_restart_phases,
        "closed_restart_intervals": len(restart_durations),
        "open_restart_intervals": open_restarts,
        "restart_duration_seconds_sampled_informational": _distribution(restart_durations),
        "restart_examples": restart_examples[:20],
        "duration_precision": "sampled_interval_estimates_not_continuous_proof",
    }
    return family, values


def _participation_family(trace: Trace, config: dict[str, Any],
                          max_examples: int) -> tuple[Family, dict[str, Any]]:
    """Descriptive contest/disposal evidence, deliberately without quotas."""
    cfg = config["participation"]
    family = Family(False, cfg["basis"], max_examples)
    contest_intents = {str(intent).lower().replace("-", "_") for intent in cfg["contest_intents"]}
    disposal_intents = {str(intent).lower().replace("-", "_") for intent in cfg["disposal_intents"]}
    receiver_intents = {str(intent).lower().replace("-", "_") for intent in cfg["receiver_disposal_intents"]}
    windup_intents = {str(intent).lower().replace("-", "_") for intent in cfg.get("disposal_windup_intents", [])}
    intent_counts: dict[str, int] = {}
    intent_players: dict[str, set[str]] = {}
    phase_counts: dict[str, dict[str, int]] = {}
    contest_counts: dict[str, int] = {}
    contest_players: set[str] = set()
    disposal_counts: dict[str, int] = {}
    disposal_players: set[str] = set()
    windup_counts: dict[str, int] = {}
    windup_players: set[str] = set()
    receiver_samples = 0
    receiver_assignments = 0
    structured_event_counts: dict[str, int] = {}
    native_event_text_counts: dict[str, int] = {}
    for frame in trace.frames:
        phase = str(frame.get("phase"))
        phase_counts.setdefault(phase, {})
        players = _players(frame)
        by_id = {_player_id(player): player for player in players}
        for player in players:
            pid = _player_id(player)
            intent = _intent_name(player)
            intent_counts[intent] = intent_counts.get(intent, 0) + 1
            intent_players.setdefault(intent, set()).add(pid)
            phase_counts[phase][intent] = phase_counts[phase].get(intent, 0) + 1
            if intent in contest_intents:
                contest_counts[intent] = contest_counts.get(intent, 0) + 1
                contest_players.add(pid)
            if intent in windup_intents:
                windup_counts[intent] = windup_counts.get(intent, 0) + 1
                windup_players.add(pid)
            if intent in disposal_intents:
                disposal_counts[intent] = disposal_counts.get(intent, 0) + 1
                disposal_players.add(pid)
                if intent in receiver_intents:
                    receiver_samples += 1
                    assignment = player.get("target_player")
                    if player.get("assignment_status") == "observed" and isinstance(assignment, dict):
                        receiver = by_id.get(assignment.get("id"))
                        if receiver is not None and receiver.get("team") == player.get("team"):
                            receiver_assignments += 1
                        else:
                            family.fail("disposal receiver does not resolve to an active teammate",
                                        tick=frame.get("tick"), player=pid, observed=assignment)
                    elif player.get("assignment_status") not in ("not_applicable", "unavailable"):
                        family.fail("disposal receiver assignment evidence is invalid",
                                    tick=frame.get("tick"), player=pid,
                                    observed=player.get("assignment_status"))
        events = frame.get("events")
        if isinstance(events, list):
            for event in events:
                if isinstance(event, dict) and isinstance(event.get("type"), str):
                    name = event["type"]
                    structured_event_counts[name] = structured_event_counts.get(name, 0) + 1
        elif isinstance(frame.get("event"), str) and frame["event"] not in ("", "none"):
            text = frame["event"]
            native_event_text_counts[text] = native_event_text_counts.get(text, 0) + 1
    contest_samples = sum(contest_counts.values())
    disposal_samples = sum(disposal_counts.values())
    if not contest_samples:
        family.unmeasurable("no authoritative contest-participation intents were sampled")
    if not disposal_samples:
        family.unmeasurable("no authoritative disposal decisions were sampled")
    values = {
        "interpretation": "descriptive_sampled_decision_census_only_no_artificial_participation_or_disposal_quota",
        "evidence_precision": "sampled_decisions_not_a_complete_event_census; windups_and_event_text_are_not_completed_disposals",
        "intent_sample_counts": intent_counts,
        "intent_unique_player_counts": {key: len(value) for key, value in intent_players.items()},
        "phase_intent_counts": phase_counts,
        "contest_samples": contest_samples,
        "contest_intent_counts": contest_counts,
        "contest_unique_players": len(contest_players),
        "disposal_samples": disposal_samples,
        "disposal_intent_counts": disposal_counts,
        "disposal_unique_players": len(disposal_players),
        "disposal_windup_samples": sum(windup_counts.values()),
        "disposal_windup_intent_counts": windup_counts,
        "disposal_windup_unique_players": len(windup_players),
        "receiver_disposal_samples": receiver_samples,
        "resolved_receiver_assignments": receiver_assignments,
        "resolved_receiver_assignment_ratio_informational": _ratio(receiver_assignments, receiver_samples),
        "structured_event_counts": structured_event_counts,
        "native_event_text_counts_not_structured_types": native_event_text_counts,
    }
    return family, values


def _ownership_family(trace: Trace, max_examples: int) -> tuple[Family, dict[str, Any]]:
    family = Family(True, "exactly one authoritative tactical owner for every measured active player/tick, including holds; explicit early-return gaps are unmeasurable and physics owners never substitute", max_examples)
    if _observations_disabled(trace):
        family.unmeasurable("tactical observations are disabled; ownership and decision multiplicity are not measured")
        return family, {"evaluated": False, "all_tick_audit": deepcopy(trace.header.get("ownership_audit"))}
    conflicts = 0
    missing = 0
    early_returns = 0
    pending_statuses = 0
    invalid_statuses = 0
    decision_conflicts = 0
    duplicate_observations = 0
    owned_samples = 0
    early_examples: list[dict[str, Any]] = []
    for frame in trace.frames:
        for player in _players(frame):
            owners = player.get("movement_owners")
            physics = player.get("physics_owners", [])
            if not isinstance(owners, list) or not isinstance(physics, list):
                continue
            intent = _intent_name(player)
            decision_count = player.get("decision_count")
            status = player.get("movement_observation_status")
            tick = frame.get("tick")
            pid = _player_id(player)
            if type(decision_count) is int and decision_count > 1:
                decision_conflicts += 1
                family.fail("multiple authoritative decisions in a sampled player/tick",
                            tick=tick, player=pid,
                            observed=decision_count, threshold=1, intent=intent)
            duplicates = player.get("duplicate_decision_observations")
            if type(duplicates) is int:
                duplicate_observations += duplicates
            if owners:
                owned_samples += 1
            if len(owners) > 1:
                conflicts += 1
                family.fail("multiple tactical owners in a sampled frame, including stationary holds",
                            tick=tick, player=pid, team=player.get("team"),
                            observed=owners, threshold=1, intent=intent)

            contradictory = ((status == "recorded" and
                              (type(decision_count) is not int or decision_count <= 0 or not owners))
                             or (status in ("missing_after_full_tick", "not_reached_early_return")
                                 and (decision_count != 0 or bool(owners))))
            if contradictory:
                invalid_statuses += 1
                family.fail("movement observation status contradicts decisions/owners",
                            tick=tick, player=pid, observed=status,
                            decision_count=decision_count, movement_owners=owners)
            elif status == "not_reached_early_return":
                early_returns += 1
                if len(early_examples) < max_examples:
                    early_examples.append({
                        "tick": tick, "player_id": pid, "intent": intent,
                        "decision_tick": player.get("decision_tick"),
                        "decision_age_ticks": player.get("decision_age_ticks"),
                        "reason": player.get("movement_observation_reason"),
                    })
            elif status == "pending":
                pending_statuses += 1
                family.fail("simulation tick was not finalized by the observation producer",
                            tick=tick, player=pid, observed=status, threshold="finalized")
            elif status == "missing_after_full_tick":
                missing += 1
                family.fail("active player has no recorded tactical owner after a full tick",
                            tick=tick, player=pid, observed=player.get("intent"),
                            threshold=1, physics_owners=physics)
            elif status is None and not owners:
                # Legacy traces have no coverage metadata: an empty owner array
                # remains a conservative failure, never an assumed early return.
                missing += 1
                family.fail("active player has no recorded tactical owner in a sampled frame; legacy tick-coverage metadata is absent",
                            tick=tick, player=pid, observed=player.get("intent"),
                            threshold=1, physics_owners=physics)
            elif status == "recorded":
                pass
            elif status is not None and status not in MOVEMENT_OBSERVATION_STATUSES:
                invalid_statuses += 1
                family.fail("unknown movement observation status", tick=tick, player=pid,
                            observed=status)
            elif status in ("disabled", "not_applicable"):
                invalid_statuses += 1
                family.fail("inactive/disabled observation status on an enabled active player",
                            tick=tick, player=pid, observed=status)
    if early_returns:
        family.unmeasurable(
            f"{early_returns} sampled active player/tick ownership measurements were not reached "
            "because the simulation returned early"
        )
    if owned_samples == 0:
        family.unmeasurable("no active player ownership samples")
    audit = trace.header.get("ownership_audit")
    if not isinstance(audit, dict):
        family.fail("all-tick ownership audit is missing")
        audit_values: dict[str, Any] = {"status": "missing"}
    else:
        audit_values = deepcopy(audit)
        if audit.get("coverage") != "all_simulation_ticks":
            family.fail("ownership audit does not cover every simulation tick",
                        observed=audit.get("coverage"), threshold="all_simulation_ticks")
        if audit.get("ticks_evaluated") != trace.header.get("ticks"):
            family.fail("ownership audit does not cover the configured tick count",
                        observed=audit.get("ticks_evaluated"), threshold=trace.header.get("ticks"))
        for field, message, sampled in (
                ("missing_owner_samples", "all-tick audit recorded missing movement owners", missing),
                ("multiple_owner_samples", "all-tick audit recorded multiple movement owners", conflicts)):
            count = audit.get(field)
            if type(count) is int and count > 0:
                family.fail(message, observed=count, threshold=0)
            if type(count) is int and sampled > count:
                family.fail("sampled ownership violations exceed the all-tick audit count",
                            observed=sampled, threshold=count, field=field)
        early_count = audit.get("early_return_owner_samples", 0)
        if type(early_count) is int and early_count > 0:
            family.unmeasurable(
                f"all-tick audit recorded {early_count} owner measurements not reached after early returns"
            )
        if type(early_count) is int and early_returns > early_count:
            family.fail("sampled early-return gaps exceed the all-tick audit count",
                        observed=early_returns, threshold=early_count,
                        field="early_return_owner_samples")
        for field, sampled, message in (
                ("pending_observation_samples", pending_statuses,
                 "all-tick audit recorded unfinalized observation statuses"),
                ("invalid_observation_status_samples", invalid_statuses,
                 "all-tick audit recorded invalid observation statuses")):
            count = audit.get(field, 0)
            if type(count) is int and count > 0:
                family.fail(message, observed=count, threshold=0)
            if type(count) is int and sampled > count:
                family.fail("sampled observation-status failures exceed the all-tick audit count",
                            observed=sampled, threshold=count, field=field)
        multiplicity_status = audit.get("decision_multiplicity_status")
        multiplicity = audit.get("multiple_decision_samples")
        if multiplicity_status == "measured" and type(multiplicity) is int:
            if multiplicity > 0:
                family.fail("all-tick audit recorded multiple authoritative decisions",
                            observed=multiplicity, threshold=0)
            if decision_conflicts > multiplicity:
                family.fail("sampled decision conflicts exceed the all-tick audit count",
                            observed=decision_conflicts, threshold=multiplicity)
        elif multiplicity_status != "measured":
            family.unmeasurable("same-owner sequential decision multiplicity is not measured by this exporter")
        violations = audit.get("violations")
        for violation in (violations if isinstance(violations, list) else [])[:max_examples]:
            if not isinstance(violation, dict):
                continue
            kind = violation.get("kind")
            if kind == "owner_unmeasurable_early_return":
                # Counts and located examples remain in values/all_tick_audit;
                # do not turn one branch census into hundreds of duplicate reasons.
                continue
            family.fail("located all-tick ownership violation", tick=violation.get("tick"),
                        player=violation.get("player_id"), observed=kind,
                        threshold="exactly_one_owner", owners=violation.get("owners"),
                        observation_status=violation.get("observation_status"))
    return family, {"owned_player_samples": owned_samples,
                    "sampled_multiple_owner_conflicts": conflicts,
                    "sampled_missing_owner_samples": missing,
                    "sampled_early_return_owner_samples": early_returns,
                    "sampled_pending_observation_status_samples": pending_statuses,
                    "sampled_invalid_observation_status_samples": invalid_statuses,
                    "sampled_multiple_decision_conflicts": decision_conflicts,
                    "sampled_duplicate_decision_observations": duplicate_observations,
                    "early_return_examples": early_examples,
                    "early_return_examples_truncated": max(0, early_returns - len(early_examples)),
                    "all_tick_audit": audit_values}


def _merge_config(base: dict[str, Any], override: dict[str, Any]) -> None:
    for key, value in override.items():
        if isinstance(value, dict) and isinstance(base.get(key), dict):
            _merge_config(base[key], value)
        else:
            base[key] = deepcopy(value)


def analyze_trace(trace: Trace, thresholds: dict[str, Any], *,
                  sport_config: dict[str, Any] | None = None,
                  thresholds_sha256: str | None = None) -> dict[str, Any]:
    """Analyze one trace and return a tactical-only report.

    Final acceptance is deliberately separate and remains incomplete until the
    required video, other evidence families and human review are supplied.
    """
    sport = trace.header.get("sport")
    if sport not in thresholds.get("sports", {}):
        raise ValueError(f"no thresholds for sport {sport!r}")
    config = deepcopy(sport_config or thresholds["sports"][sport])
    overrides = config.pop("scenario_overrides", {})
    scenario = trace.header.get("scenario")
    _merge_config(config, overrides.get(scenario, {}))
    max_examples = thresholds.get("max_failure_examples", 50)
    telemetry = _telemetry_family(trace, config, max_examples)
    families = {
        "telemetry": telemetry.result({"sample_count": len(trace.frames),
                                       "validation_error_count": len(trace.errors),
                                       "diagnostic_only": _is_diagnostic(trace),
                                       "provenance": _provenance(trace)}),
    }
    unavailable_reason: str | None = None
    unavailable_basis = ""
    if trace.errors:
        # Never run arithmetic over malformed/missing authoritative fields.
        # The hard telemetry failure is readable and every other family says
        # explicitly why it produced no measurement.
        unavailable_reason = "telemetry schema validation failed; derived evidence is untrusted"
        unavailable_basis = "not evaluated because authoritative telemetry schema validation failed"
    elif _observations_disabled(trace):
        unavailable_reason = "tactical observations are disabled; derived tactical evidence is not measured"
        unavailable_basis = "not evaluated because observations were disabled for an A/B diagnostic"
    if unavailable_reason is not None:
        gates = {
            "spacing": config["spacing"]["gate"], "cluster": config["cluster"]["gate"],
            "support": config["support"]["gate"], "marking": config["marking"]["gate"],
            "shape": config["shape"]["gate"], "movement_ownership": True,
            "defensive_coverage": config["defensive_coverage"]["gate"],
            "transition_recovery": config["transition_recovery"]["gate"],
            "contest_disposal": False,
        }
        for name, gate in gates.items():
            family = Family(gate, unavailable_basis, max_examples)
            family.unmeasurable(unavailable_reason)
            families[name] = family.result({"evaluated": False})
    else:
        spacing = _spacing_family(trace, config, max_examples)
        support, support_values = _support_family(trace, config, max_examples)
        marking, marking_values = _marking_family(trace, config, max_examples)
        shape, shape_values = _shape_family(trace, config, max_examples)
        ownership, ownership_values = _ownership_family(trace, max_examples)
        defensive, defensive_values = _defensive_coverage_family(trace, config, max_examples)
        recovery, recovery_values = _transition_recovery_family(trace, config, max_examples)
        participation, participation_values = _participation_family(trace, config, max_examples)
        cluster, cluster_values = _cluster_family(trace, config, max_examples)
        families.update({
            "spacing": spacing.result(spacing_values(trace, config)),
            "cluster": cluster.result(cluster_values),
            "support": support.result(support_values),
            "marking": marking.result(marking_values),
            "shape": shape.result(shape_values),
            "movement_ownership": ownership.result(ownership_values),
            "defensive_coverage": defensive.result(defensive_values),
            "transition_recovery": recovery.result(recovery_values),
            "contest_disposal": participation.result(participation_values),
        })
    failed_gates = [name for name, family in families.items()
                    if family["gate"] and family["status"] == "fail"]
    incomplete_gates = [name for name, family in families.items()
                        if family["gate"] and (family["status"] == "unmeasurable" or
                                               (family["status"] == "skipped" and
                                                not family.get("skip_not_applicable", False)))]
    provisional_failures = [name for name, family in families.items()
                            if not family["gate"] and family["status"] == "fail"]
    provisional_incomplete = [name for name, family in families.items()
                              if not family["gate"] and (family["status"] == "unmeasurable" or
                                                         (family["status"] == "skipped" and
                                                          not family.get("skip_not_applicable", False)))]
    skipped_families = [name for name, family in families.items()
                        if family["status"] == "skipped" and not family.get("skip_not_applicable", False)]
    not_applicable_families = [name for name, family in families.items()
                               if family["status"] == "skipped" and family.get("skip_not_applicable", False)]
    calibration = thresholds.get("calibration_review", {})
    calibration_approved = (calibration.get("status") == "approved"
                            and calibration.get("approved") is True)
    incomplete_reasons = incomplete_gates + provisional_failures + provisional_incomplete
    if not calibration_approved:
        incomplete_reasons.append("human positive/negative threshold calibration is pending")
    diagnostic = _is_diagnostic(trace)
    if diagnostic:
        incomplete_reasons.append("diagnostic/dirty-worktree evidence cannot satisfy a calibrated gate")
    tactical_status = ("fail" if failed_gates else
                       "incomplete" if diagnostic or incomplete_reasons else "pass")
    report: dict[str, Any] = {
        "schema": REPORT_SCHEMA,
        "scope": "deterministic_tactical_telemetry_only",
        "sport": sport,
        "scenario": trace.header.get("scenario"),
        "seed": trace.header.get("seed"),
        "ruleset": trace.header.get("ruleset"),
        "configuration": trace.header.get("configuration"),
        "diagnostic_only": diagnostic,
        "source": {"telemetry_sha256": trace.sha256,
                   "commit": trace.header.get("source_commit")},
        "artifacts": {
            "artifact_hashes": deepcopy(trace.header.get("artifact_hashes", {})),
            "tool_hashes": deepcopy(trace.header.get("tool_hashes", {})),
        },
        "thresholds": {
            "version": thresholds.get("version"),
            "schema": thresholds.get("schema"),
            "calibration": thresholds.get("calibration"),
            "calibration_review": calibration,
            "sha256": thresholds_sha256,
        },
        "metrics": families,
        "tactical_gate": {
            "status": tactical_status,
            "failed_gates": failed_gates,
            "incomplete_gates": incomplete_gates,
            "provisional_family_failures_not_gating": provisional_failures,
            "provisional_family_incomplete_not_gating": provisional_incomplete,
            "skipped_families_not_applicable": not_applicable_families,
            "skipped_families_missing_evidence": skipped_families,
            "incomplete_reasons": incomplete_reasons,
            "interpretation": "Headless tactical screening only; provisional/unmeasurable evidence is incomplete, not a pass or visual/device acceptance.",
        },
    }
    return finalize_acceptance(report)


def _default_evidence() -> dict[str, Any]:
    return {
        "continuous_video": {"status": "not_captured", "required": True},
        "motion_contact": {"status": "not_run", "required": True},
        "ball_physics": {"status": "not_run", "required": True},
        "camera_readability": {"status": "not_run", "required": True},
        "target_device_performance": {"status": "not_run", "required": True},
        "human_review": {"status": "pending", "approved": False, "required": True},
    }


def _human_review_missing(review: Any) -> list[str]:
    if not isinstance(review, dict):
        return ["human_review must be an object", "reviewer", "date", "verdict", "rubric", "linked_evidence"]
    missing: list[str] = []
    if not isinstance(review.get("reviewer"), str) or not review["reviewer"].strip():
        missing.append("reviewer")
    try:
        date.fromisoformat(review.get("date", ""))
    except (TypeError, ValueError):
        missing.append("date (ISO YYYY-MM-DD)")
    if not isinstance(review.get("verdict"), str) or review["verdict"].strip().lower() not in (
            "approved", "accepted", "pass"):
        missing.append("approving verdict")
    rubric = review.get("rubric")
    if not ((isinstance(rubric, str) and rubric.strip()) or
            (isinstance(rubric, dict) and rubric)):
        missing.append("sport-specific rubric")
    linked = next((review.get(key) for key in ("linked_evidence", "evidence_links", "evidence")
                   if review.get(key) is not None), None)
    if not ((isinstance(linked, str) and linked.strip()) or
            (isinstance(linked, (list, dict)) and linked)):
        missing.append("linked_evidence")
    if review.get("status") != "approved" or review.get("approved") is not True:
        missing.insert(0, "approved status and approved=true")
    return missing


_AUTOMATED_EVIDENCE_STATUSES = {
    "pass", "fail", "incomplete", "unmeasurable", "not_run", "not_captured", "pending",
}


def _automated_evidence_errors(name: str, item: Any, report: dict[str, Any]) -> list[str]:
    """Return reasons an automated evidence item cannot support acceptance.

    A bare {"status": "pass"} is not provenance. Full acceptance needs an
    exact, non-diagnostic, full-scope artifact bundle linked to this report's
    sport and source commit. Observed failures remain failures even if their
    metadata is incomplete; these checks only withhold unearned passes.
    """
    if not isinstance(item, dict):
        return [f"{name} must be an object"]
    errors: list[str] = []
    status = item.get("status")
    if status not in _AUTOMATED_EVIDENCE_STATUSES:
        errors.append(f"{name} has unknown status {status!r}")
    if status != "pass":
        return errors
    if not isinstance(item.get("schema"), str) or not item["schema"].strip():
        errors.append(f"{name} pass requires a schema")
    if item.get("required") is not True:
        errors.append(f"{name} pass requires required=true")
    if item.get("sport") != report.get("sport"):
        errors.append(f"{name} sport does not match the acceptance report")
    commit = item.get("source_commit")
    expected_commit = report.get("source", {}).get("commit")
    if (not isinstance(commit, str) or not re.fullmatch(r"[0-9a-f]{40}", commit)
            or commit != expected_commit):
        errors.append(f"{name} source_commit does not match the exact report commit")
    if item.get("diagnostic_only") is not False:
        errors.append(f"{name} pass requires diagnostic_only=false")
    if item.get("acceptance_scope") != "full_acceptance":
        errors.append(f"{name} pass requires acceptance_scope=full_acceptance")
    hashes = item.get("artifact_hashes")
    if not isinstance(hashes, dict) or not hashes:
        errors.append(f"{name} pass requires non-empty artifact_hashes")
    else:
        for artifact, digest in hashes.items():
            if (not isinstance(artifact, str) or not artifact.strip()
                    or not isinstance(digest, str)
                    or not re.fullmatch(r"[0-9a-f]{64}", digest)):
                errors.append(f"{name} has an invalid artifact hash for {artifact!r}")
    return errors


def finalize_acceptance(report: dict[str, Any]) -> dict[str, Any]:
    """Fail closed when required evidence is absent; never auto-approve a human gate."""
    supplied = report.get("evidence")
    evidence_errors: list[str] = []
    if supplied is None:
        evidence = _default_evidence()
    elif isinstance(supplied, dict):
        evidence = _default_evidence()
        evidence.update(deepcopy(supplied))
    else:
        evidence = _default_evidence()
        evidence_errors.append("evidence must be an object")
    report["evidence"] = evidence
    requirements: dict[str, bool] = {
        "tactical_gate": (report.get("tactical_gate", {}).get("status") == "pass"
                          and report.get("diagnostic_only") is not True),
    }
    for name in ("continuous_video", "motion_contact", "ball_physics", "camera_readability",
                 "target_device_performance"):
        item = evidence.get(name)
        if not isinstance(item, dict):
            evidence_errors.append(f"{name} must be an object")
            requirements[name] = False
        else:
            item_errors = _automated_evidence_errors(name, item, report)
            evidence_errors.extend(item_errors)
            requirements[name] = item.get("status") == "pass" and not item_errors
    human_missing = _human_review_missing(evidence.get("human_review"))
    requirements["human_review"] = not human_missing
    failed: list[str] = []
    for name, passed in requirements.items():
        if passed:
            continue
        if name == "tactical_gate":
            if report.get("tactical_gate", {}).get("status") == "fail":
                failed.append(name)
        else:
            item = evidence.get(name)
            if isinstance(item, dict) and item.get("status") == "fail":
                failed.append(name)
    accepted = all(requirements.values())
    status = "accepted" if accepted else "failed" if failed else "incomplete"
    report["overall_acceptance"] = {
        "status": status,
        "accepted": accepted,
        "requirements": requirements,
        "failed_requirements": failed,
        "missing_requirements": [name for name, passed in requirements.items()
                                 if not passed and name not in failed],
        "evidence_errors": evidence_errors,
        "human_review_missing_fields": human_missing,
        "note": "Automation cannot supply human authenticity approval or substitute for missing evidence.",
    }
    return report
