#!/usr/bin/env python3
"""Validate am-sync-trace-v1 traces for alignment, dropped/duplicate samples,
authoritative/render separation, and event-relative contact timing."""
import argparse
import json
import math
import os
import sys

SCHEMA_VERSION = "am-sync-trace-v1"
EVENT_ONLY_KEYS = {"event_id", "event_type", "actor", "meta"}
RENDER_ONLY_KEYS = {"sample_id", "pose_drawn", "clip", "clip_time", "actor_pos", "prop_pos", "joints"}


def _dist3(a, b):
    return math.sqrt((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2)


def _vec3(value):
    """Return whether value is an unambiguous finite numeric 3D position."""
    return (isinstance(value, list) and len(value) == 3
            and all(isinstance(v, (int, float)) and not isinstance(v, bool)
                    and math.isfinite(v) for v in value))


POSITION_ROLE_VALUES = {
    "actor_pos_role": frozenset(("simulation_root_transformed", "rendered_root")),
    "prop_pos_role": frozenset((
        "rendered_prop", "carried_presentation", "loose_simulation_transformed",
        "mixed_carried_presentation_and_loose_simulation",
    )),
    "joints_role": frozenset(("rendered_joints", "rendered_bone_proxy", "not_captured")),
}
CONTACT_PROP_ROLES = frozenset(("rendered_prop",))
CONTACT_JOINT_ROLES = frozenset(("rendered_joints", "rendered_bone_proxy"))


def _validate_coordinate_spaces(trace, errors, warnings):
    """Validate frame and role metadata without inventing legacy semantics.

    A wholly absent coordinate declaration remains structurally inspectable for
    legacy diagnosis. A declaration that is present but incomplete, unknown, or
    inconsistent is invalid. Even a valid shared frame does not make mixed
    carried/loose prop semantics eligible for contact interpretation.
    """
    result = {
        "coordinate_status": "undeclared",
        "shared_frame": None,
        "units": None,
        "origin": None,
        "up_axis": None,
        "roles": {},
        "contact_geometry_eligible": False,
        "contact_geometry_ineligible_reasons": [
            "coordinate_spaces and position roles are undeclared",
        ],
        "joint_names": [],
        "joint_sample_counts": {},
    }
    spaces = trace.get("coordinate_spaces")
    if spaces is None:
        warnings.append("coordinate_spaces and position roles are undeclared; geometric acceptance is not eligible")
        return result
    result["coordinate_status"] = "invalid"
    result["contact_geometry_ineligible_reasons"] = ["invalid coordinate/position-role metadata"]
    if not isinstance(spaces, dict):
        errors.append("coordinate_spaces must be an object when present")
        return result
    fields = ("actor_pos", "prop_pos", "joints")
    frames = [spaces.get(field) for field in fields]
    if any(not isinstance(frame, str) or not frame.strip() for frame in frames):
        errors.append("coordinate_spaces actor_pos, prop_pos and joints must be non-empty strings")
        return result
    if len(set(frames)) != 1:
        errors.append("coordinate_spaces actor_pos, prop_pos and joints must share one frame")
        return result
    for field in ("units", "origin", "up_axis"):
        if not isinstance(spaces.get(field), str) or not spaces[field].strip():
            errors.append(f"coordinate_spaces.{field} must be a non-empty string")
            return result
    if spaces["units"] != "m" or spaces["up_axis"] != "y":
        errors.append("coordinate_spaces must declare metres and a y-up axis")
        return result
    roles = {field: spaces.get(field) for field in POSITION_ROLE_VALUES}
    if any(not isinstance(role, str) or not role.strip() for role in roles.values()):
        errors.append("coordinate_spaces actor_pos_role, prop_pos_role and joints_role must be non-empty strings")
        return result
    for field, role in roles.items():
        if role not in POSITION_ROLE_VALUES[field]:
            errors.append(f"coordinate_spaces.{field} has unknown position role {role!r}")
    if any(role not in POSITION_ROLE_VALUES[field] for field, role in roles.items()):
        return result
    result.update({
        "coordinate_status": "declared_shared_frame",
        "shared_frame": frames[0],
        "units": spaces["units"],
        "origin": spaces["origin"],
        "up_axis": spaces["up_axis"],
        "roles": roles,
        "contact_geometry_ineligible_reasons": [],
    })
    return result


def validate_trace(trace):
    errors = []
    warnings = []

    if not isinstance(trace, dict):
        return {"valid": False, "errors": ["trace must be a JSON object"], "warnings": [], "metrics": {}}

    if trace.get("schema_version") != SCHEMA_VERSION:
        errors.append(f"unexpected schema_version: {trace.get('schema_version')!r} != {SCHEMA_VERSION!r}")

    # Python's JSON parser accepts NaN/Infinity. They must never bypass skew or
    # contact thresholds, including inside client expectations and joint arrays.
    def nonfinite_paths(value, path="trace"):
        if isinstance(value, float) and not math.isfinite(value):
            yield path
        elif isinstance(value, dict):
            for key, item in value.items():
                yield from nonfinite_paths(item, f"{path}.{key}")
        elif isinstance(value, list):
            for index, item in enumerate(value):
                yield from nonfinite_paths(item, f"{path}[{index}]")

    invalid_numbers = list(nonfinite_paths(trace))
    if invalid_numbers:
        return {"schema_version": SCHEMA_VERSION,
                "client": trace.get("client", ""), "scenario": trace.get("scenario", ""),
                "mode": trace.get("mode", ""), "valid": False,
                "errors": [f"non-finite number at {path}" for path in invalid_numbers],
                "warnings": [], "metrics": {"client_event_count": 0, "render_sample_count": 0}}

    client = trace.get("client", "")
    scenario = trace.get("scenario", "")
    mode = trace.get("mode", "")
    sim_hz = trace.get("sim_hz")
    render_hz = trace.get("render_hz")
    if not isinstance(client, str) or not client:
        errors.append("missing non-empty client")
    if not isinstance(scenario, str) or not scenario:
        errors.append("missing non-empty scenario")
    if mode not in ("default", "fallback", "legacy"):
        errors.append(f"mode must be 'default', 'fallback', or 'legacy', got {mode!r}")
    if not isinstance(sim_hz, int) or sim_hz <= 0:
        errors.append(f"invalid sim_hz: {sim_hz!r}")
        sim_hz = 30
    if not isinstance(render_hz, int) or render_hz <= 0:
        errors.append(f"invalid render_hz: {render_hz!r}")
        render_hz = sim_hz

    events = trace.get("client_events")
    samples = trace.get("render_samples")
    exp = trace.get("expectations", {})
    if not isinstance(events, list):
        errors.append("client_events must be a list")
        events = []
    if not isinstance(samples, list):
        errors.append("render_samples must be a list")
        samples = []
    if not isinstance(exp, dict):
        errors.append("expectations must be a JSON object")
        exp = {}
    geometry = _validate_coordinate_spaces(trace, errors, warnings)

    max_tick_gap = int(exp.get("max_tick_gap", 1))
    max_time_skew_s = float(exp.get("max_time_skew_s", 0.0025))
    require_unique_sample_ids = bool(exp.get("require_unique_sample_ids", True))
    require_unique_sim_ticks = bool(exp.get("require_unique_sim_ticks", True))
    min_pose_drawn_ratio = float(exp.get("min_pose_drawn_ratio", 0.0))

    # 1. Validate authoritative client_events (separation + monotonic tick/time alignment)
    seen_event_ids = set()
    prev_ev_tick = -1
    for idx, ev in enumerate(events):
        if not isinstance(ev, dict):
            errors.append(f"client_events[{idx}] is not an object")
            continue
        contaminated = sorted(RENDER_ONLY_KEYS.intersection(ev.keys()))
        if contaminated:
            errors.append(f"client_events[{idx}] contains render-only keys: {contaminated}")
        eid = ev.get("event_id")
        stick = ev.get("sim_tick")
        stime = ev.get("sim_time")
        etype = ev.get("event_type")
        action = ev.get("action")
        if not isinstance(eid, int) or eid < 0:
            errors.append(f"client_events[{idx}] invalid event_id: {eid!r}")
        elif eid in seen_event_ids:
            errors.append(f"duplicate event_id={eid}")
        else:
            seen_event_ids.add(eid)
        if not isinstance(stick, int) or stick < 0:
            errors.append(f"client_events[{idx}] invalid sim_tick: {stick!r}")
            continue
        if stick < prev_ev_tick:
            errors.append(f"client_events[{idx}] sim_tick out of order: {stick} < {prev_ev_tick}")
        prev_ev_tick = stick
        if not isinstance(stime, (int, float)):
            errors.append(f"client_events[{idx}] invalid sim_time: {stime!r}")
        else:
            expected_t = stick / float(sim_hz)
            if abs(float(stime) - expected_t) > max_time_skew_s:
                errors.append(
                    f"client_events[{idx}] sim_time={stime:.6f} misaligned with sim_tick={stick} "
                    f"(expected {expected_t:.6f}, skew={abs(float(stime) - expected_t):.6f}s)"
                )
        if not isinstance(etype, str) or not etype:
            errors.append(f"client_events[{idx}] missing event_type")
        if not isinstance(action, str) or not action:
            errors.append(f"client_events[{idx}] missing action")

    # 2. Validate render_samples (separation, dropped samples, duplicate samples, alignment)
    seen_sample_ids = set()
    seen_sample_ticks = set()
    prev_sid = None
    prev_tick = None
    drawn_count = 0
    dropped_ticks = 0
    duplicate_samples = 0
    joint_sample_counts = {}

    for idx, s in enumerate(samples):
        if not isinstance(s, dict):
            errors.append(f"render_samples[{idx}] is not an object")
            continue
        contaminated = sorted(EVENT_ONLY_KEYS.intersection(s.keys()))
        if contaminated:
            errors.append(f"render_samples[{idx}] contains authoritative event-only keys: {contaminated}")

        sid = s.get("sample_id")
        stick = s.get("sim_tick")
        stime = s.get("sim_time")
        drawn = s.get("pose_drawn")
        if not isinstance(sid, int) or sid < 0:
            errors.append(f"render_samples[{idx}] invalid sample_id: {sid!r}")
        else:
            if require_unique_sample_ids and sid in seen_sample_ids:
                duplicate_samples += 1
                errors.append(f"duplicate render sample_id={sid}")
            seen_sample_ids.add(sid)
            if prev_sid is not None:
                if sid < prev_sid:
                    errors.append(f"render sample_id out of order: {sid} < {prev_sid}")
                elif sid - prev_sid > 1:
                    dropped_ticks += (sid - prev_sid - 1)
                    errors.append(f"dropped render sample_id gap between {prev_sid} and {sid}")
            prev_sid = sid

        if not isinstance(stick, int) or stick < 0:
            errors.append(f"render_samples[{idx}] invalid sim_tick: {stick!r}")
            continue
        if require_unique_sim_ticks and stick in seen_sample_ticks:
            duplicate_samples += 1
            errors.append(f"duplicate render sample at sim_tick={stick}")
        seen_sample_ticks.add(stick)
        if prev_tick is not None:
            if stick < prev_tick:
                errors.append(f"render sim_tick out of order: {stick} < {prev_tick}")
            elif stick - prev_tick > max_tick_gap:
                dropped_ticks += (stick - prev_tick - max_tick_gap)
                errors.append(f"dropped render sample sim_tick gap: {prev_tick} -> {stick} (max_tick_gap={max_tick_gap})")
        prev_tick = stick

        if not isinstance(stime, (int, float)):
            errors.append(f"render_samples[{idx}] invalid sim_time: {stime!r}")
        else:
            expected_t = stick / float(sim_hz)
            if abs(float(stime) - expected_t) > max_time_skew_s:
                errors.append(
                    f"render_samples[{idx}] sim_time={stime:.6f} misaligned with sim_tick={stick} "
                    f"(expected {expected_t:.6f}, skew={abs(float(stime) - expected_t):.6f}s)"
                )

        if not isinstance(drawn, bool):
            errors.append(f"render_samples[{idx}] pose_drawn must be boolean")
        elif drawn:
            drawn_count += 1

        for pos_key in ("actor_pos", "prop_pos"):
            pv = s.get(pos_key)
            if not _vec3(pv):
                errors.append(f"render_samples[{idx}] invalid {pos_key}: {pv!r}")
        joints = s.get("joints")
        if not isinstance(joints, dict):
            errors.append(f"render_samples[{idx}] joints must be an object")
        else:
            for joint_name, joint_pos in joints.items():
                if not isinstance(joint_name, str) or not joint_name:
                    errors.append(f"render_samples[{idx}] has an invalid joint name")
                    continue
                if not _vec3(joint_pos):
                    errors.append(f"render_samples[{idx}] invalid joint {joint_name!r}: {joint_pos!r}")
                    continue
                joint_sample_counts[joint_name] = joint_sample_counts.get(joint_name, 0) + 1

    geometry["joint_names"] = sorted(joint_sample_counts)
    geometry["joint_sample_counts"] = dict(sorted(joint_sample_counts.items()))
    if geometry["coordinate_status"] == "declared_shared_frame":
        reasons = geometry["contact_geometry_ineligible_reasons"]
        roles = geometry["roles"]
        if not joint_sample_counts:
            reasons.append("no joint samples were captured")
        if roles["prop_pos_role"] not in CONTACT_PROP_ROLES:
            reasons.append("prop_pos_role is not a uniform rendered_prop stream")
        if roles["joints_role"] not in CONTACT_JOINT_ROLES:
            reasons.append("joints_role is not rendered joint or bone-proxy geometry")
        geometry["contact_geometry_eligible"] = not reasons
    else:
        geometry["contact_geometry_eligible"] = False

    if not samples:
        errors.append("render_samples is empty")
    drawn_ratio = (drawn_count / float(len(samples))) if samples else 0.0
    if drawn_ratio + 1e-9 < min_pose_drawn_ratio:
        errors.append(f"pose_drawn ratio {drawn_ratio:.3f} < min_pose_drawn_ratio {min_pose_drawn_ratio:.3f}")

    # 3. Evaluate client-supplied required_events
    for req in exp.get("required_events", []):
        et = req.get("event_type")
        act = req.get("action")
        min_c = int(req.get("min_count", 1))
        max_c = int(req.get("max_count", 1000000))
        matched = [
            e for e in events
            if (et is None or e.get("event_type") == et) and (act is None or e.get("action") == act)
        ]
        if len(matched) < min_c or len(matched) > max_c:
            errors.append(
                f"required_event ({et}, {act}) count={len(matched)} outside [{min_c}, {max_c}]"
            )

    # 4. Evaluate event-relative contact timing windows with client-supplied expectations
    window_results = []
    for wi, win in enumerate(exp.get("contact_windows", [])):
        et = win.get("event_type")
        act = win.get("action")
        joint_name = win.get("joint")
        min_off = float(win.get("min_offset_s", -0.05))
        max_off = float(win.get("max_offset_s", 0.05))
        max_dist = float(win.get("max_dist_m", 0.5))
        req_sample = bool(win.get("require_sample_in_window", True))

        anchors = [
            e for e in events
            if (et is None or e.get("event_type") == et) and (act is None or e.get("action") == act)
        ]
        if not anchors:
            errors.append(f"contact_window[{wi}] anchor event ({et}, {act}) not found")
            window_results.append({"index": wi, "event_type": et, "action": act, "passed": False, "anchors": 0})
            continue

        for ai, anc in enumerate(anchors):
            t0 = float(anc["sim_time"]) + min_off
            t1 = float(anc["sim_time"]) + max_off
            in_win = [
                s for s in samples
                if isinstance(s.get("sim_time"), (int, float))
                and (t0 - 1e-6) <= float(s["sim_time"]) <= (t1 + 1e-6)
                and s.get("pose_drawn") is True
            ]
            if req_sample and not in_win:
                errors.append(
                    f"contact_window[{wi}] anchor#{ai} ({et}/{act} at t={anc['sim_time']:.4f}s): "
                    f"no drawn render sample in [{t0:.4f}, {t1:.4f}]"
                )
                window_results.append({"index": wi, "anchor_index": ai, "passed": False, "samples_in_window": 0})
                continue

            dists = []
            for s in in_win:
                jpos = (s.get("joints") or {}).get(joint_name)
                ppos = s.get("prop_pos")
                if _vec3(jpos) and _vec3(ppos):
                    dists.append((_dist3(jpos, ppos), float(s["sim_time"]) - float(anc["sim_time"]), s["sim_tick"]))
            if not dists:
                errors.append(
                    f"contact_window[{wi}] anchor#{ai}: joint {joint_name!r} missing from all {len(in_win)} window samples"
                )
                window_results.append({"index": wi, "anchor_index": ai, "passed": False, "samples_in_window": len(in_win)})
                continue

            best_dist, best_off, best_tick = min(dists, key=lambda x: x[0])
            passed = best_dist <= max_dist
            if not passed:
                errors.append(
                    f"contact_window[{wi}] anchor#{ai} ({et}/{act} -> {joint_name}): "
                    f"min_dist={best_dist:.4f}m > max_dist_m={max_dist:.4f}m (at tick={best_tick}, offset={best_off:+.4f}s)"
                )
            window_results.append({
                "index": wi,
                "anchor_index": ai,
                "event_type": et,
                "action": act,
                "joint": joint_name,
                "samples_in_window": len(in_win),
                "min_dist_m": round(best_dist, 6),
                "best_offset_s": round(best_off, 6),
                "best_sim_tick": best_tick,
                "max_dist_m": max_dist,
                "passed": passed,
            })

    return {
        "schema_version": SCHEMA_VERSION,
        "client": client,
        "scenario": scenario,
        "mode": mode,
        "valid": len(errors) == 0,
        "errors": errors,
        "warnings": warnings,
        "metrics": {
            "client_event_count": len(events),
            "render_sample_count": len(samples),
            "pose_drawn_ratio": round(drawn_ratio, 6),
            "dropped_ticks": dropped_ticks,
            "duplicate_samples": duplicate_samples,
            "geometry": geometry,
            "contact_windows": window_results,
        },
    }


def validate_file(trace_path, report_path=None):
    with open(trace_path) as f:
        trace = json.load(f)
    rep = validate_trace(trace)
    rep["trace_path"] = trace_path
    if report_path:
        os.makedirs(os.path.dirname(os.path.abspath(report_path)), exist_ok=True)
        with open(report_path, "w") as rf:
            json.dump(rep, rf, indent=2)
    return rep


def main():
    ap = argparse.ArgumentParser(description="Validate Arena Motion synchronized pose & event trace(s).")
    ap.add_argument("traces", nargs="+", help="One or more am-sync-trace-v1 JSON files")
    ap.add_argument("--report-dir", default="", help="Directory to write separate per-mode reports")
    args = ap.parse_args()

    all_ok = True
    for tp in args.traces:
        with open(tp) as f:
            trace = json.load(f)
        rep = validate_trace(trace)
        rep["trace_path"] = tp
        if args.report_dir:
            os.makedirs(args.report_dir, exist_ok=True)
            client = rep.get("client", "client")
            scenario = rep.get("scenario", "scenario")
            mode = rep.get("mode", "mode")
            rpath = os.path.join(args.report_dir, f"trace_report_{client}_{scenario}_{mode}.json")
            with open(rpath, "w") as rf:
                json.dump(rep, rf, indent=2)
        status = "PASS" if rep["valid"] else "FAIL"
        print(f"[{status}] client={rep['client']} scenario={rep['scenario']} mode={rep['mode']} "
              f"events={rep['metrics']['client_event_count']} samples={rep['metrics']['render_sample_count']} "
              f"errors={len(rep['errors'])}")
        for e in rep["errors"]:
            print(f"  ERROR: {e}")
        if not rep["valid"]:
            all_ok = False
    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
