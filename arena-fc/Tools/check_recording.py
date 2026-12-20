#!/usr/bin/env python3
"""Check a recorded match against Tools/recording_targets.json.

    python3 Tools/check_recording.py --video match.mp4 --report gameplay.json \
        [--log godot.log] [--targets Tools/recording_targets.json] [--out DIR] [--summary FILE]

The recording is made by the game itself (Godot --write-movie, --ai-vs-ai, --gameplay-report),
so this checks two things:

* the video is a good recording: right size and frame rate, long enough, no blank frames, no
  frozen stretches, the picture keeps changing, and the pitch is in shot;
* the match in it hits the targets: football happened (passes, possession changes, the ball and
  players moving), the players animated (clips, footsteps, planted-foot slide, lock coverage,
  contact timing), frames stayed within budget, and the game log has no C# exceptions.

It writes a contact sheet and a short GIF preview to --out, a Markdown table to --summary (the
GitHub job summary), and exits 1 if any check fails.  Only ffmpeg / ffprobe and the Python
standard library are needed.
"""
import argparse
import json
import math
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import gate_annotate  # noqa: E402
except ImportError:  # a checkout without it (a base side): plain-text failures, never a crash
    class gate_annotate:  # noqa: N801
        @staticmethod
        def error(gate, measure, *a, **k):
            print("GATE FAIL %s: %s %s" % (gate, measure, a))
HERE = os.path.dirname(os.path.abspath(__file__))


def probe(video):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_frames",
                          "-show_entries", "stream=width,height,r_frame_rate,nb_read_frames:format=duration",
                          "-of", "json", video], capture_output=True, text=True, check=True).stdout
    d = json.loads(out)
    st = d["streams"][0]
    num, den = st["r_frame_rate"].split("/")
    return dict(width=int(st["width"]), height=int(st["height"]), fps=float(num) / float(den or 1),
                frames=int(st.get("nb_read_frames") or 0), duration=float(d["format"]["duration"]))


def sample_frames(video, fps=2, w=96, h=54):
    """-> list of RGB frames (bytes, w*h*3) sampled at `fps`."""
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", video, "-vf", "fps=%g,scale=%d:%d" % (fps, w, h),
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    n = w * h * 3
    return [raw[i:i + n] for i in range(0, len(raw) - n + 1, n)]


def frame_stats(rgb):
    px = len(rgb) // 3
    lum = [0.299 * rgb[3 * i] + 0.587 * rgb[3 * i + 1] + 0.114 * rgb[3 * i + 2] for i in range(px)]
    mean = sum(lum) / px
    std = (sum((x - mean) ** 2 for x in lum) / px) ** .5
    green = sum(1 for i in range(px) if rgb[3 * i + 1] > rgb[3 * i] + 12 and rgb[3 * i + 1] > rgb[3 * i + 2] + 12) / px
    return mean, std, green


def mean_abs_diff(a, b):
    return sum(abs(x - y) for x, y in zip(a, b)) / len(a)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--video", required=True)
    ap.add_argument("--report", required=True, help="gameplay.json written by --gameplay-report")
    ap.add_argument("--log", help="the game's stdout/stderr, checked for C# exceptions")
    ap.add_argument("--targets", default=os.path.join(HERE, "recording_targets.json"))
    ap.add_argument("--out", default=".")
    ap.add_argument("--summary", help="append a Markdown table here (e.g. $GITHUB_STEP_SUMMARY)")
    ap.add_argument("--artifact-url", default="", help="link to the uploaded recording, for the summary")
    a = ap.parse_args(argv)
    T = json.load(open(a.targets))
    rep = json.load(open(a.report))
    os.makedirs(a.out, exist_ok=True)
    rows = []

    def check(group, name, value, ok, target):
        rows.append((group, name, value, target, ok))

    # ---- the video itself
    v = probe(a.video)
    tv = T["video"]
    check("video", "resolution", "%dx%d" % (v["width"], v["height"]),
          v["width"] == tv["width"] and v["height"] == tv["height"], "%dx%d" % (tv["width"], tv["height"]))
    check("video", "frame rate", "%.2f fps" % v["fps"], abs(v["fps"] - tv["fps"]) < .01, "%d fps" % tv["fps"])
    check("video", "duration", "%.1f s (%d frames)" % (v["duration"], v["frames"]),
          v["duration"] >= tv["min_duration_s"], ">= %.1f s" % tv["min_duration_s"])
    frames = sample_frames(a.video)
    stats = [frame_stats(f) for f in frames]
    blank = sum(1 for m, s, g in stats if s < 6 or m < 8 or m > 247)
    check("video", "blank frames", "%d of %d sampled" % (blank, len(frames)), blank <= tv["max_blank_frames"],
          "<= %d" % tv["max_blank_frames"])
    diffs = [mean_abs_diff(frames[i - 1], frames[i]) for i in range(1, len(frames))]
    run = longest = 0
    for d in diffs:
        run = run + 1 if d < .6 else 0
        longest = max(longest, run)
    frozen_s = longest / 2.0
    check("video", "longest frozen stretch", "%.1f s" % frozen_s, frozen_s <= tv["max_frozen_run_s"],
          "<= %.1f s" % tv["max_frozen_run_s"])
    moving = sum(1 for d in diffs if d >= 1.0) / max(1, len(diffs))
    check("video", "frames that change", "%.0f%%" % (moving * 100), moving >= tv["min_moving_fraction"],
          ">= %.0f%%" % (tv["min_moving_fraction"] * 100))
    pitch = sorted(g for _, _, g in stats)[len(stats) // 2] if stats else 0
    check("video", "pitch in shot (median)", "%.0f%% of the picture" % (pitch * 100), pitch >= tv["min_pitch_fraction"],
          ">= %.0f%%" % (tv["min_pitch_fraction"] * 100))

    # ---- what happened in the match
    def lim(group, key, label, fmt="%s"):
        mn, mx = T[group].get("min_" + key), T[group].get("max_" + key)
        val = rep.get(key)
        if val is None:
            check(group, label, "missing", False, "present")
            return
        ok = (mn is None or val >= mn) and (mx is None or val <= mx)
        target = (">= %s" % mn) if mn is not None else ("<= %s" % mx)
        check(group, label, fmt % val, ok, target)

    lim("gameplay", "passes", "passes")

    # Timestamped simulation evidence is emitted by the same Godot process that
    # produced the video. Cross-check its event ledger against the aggregate report
    # and require monotonic match samples with support/press/shape telemetry.
    event_timeline = rep.get("event_timeline")
    event_counts = rep.get("events")
    if not isinstance(event_timeline, list) or not isinstance(event_counts, dict):
        check("match-flow", "timestamped event ledger", "missing", False, "event_timeline and events present")
    else:
        observed = {}
        monotonic_events = True
        last_clock = -float("inf")
        for event in event_timeline:
            kind = event.get("kind")
            clock = event.get("clock")
            if not isinstance(kind, str) or not isinstance(clock, (int, float)) or not math.isfinite(clock):
                monotonic_events = False
                continue
            monotonic_events &= clock >= last_clock
            last_clock = clock
            observed[kind] = observed.get(kind, 0) + 1
        check("match-flow", "event ledger clock order", "monotonic" if monotonic_events else "invalid",
              monotonic_events, "non-decreasing match clock")
        check("match-flow", "event ledger matches aggregate counts", str(observed),
              observed == event_counts, "exact event-kind count parity")

    match_timeline = rep.get("match_timeline")
    shapes_valid = False
    if not isinstance(match_timeline, list) or not match_timeline:
        check("match-flow", "timestamped player/shape telemetry", "missing", False, "non-empty match_timeline")
    else:
        ticks = [s.get("tick") for s in match_timeline]
        clocks = [s.get("clock") for s in match_timeline]
        ordered = all(isinstance(x, int) for x in ticks) and all(ticks[i] < ticks[i + 1] for i in range(len(ticks) - 1))
        ordered &= all(isinstance(x, (int, float)) and math.isfinite(x) for x in clocks)
        ordered &= all(clocks[i] <= clocks[i + 1] for i in range(len(clocks) - 1))
        check("match-flow", "timeline samples ordered", "%d samples" % len(match_timeline),
              ordered, "strictly increasing tick and non-decreasing clock")
        support = max((s.get("supportRunPlayers", 0) for s in match_timeline), default=0)
        pressing = max((s.get("pressingPlayers", 0) for s in match_timeline), default=0)
        check("match-flow", "support-run activity recorded", str(support), support > 0, "> 0 players in a sample")
        check("match-flow", "defensive pressing activity recorded", str(pressing), pressing > 0, "> 0 players in a sample")
        def valid_shape(shape):
            return isinstance(shape, dict) and all(
                isinstance(shape.get(k), (int, float)) and math.isfinite(shape[k])
                for k in ("lengthM", "widthM", "homeDeviationM")
            )
        shapes_valid = all(
            valid_shape(s.get("homeShape")) and valid_shape(s.get("awayShape"))
            and isinstance(s.get("defensiveHomeDeviationM"), (int, float))
            and math.isfinite(s["defensiveHomeDeviationM"])
            for s in match_timeline
        )
        check("match-flow", "team shape and recovery telemetry present", "valid" if shapes_valid else "missing/invalid",
              shapes_valid, "home/away shape and defensive home deviation on every sample")

    # The recording is the visual companion to the full-duration deterministic
    # scenario. Require the same football passage in the event ledger and verify
    # that play continues long enough afterwards to measure defensive recovery.
    flow_targets = T.get("match_flow", {})
    required_sequence = flow_targets.get("required_event_sequence", [])
    # #924 (owner 20 Dec): with no sequence configured the match-flow passage is checked on the full
    # deterministic match by the scenario runner instead
    if required_sequence:
        event_kinds = [e.get("kind") for e in event_timeline] if isinstance(event_timeline, list) else []
        cursor, outcome_event = 0, None
        sequence_ok = True
        for group in required_sequence:
            alternatives = group.split("|")
            found = next((i for i in range(cursor, len(event_kinds)) if event_kinds[i] in alternatives), None)
            if found is None:
                sequence_ok = False
                break
            cursor = found + 1
            outcome_event = event_timeline[found]
        check("match-flow", "continuous football event sequence",
              " → ".join(required_sequence) if sequence_ok else "sequence incomplete",
              sequence_ok, "ordered event subsequence from the same recorded match")

        if sequence_ok and outcome_event and isinstance(match_timeline, list) and match_timeline and shapes_valid:
            after = [s for s in match_timeline if s.get("clock", -1) > outcome_event.get("clock", float("inf"))]
            min_after = flow_targets.get("min_samples_after_outcome", 4)
            enough_after = len(after) >= min_after
            check("match-flow", "continued play after shot outcome", str(len(after)),
                  enough_after, ">= %d timeline samples after save/goal" % min_after)
            if enough_after:
                window = min(4, len(after))
                first_recovery = sum(s["defensiveHomeDeviationM"] for s in after[:window]) / window
                last_recovery = sum(s["defensiveHomeDeviationM"] for s in after[-window:]) / window
                max_increase = flow_targets.get("max_recovery_deviation_increase_m", 2.0)
                recovery_ok = last_recovery <= first_recovery + max_increase
                check("match-flow", "defensive shape recovery trend",
                      "%.2f m → %.2f m" % (first_recovery, last_recovery),
                      recovery_ok, "final window no more than %.1f m worse" % max_increase)
        else:
            check("match-flow", "continued play and recovery after shot outcome", "not measurable",
                  False, "ordered sequence plus post-outcome telemetry")

    scenario = rep.get("scenario")
    expected_sha = os.environ.get("ARENA_FC_COMMIT_SHA", "")
    scenario_ok = (
        isinstance(scenario, dict) and scenario.get("teamSize") == 11
        and bool(scenario.get("seed")) and isinstance(scenario.get("simulationTicks"), int)
        and scenario.get("simulationTicks", 0) > 0
        and bool(scenario.get("commitSha"))
        and (not expected_sha or scenario.get("commitSha") == expected_sha)
    )
    check("match-flow", "deterministic scenario metadata",
          "seed=%s sha=%s" % (scenario.get("seed"), scenario.get("commitSha")) if isinstance(scenario, dict) else "missing",
          scenario_ok, "11v11, non-zero seed/ticks and exact candidate SHA")

    # Possession changes about once every 27 s in real football (~200 a match), so the
    # target is per 30 s of play: a 20 s clip where one side keeps the ball is normal
    # (it failed #515 and #521 on that alone).  Below 30 s it is reported, not judged.
    secs = rep.get("seconds") or 0
    per30 = T["gameplay"].get("min_possession_changes", 0)
    need = int(per30 * secs // 30)
    pc = rep.get("possession_changes")
    if pc is None:
        check("gameplay", "possession changes", "missing", False, "present")
    elif need == 0:
        check("gameplay", "possession changes", "%s (%.0f s of play)" % (pc, secs), True, "reported only below 30 s of play")
    else:
        check("gameplay", "possession changes", "%s in %.0f s" % (pc, secs), pc >= need, ">= %d (1 per 30 s)" % need)
    lim("gameplay", "ball_distance_m", "ball travelled (m)")
    lim("gameplay", "player_distance_m", "players ran (m, all)")
    lim("gameplay", "distinct_clips", "animation clips used")
    lim("gameplay", "footsteps", "footsteps")
    lim("animation", "planted_foot_slide_mps", "planted-foot slide (m/s)")
    lim("animation", "planted_foot_slide_samples", "planted-foot samples")
    lim("animation", "plant_window_lock_coverage", "foot-lock coverage of plant windows")
    lim("animation", "avg_contact_frame_error", "ball-contact timing error (frames)")
    lim("animation", "kick_boot_contact_fraction", "kicks where the boot meets the ball (#758)")
    lim("animation", "sole_skating_fraction", "running soles skating on the grass (#758)")
    lim("animation", "gait_clip_changes_per_s", "gait clip changes per moving player-second (#758)")
    lim("animation", "turf_skim_fraction", "running soles skimming the turf (#758)")
    if (rep.get("dribble_touches") or 0) >= 10:
        lim("animation", "dribble_touch_contact_fraction", "dribble touches with a boot on the ball (#758)")
    else:
        check("animation", "dribble touches with a boot on the ball (#758)", "%s touches" % rep.get("dribble_touches"), True, "reported only from 10 touches")
    for _k, _lbl in (("hand_in_torso", "a hand or forearm inside the torso"), ("leg_clash", "shins or thighs through each other"),
                     ("knee_backward", "a knee bending the wrong way"), ("elbow_backward", "an elbow bent backwards"),
                     ("heel_tuck", "heel kicked up to the hip (the shin vanishes)"), ("foot_under_turf", "a boot into the grass"),
                     ("head_twist", "head turned past 85 deg from the chest")):
        lim("animation", "pose_%s_fraction" % _k, "pose audit: %s (#758)" % _lbl)
    lim("animation", "arm_forearm_stuck_fraction", "running arms: forearm stuck out in front (#758)")
    lim("animation", "arm_still_fraction", "running arms: not swinging (#758)")
    lim("animation", "arm_unison_fraction", "running arms: swinging together (#758)")
    lim("performance", "sim_step_ms_p95", "simulation step p95 (ms)")
    lim("performance", "rig_sync_ms_p95", "rig sync p95 (ms, 22 rigs)")
    if a.log and os.path.exists(a.log):
        log = open(a.log, errors="replace").read()
        exc = re.findall(r"(Unhandled exception|System\.\w+Exception[^\n]*)", log)
        check("log", "C# exceptions in the game log", str(len(exc)), not exc, "0")

    # ---- previews
    sheet = os.path.join(a.out, "contact-sheet.png")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", a.video, "-vf",
                    "fps=%g,scale=320:-1,tile=4x3" % (12.0 / max(1.0, v["duration"])), "-frames:v", "1", sheet], check=False)
    gif = os.path.join(a.out, "preview.gif")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-t", "8", "-i", a.video, "-vf",
                    "fps=10,scale=480:-1:flags=lanczos,split[s0][s1];[s0]palettegen=max_colors=96[p];[s1][p]paletteuse",
                    gif], check=False)

    failed = [r for r in rows if not r[4]]
    for group, name, value, target, _ in failed:
        gate_annotate.error("gameplay recording", "%s: %s" % (group, name), value, None, target)
    lines = ["## Gameplay recording: %s" % ("all targets met" if not failed else "%d target(s) missed" % len(failed)), ""]
    if a.artifact_url:
        lines += ["Recording, contact sheet and preview: [download](%s)" % a.artifact_url, ""]
    lines += ["Score %s-%s, %s shots, %s passes in %s s of play (%s game seconds)." % (
        rep["score"][0], rep["score"][1], rep.get("shots"), rep.get("passes"), rep.get("seconds"), rep.get("game_clock_seconds")), "",
        "| | check | value | target |", "|---|---|---|---|"]
    for group, name, value, target, ok in rows:
        lines.append("| %s | %s: %s | %s | %s |" % ("✅" if ok else "❌", group, name, value, target))
    text = "\n".join(lines) + "\n"
    print(text)
    open(os.path.join(a.out, "recording-check.md"), "w").write(text)
    json.dump(dict(passed=not failed, video=v, report=rep, checks=[dict(group=g, check=n, value=val, target=t, ok=o)
                                                                     for g, n, val, t, o in rows]),
              open(os.path.join(a.out, "recording-check.json"), "w"), indent=1)
    if a.summary:
        with open(a.summary, "a") as f:
            f.write(text)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
