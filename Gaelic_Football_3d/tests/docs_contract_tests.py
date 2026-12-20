#!/usr/bin/env python3
"""Keep the action-path and foot-probe documentation tied to the code it describes (#692, #788).

These are documentation contracts, not style checks: each assertion names a fact that a reader relies
on when they toggle the path, regenerate the table or debug the probe.
"""

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "Gaelic_Football_3d"
MAIN_C = GAME / "src/main.c"
HEADER = GAME / "src/gaelic_action_path.h"
GENERATOR = GAME / "tools/gen_action_root_path.py"
MAKEFILE = GAME / "Makefile"
MOTION_DOC = GAME / "MOTION_MATCHING.md"
SHARED_README = ROOT / "shared/arena_motion/README.md"
INVENTORY = ROOT / "shared/arena_motion/runtime_inventory.json"

sys.path.insert(0, str(ROOT / "shared/arena_motion"))


class ActionPathDocs(unittest.TestCase):
    def test_toggle_is_read_and_documented_everywhere(self):
        self.assertIn("GF_NO_ACTION_PATH", MAIN_C.read_text(encoding="utf-8"))
        self.assertIn("GF_NO_ACTION_PATH", MOTION_DOC.read_text(encoding="utf-8"))
        self.assertIn("GF_NO_ACTION_PATH", SHARED_README.read_text(encoding="utf-8"))

    def test_capture_log_line_is_documented(self):
        self.assertIn('ACTION_PATH presentation_root_path=%s', MAIN_C.read_text(encoding="utf-8"))
        self.assertIn("ACTION_PATH presentation_root_path=on|off", MOTION_DOC.read_text(encoding="utf-8"))

    def test_generator_is_wired_into_the_test_target(self):
        self.assertIn("gen_action_root_path.py --check", MAKEFILE.read_text(encoding="utf-8"))

    def test_header_says_it_is_generated_by_that_tool(self):
        header = HEADER.read_text(encoding="utf-8")
        self.assertIn("do not edit", header)
        self.assertIn("tools/gen_action_root_path.py", header)

    def test_generated_header_is_not_an_inventory_asset(self):
        # The inventory pins shipped assets, not generated sources; the decision is documented and
        # this keeps someone from quietly adding the header to a hash-pinned list that `--check`
        # already covers.
        import runtime_inventory

        self.assertNotIn(".h", runtime_inventory.SUFFIXES)
        self.assertFalse(any(directory.endswith("src") for directory in runtime_inventory.DIRECTORIES))
        assets = json.loads(INVENTORY.read_text(encoding="utf-8"))["assets"]
        self.assertNotIn("Gaelic_Football_3d/src/gaelic_action_path.h", assets)

    def test_inventory_still_verifies(self):
        import runtime_inventory

        runtime_inventory.verify(ROOT, json.loads(INVENTORY.read_text(encoding="utf-8"))["assets"])


class ActionReviewDocs(unittest.TestCase):
    """#778 S5: one capture per action group, gated on the 0.20 m contact."""

    MAIN_C_TEXT = MAIN_C.read_text(encoding="utf-8")
    WORKFLOW = ROOT / ".github/workflows/gaelic-motion-visual.yml"

    def test_group_selector_is_parsed_and_limited(self):
        self.assertIn('--action-review', self.MAIN_C_TEXT)
        for group in ("kick", "catch", "pickup"):
            self.assertIn('!strcmp(group, "%s")' % group, self.MAIN_C_TEXT)

    def test_each_segment_emits_one_line_with_the_gate(self):
        main = self.MAIN_C_TEXT
        self.assertIn('ACTION_REVIEW %s group=%s action=%s frame=%d', main)
        self.assertIn("contact_m=%.4f target=0.200 ceiling=%.3f result=%s", main)
        self.assertIn('ACTION_REVIEW end group=%s segments=%d releases=%d contacts=%d worst_m=%.4f', main)
        self.assertEqual(main.count("static float releaseContactCeiling("), 1)

    def test_measurement_is_shared_with_the_kick_gate(self):
        # One definition of the contact gap, used by the review and by nothing else ad hoc.
        self.assertEqual(self.MAIN_C_TEXT.count("static float drawnContactGap("), 1)
        self.assertIn("drawnContactGap(&as[9], p, ballDrawPos", self.MAIN_C_TEXT)

    def test_workflow_runs_every_group_and_enforces_the_limit(self):
        workflow = self.WORKFLOW.read_text(encoding="utf-8")
        job = workflow.split("  action-review:", 1)[1]
        self.assertIn("group: [kick, catch, pickup]", job)
        self.assertIn("--action-review ${{ matrix.group }}", job)
        self.assertIn("MOTION FAIL", job)
        self.assertIn("over its ceiling", job)  # the gate message
        self.assertIn("above_target", job)      # reported, not hidden
        self.assertIn("--release-time", job)    # previews are anchored on the release

    def test_doc_states_the_groups_and_the_open_item(self):
        doc = MOTION_DOC.read_text(encoding="utf-8")
        self.assertIn("### Per-action A/B captures", doc)
        self.assertIn("--action-review <group>", doc)
        for group in ("`kick`", "`catch`", "`pickup`"):
            self.assertIn(group, doc)
        self.assertIn("result=above_target", doc)
        self.assertIn("0.2026 m and 0.2437 m", doc)

    def test_headless_gate_is_wired_into_the_model_test(self):
        tool = (GAME / "tools/motion_headless.c").read_text(encoding="utf-8")
        self.assertIn("validate_release_contacts()", tool)
        self.assertIn("release_contact action=%s limb=%s frame=%d min_gap_m=%.4f", tool)


class ProductionPathDocs(unittest.TestCase):
    """#778 S6: the shipped path and its fallbacks are written down where a reader looks."""

    DOC = MOTION_DOC.read_text(encoding="utf-8")
    WORKFLOW = ROOT / ".github/workflows/gaelic-motion-visual.yml"

    def test_production_path_section_names_the_six_actions(self):
        self.assertIn("## Production path", self.DOC)
        section = self.DOC.split("## Production path", 1)[1].split("## Action root path")[0]
        flat = " ".join(section.split())          # prose wraps; the fact does not
        for action in ("handpass", "solo", "kick", "free kick", "kickout", "ground kick"):
            self.assertIn(action, flat)
        # The stale claim is what sent a reader to the wrong code path.
        self.assertNotIn("Only handpass and solo use the action matcher", self.DOC)
        self.assertNotIn("action path\nalso matches entries for **handpass and solo**", self.DOC)

    def test_fallback_matrix_has_the_rows_that_matter(self):
        matrix = self.DOC.split("### Fallback matrix", 1)[1].split("\n## ", 1)[0]
        for condition in ("matcher off", "trajectory features off", "contact metadata missing",
                          "no compatible row", "optional Meshy clip missing",
                          "trigger-resolved action", "action interrupted or replaced",
                          "cache stale or absent"):
            self.assertIn("| " + condition, matrix)
        # Reported as behaviour, not as intent.
        self.assertIn("not a plan", matrix)

    def test_every_toggle_in_the_matrix_exists_in_the_code(self):
        matrix = self.DOC.split("### Fallback matrix", 1)[1].split("\n## ", 1)[0]
        main = MAIN_C.read_text(encoding="utf-8")
        for toggle in ("--no-motion-match", "--no-trajectory-match", "--no-meshy"):
            self.assertIn(toggle, matrix)
            self.assertIn('"%s"' % toggle, main)
        self.assertIn("GF_NO_CONTACT_IK", matrix)
        self.assertIn("GF_NO_CONTACT_IK", (GAME / "src/contact_ik.c").read_text(encoding="utf-8"))
        self.assertIn("GF_NO_ACTION_PATH", matrix)

    def test_matrix_points_at_the_gates_that_catch_a_silent_fallback(self):
        matrix = self.DOC.split("### Fallback matrix", 1)[1].split("\n## ", 1)[0]
        self.assertIn("action_coverage", matrix)          # metadata row
        self.assertIn("make test-motion-model", matrix)   # it fails, it does not warn
        tool = (GAME / "tools/motion_headless.c").read_text(encoding="utf-8")
        self.assertIn("action_coverage action=%s entries=%d meta=%d", tool)


class BallPhysicsDocs(unittest.TestCase):
    """#781 S0: one ball model, one implementation, and a port that is checked against it."""

    DOC = ROOT / "shared/sports_core/BALL_PHYSICS.md"
    HEADER = ROOT / "shared/sports_core/ball_physics.h"
    CORE = ROOT / "shared/sports_core/ball_physics.c"
    ADAPTER = ROOT / "shared/sports_core/sports_sim_adapter.c"
    VECTORS = ROOT / "shared/sports_core/contracts/ball_physics_vectors.json"
    PARITY = ROOT / "shared/sports_core/tests/test_ball_physics_vectors.py"
    PARAMS = ROOT / "shared/sports_core/params"

    def test_model_is_versioned_and_the_vectors_carry_the_version(self):
        header = self.HEADER.read_text(encoding="utf-8")
        self.assertRegex(header, r"#define SPORTS_BALL_MODEL_VERSION \d+u")
        self.assertIn('"model_version"', self.VECTORS.read_text(encoding="utf-8"))
        # The runner refuses a mismatch instead of comparing two different models.
        self.assertIn("vectors are from a different model version", self.PARITY.read_text(encoding="utf-8"))

    def test_specification_is_a_numbered_sequence_in_the_header(self):
        header = self.HEADER.read_text(encoding="utf-8")
        for step in ("1. Snapshot", "2. Magnus", "3. Drag", "4. Horizontal", "5. Vertical",
                     "6. Ground contact", "7. Bounce or absorb", "8. Grounded"):
            self.assertIn(step, header)
        # Order is the contract, so say so where a porter will read it.
        self.assertIn("order of operations inside one step", header)

    def test_there_is_only_one_implementation_left(self):
        adapter = self.ADAPTER.read_text(encoding="utf-8")
        self.assertNotIn("prev_vx", adapter, "the shipped flight arithmetic is back in the adapter")
        self.assertIn("sports_ball_step(", adapter)
        game = MAIN_C.parent.joinpath("game.c").read_text(encoding="utf-8")
        self.assertNotIn("curve_acceleration", game, "the inline duplicate in game.c is back")
        self.assertIn("sports_ball_step(", game)
        # ... and the core itself is the only place that integrates a flight.
        self.assertEqual(game.count("0.5f * GAME_BALL_GRAVITY * flight_dt * flight_dt"), 0)

    def test_parity_runner_and_vectors_are_wired_into_the_test_target(self):
        makefile = MAKEFILE.read_text(encoding="utf-8")
        self.assertIn("tests/test_ball_physics_vectors.py", makefile)
        self.assertIn("ball_physics_tests --check", makefile)
        self.assertIn("ball_physics.c", makefile)
        self.assertTrue(self.PARITY.exists())

    def test_every_shipped_parameter_file_parses_with_the_documented_keys(self):
        header = self.HEADER.read_text(encoding="utf-8")
        documented = set(header.split("Keys:", 1)[1].split("Returns the number", 1)[0].split())
        # ball_*.txt are flat key = value files for the ball model; contest_*.txt
        # have sections and are covered by ContestImpulseDocs below.
        names = {path.stem: path for path in self.PARAMS.glob("ball_*.txt")}
        self.assertGreaterEqual(len(names), 3)
        for name, path in names.items():
            with self.subTest(file=str(path)):
                keys = []
                for line in path.read_text(encoding="utf-8").splitlines():
                    line = line.split("#", 1)[0].strip()
                    if not line:
                        continue
                    self.assertIn("=", line)
                    keys.append(line.split("=", 1)[0].strip())
                for key in keys:
                    self.assertIn(key, documented,
                                  f"{path.name} uses {key!r}, which the header does not document")
                # A file that sets every key is a copy of the defaults, not a tuning file;
                # spot the shipped ones by checking they name the ball they describe.
                self.assertTrue(path.read_text(encoding="utf-8").splitlines()[0].startswith("#"), "each file explains itself")

    def test_every_candidate_ball_is_documented_with_what_it_changes(self):
        """A candidate file that is not in the doc is a file nobody can review."""
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        candidates = [p for p in self.PARAMS.glob("ball_*.txt") if "drag" in p.name or "bounce" in p.name]
        self.assertGreaterEqual(len(candidates), 4)
        for path in candidates:
            with self.subTest(file=path.name):
                self.assertIn(path.name, doc, "BALL_PHYSICS.md does not name " + path.name)
        # And the doc has to say which of the numbers is the shipped one.
        self.assertIn("the shipped file", doc.lower())

    def test_s2_capture_is_runnable_and_checks_itself(self):
        """The A/B harness is the evidence; it has to exist, run and assert."""
        script = ROOT / "docs/architecture/baselines/gaelic_ball_ab.sh"
        report = ROOT / "docs/architecture/baselines/ball_ab.py"
        tests = ROOT / "docs/architecture/baselines/test_ball_ab.py"
        for path in (script, report, tests):
            self.assertTrue(path.exists(), str(path))
        script_text = script.read_text(encoding="utf-8")
        for name in ("ball_gaelic.txt", "ball_gaelic_vacuum.txt", "ball_gaelic_drag.txt",
                     "ball_gaelic_drag_cd020.txt", "ball_gaelic_bounce.txt",
                     "ball_gaelic_drag_bounce.txt"):
            self.assertIn(name, script_text, "the A/B does not run " + name)
        report_text = report.read_text(encoding="utf-8")
        self.assertIn('(\"shipped\", \"SHIPPED (CD 0.20 + BOUNCE)\"', report_text)
        self.assertIn('(\"vacuum\", \"VACUUM (NO DRAG OR BOUNCE)\"', report_text)
        video_text = (ROOT / "docs/architecture/baselines/ball_ab_video.sh").read_text(encoding="utf-8")
        self.assertNotIn("SHIPPED (VACUUM)", video_text)
        # The strike probe is what makes the columns comparable at all.
        trace = (ROOT / "docs/architecture/baselines/gaelic_trace.c").read_text(encoding="utf-8")
        self.assertIn("strike-curve", trace)
        self.assertIn("--ball-params", trace)

    def test_v2_splits_drag_and_couples_magnus(self):
        header = self.HEADER.read_text(encoding="utf-8")
        self.assertIn("#define SPORTS_BALL_MODEL_VERSION 3u", header)
        self.assertIn("drag_linear", header)
        self.assertIn("drag_quadratic", header)
        self.assertIn("magnus_speed_gain", header)
        core = self.CORE.read_text(encoding="utf-8")
        # Both drag terms are guarded, so the shipped (zero) path stays bit-identical.
        self.assertIn("params->drag_linear > 0.0f", core)
        self.assertIn("params->drag_quadratic > 0.0f", core)
        self.assertIn("params->magnus_speed_gain > 0.0f", core)
        # The linear term really is linear and the quadratic one really is squared.
        self.assertGreaterEqual(core.count("ball->vx -= ball->vx * k;"), 2)
        # ... and the quadratic term is the one the oval scales (#694).
        self.assertIn("float k = params->drag_quadratic * area * speed * dt;", core)

    def test_v3_adds_the_oval(self):
        """#694: the oval is specified, gated on axis_ratio, and covered by vectors."""
        header = self.HEADER.read_text(encoding="utf-8")
        core = self.CORE.read_text(encoding="utf-8")
        self.assertIn("#define SPORTS_BALL_MODEL_VERSION 3u", header)
        # The specification says the rules are gated, and says it in the header,
        # where a second implementation reads it.
        self.assertIn("1a. Orientation", header)
        self.assertIn("axis_ratio", header)
        self.assertIn("tumble", header)
        # The gate is axis_ratio and nothing else: a sphere with a tumble rate set
        # still steps the v2 arithmetic.
        self.assertEqual(core.count("params->axis_ratio > 1.0f"), 2)
        self.assertIn("#define SPORTS_BALL_TURN", core)
        self.assertIn("sports_ball_params_aussie_oval", core)
        self.assertTrue((self.PARAMS / "ball_aussie_oval.txt").exists())
        # The recorded vectors carry the orientation, and three oval cases.
        vectors = json.loads(self.VECTORS.read_text(encoding="utf-8"))
        self.assertGreaterEqual(len(vectors["cases"]), 15)
        self.assertTrue(any(c["name"].startswith("aussie_oval") for c in vectors["cases"]))
        for case in vectors["cases"]:
            for frame in case["frames"]:
                self.assertEqual(len(frame), 11, "a frame is [x..spin, in_flight, tumble, bounced, landed]")
        # A sphere must never record a tumble.
        for case in vectors["cases"]:
            if case["params"]["axis_ratio"] <= 1.0:
                for frame in case["frames"]:
                    self.assertEqual(frame[8], 0.0)

    def test_v704_has_a_candidate_and_a_report(self):
        """The sliotar is a candidate with evidence, not a shipped ball."""
        header = self.HEADER.read_text(encoding="utf-8")
        core = self.CORE.read_text(encoding="utf-8")
        self.assertIn("sports_ball_shape_hurling", header)
        self.assertIn("sports_ball_params_hurling_sliotar", core)
        candidate = self.PARAMS / "ball_hurling_sliotar.txt"
        self.assertTrue(candidate.exists())
        # Pinned against the constructor, so the report measures what a caller gets.
        tests = (ROOT / "shared/sports_core/tests/ball_physics_tests.c").read_text(encoding="utf-8")
        self.assertIn('{ "ball_hurling_sliotar.txt", sports_ball_params_hurling_sliotar,', tests)
        # The report exists and the doc quotes it.
        self.assertIn("--hurling", tests)
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        self.assertIn("ball_physics_tests --hurling", doc)
        for row in ("30 m/s, 20° | legacy | 62.01",
                    "60 m/s, 20° | candidate | 115.08",
                    "45 m/s, 35° | candidate | 99.78"):
            self.assertIn(row, doc, "the sliotar table in the doc is stale: " + row)
        # ... and the shipped hurling ball did not move.
        shipped = (self.PARAMS / "ball_hurling.txt").read_text(encoding="utf-8")
        self.assertIn("restitution_grass = 0", shipped)
        self.assertIn("drag_quadratic = 0", shipped)
        # The candidate is covered by the recorded vectors.
        vectors = json.loads(self.VECTORS.read_text(encoding="utf-8"))
        names = [c["name"] for c in vectors["cases"]]
        self.assertIn("sliotar_profile_grass", names)
        self.assertIn("sliotar_profile_hard", names)

    def test_coefficients_are_derived_from_the_ball(self):
        header = self.HEADER.read_text(encoding="utf-8")
        core = self.CORE.read_text(encoding="utf-8")
        self.assertIn("typedef struct SportsBallShape", header)
        self.assertIn("sports_ball_params_physical", header)
        self.assertIn("0.5f * shape->air_density * shape->drag_coefficient * area / mass", core)
        self.assertIn("0.5f * shape->air_density * area * shape->radius_m * shape->lift_slope", core)
        params = (self.PARAMS / "ball_gaelic_drag.txt").read_text(encoding="utf-8")
        # The candidate file quotes the numbers the constructor produces.
        self.assertIn("0.013229", params)
        self.assertIn("0.0014552", params)

    def test_calibration_table_in_the_doc_matches_the_tool(self):
        source = (ROOT / "shared/sports_core/tests/ball_physics_tests.c").read_text(encoding="utf-8")
        self.assertIn("--calibration", source)
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        # S2 is decided, so the shipped row is a dragged, bouncing ball and the
        # table has two distances per row: first contact (air) and rest (ground).
        for row in ("shipped 42.11 2.65 8.76 57.00",
                    "Cd 0.25 39.44 2.60 8.42 52.38",
                    "Cd 0.25 spin 30 39.39 2.60 8.42 52.28 4.85 2.90",
                    "vacuum (pre-S2) 60.07 2.93 10.69 60.07"):
            self.assertIn(row, doc, "the calibration table in the doc is stale")
        # ... and the doc has to say how to read it, not just quote it.
        self.assertIn("knob, not a verdict", doc)

    def test_doc_says_what_ships_and_what_does_not(self):
        doc = self.DOC.read_text(encoding="utf-8")
        flat = " ".join(doc.split())
        # S2 shipped drag and bounce for Gaelic. The claims that have to hold now:
        # the sliotar did not get them by accident, the vacuum ball is still
        # available as the "before" column, and the file is still the source.
        self.assertIn("## S2: decided", doc)
        self.assertIn("ball_gaelic_vacuum.txt", doc)
        self.assertIn("legacy flight", flat)          # hurling, #704
        self.assertIn("GF_BALL_PARAMS", doc)
        self.assertIn("no epsilon", flat)


class MatcherCostDocs(unittest.TestCase):
    """#778 S4: matcher cost has to stay separable from frame time."""

    MAIN_C_TEXT = MAIN_C.read_text(encoding="utf-8")

    def test_bench_reports_matcher_cost(self):
        main = self.MAIN_C_TEXT
        self.assertIn("match=%.3f", main)
        self.assertIn("BENCH_MATCH %d,%.6f", main)

    def test_evidence_line_is_documented(self):
        doc = MOTION_DOC.read_text(encoding="utf-8")
        self.assertIn("BENCH_MATCH", doc)
        self.assertIn("ms.match", doc)

    def test_headless_benchmark_reports_quantiles(self):
        tool = (GAME / "tools/motion_headless.c").read_text(encoding="utf-8")
        self.assertIn("median_ms=%.4f p95_ms=%.4f", tool)
        self.assertIn("median_ms=", MOTION_DOC.read_text(encoding="utf-8"))

    def test_extractor_folds_matcher_column_into_summary(self):
        extractor = (ROOT / "docs/architecture/baselines/gaelic_frontend.py").read_text(encoding="utf-8")
        self.assertIn("BENCH_MATCH", extractor)
        self.assertIn("summary['ms']['match']", extractor)


class ContactIkDocs(unittest.TestCase):
    """The support-foot hold changes what is drawn, so its toggle and its numbers
    have to stay tied to the code (#778 S3)."""

    def test_toggle_is_read_and_documented(self):
        self.assertIn("GF_NO_CONTACT_IK", GAME.joinpath("src/contact_ik.c").read_text(encoding="utf-8"))
        self.assertIn("GF_NO_CONTACT_IK", MOTION_DOC.read_text(encoding="utf-8"))
        self.assertIn("GF_NO_CONTACT_IK", SHARED_README.read_text(encoding="utf-8"))

    def test_hold_is_applied_only_after_the_drawn_pose(self):
        main = MAIN_C.read_text(encoding="utf-8")
        self.assertIn("poseCharacter(s, clip, t, dt);", main)
        self.assertLess(main.index("poseCharacter(s, clip, t, dt);"),
                        main.index("holdSupportFoot(s->pose"))

    def test_probe_lines_are_documented(self):
        self.assertIn("CONTACT_IK release support=", MAIN_C.read_text(encoding="utf-8"))
        self.assertIn("CONTACT_IK summary", MAIN_C.read_text(encoding="utf-8"))
        self.assertIn("CONTACT_IK release support=", MOTION_DOC.read_text(encoding="utf-8"))

    def test_unit_test_is_wired_into_the_test_target(self):
        self.assertIn("contact_ik_tests", MAKEFILE.read_text(encoding="utf-8"))

    def test_kickout_limit_is_stated_not_hidden(self):
        # 1.8 m is beyond any leg's reach; the docs must say the hold cannot fix it.
        doc = MOTION_DOC.read_text(encoding="utf-8")
        self.assertIn("1.8", doc)
        self.assertIn("clamp", doc.lower())


class FootProbeDocs(unittest.TestCase):
    def test_probe_finding_is_documented(self):
        doc = MOTION_DOC.read_text(encoding="utf-8")
        self.assertIn("### Foot probe targets the boot, not the body mesh", doc)

    def test_probe_test_exists_and_is_wired(self):
        self.assertTrue((GAME / "tests/foot_probe_tests.py").is_file())
        self.assertIn("tests/foot_probe_tests.py", MAKEFILE.read_text(encoding="utf-8"))


class SharedDataDocs(unittest.TestCase):
    """#781 S5: one parameter file, two loaders, and a job that runs both."""

    DOC = ROOT / "shared/sports_core/BALL_PHYSICS.md"
    PARAMS = ROOT / "shared/sports_core/params"
    AUSSIE_LOADER = ROOT / "aussies_rules_3d/src/sim/ballParams.ts"
    AUSSIE_MODEL = ROOT / "aussies_rules_3d/src/sim/sharedBall.ts"
    PARITY = ROOT / ".github/workflows/sports-ball-parity.yml"

    def test_the_aussie_game_reads_the_shared_file_instead_of_copying_it(self):
        loader = self.AUSSIE_LOADER.read_text(encoding="utf-8")
        self.assertIn("?raw", loader)
        self.assertIn("params/ball_aussie.txt", loader)
        # The model must take its parameters from the file, not restate them.
        model = self.AUSSIE_MODEL.read_text(encoding="utf-8")
        self.assertIn("AUSSIE_BALL_FILE", model)
        self.assertNotIn("dragLinear: f(0.06)", model,
                         "the Aussie parameters are typed out in sharedBall.ts again")

    def test_every_ball_file_is_checked_against_its_constructor(self):
        makefile = MAKEFILE.read_text(encoding="utf-8")
        self.assertIn("ball_physics_tests --params", makefile)
        tests = (ROOT / "shared/sports_core/tests/ball_physics_tests.c").read_text(encoding="utf-8")
        for name in ("ball_gaelic.txt", "ball_hurling.txt", "ball_aussie.txt"):
            self.assertIn(name, tests, "the params check does not cover " + name)
        self.assertTrue(all((self.PARAMS / n).exists() for n in
                            ("ball_gaelic.txt", "ball_hurling.txt", "ball_aussie.txt")))

    def test_a_ci_job_runs_all_three_implementations(self):
        """The TypeScript port was checked only on the machine that wrote it."""
        workflow = self.PARITY.read_text(encoding="utf-8")
        for spec in ("sharedBallVectors.spec.ts", "ballParams.spec.ts",
                     "dropPrediction.spec.ts", "test_ball_physics_vectors.py",
                     "--params shared/sports_core/params"):
            self.assertIn(spec, workflow, "the parity job does not run " + spec)
        # ... and the doc says where it is, or nobody will find it.
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        self.assertIn("sports-ball-parity.yml", doc)
        self.assertIn("ballParams.ts", doc)

    def test_prediction_is_documented_as_decided_and_reversible(self):
        """The exact predictor ships (2026-11-29); the doc says what it cost and how to undo it."""
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        self.assertIn("predictDrop", doc)
        self.assertIn("setDropModel('exact')", doc)
        self.assertIn("ships since 2026-11-29", doc)
        # ... the bug the first measurement exposed is written down, not just the
        # feature, and so is how to go back.
        self.assertIn("while still rising", doc)
        self.assertIn("marks again", doc)
        self.assertIn("setDropModel('legacy')", doc)
        ball = (ROOT / "aussies_rules_3d/src/sim/ball.ts").read_text(encoding="utf-8")
        self.assertIn("function stepFlight(", ball)
        self.assertIn("setDropModel", ball)
        # The shipped defaults are the decision, not a leftover.
        self.assertIn("let ballModel: BallModel = 'shared';", ball)
        self.assertIn("let dropModel: DropModel = 'exact';", ball)
        # The prediction must be stepped through the active model, and the model
        # must be part of the cache key or a switch hands back the old answer.
        self.assertIn("ballModel}|", ball)


class ContestImpulseDocs(unittest.TestCase):
    """#781 S4: contest impulses are suggested by the core and decided by the rules."""

    DOC = ROOT / "shared/sports_core/CONTEST_PHYSICS.md"
    HEADER = ROOT / "shared/sports_core/contest_impulse.h"
    CORE = ROOT / "shared/sports_core/contest_impulse.c"
    VECTORS = ROOT / "shared/sports_core/contracts/contest_impulse_vectors.json"
    PARAMS = ROOT / "shared/sports_core/params/contest_gaelic.txt"
    GAME_C = GAME / "src/game.c"

    def test_model_is_versioned_and_the_vectors_carry_the_version(self):
        self.assertRegex(self.HEADER.read_text(encoding="utf-8"), r"#define SPORTS_CONTEST_MODEL_VERSION \d+u")
        self.assertIn('"model_version"', self.VECTORS.read_text(encoding="utf-8"))

    def test_specification_is_a_numbered_sequence_in_the_header(self):
        header = self.HEADER.read_text(encoding="utf-8")
        for step in ("1. Closing speed", "2. Apparent mass", "3. Normal impulse",
                     "4. Tangential impulse", "5. Velocity change", "6. Disturbance"):
            self.assertIn(step, header)
        self.assertIn("order of operations", header)

    def test_the_rules_engine_keeps_the_decision(self):
        """The solver must never learn what a foul is."""
        core = self.CORE.read_text(encoding="utf-8")
        for word in ("foul", "card", "possession", "offside", "mark"):
            self.assertNotIn(word, core.lower(), f"the solver has started to know about {word!r}")
        header = self.HEADER.read_text(encoding="utf-8")
        self.assertIn("never decides whether a contest is legal", header)
        # ... and the game only uses it behind a toggle.
        game = self.GAME_C.read_text(encoding="utf-8")
        self.assertIn("game->contest_physics", game)
        self.assertIn("GF_CONTEST_PHYSICS", (GAME / "src/main.c").read_text(encoding="utf-8"))

    def test_vectors_and_parameter_file_are_wired_into_the_test_target(self):
        makefile = MAKEFILE.read_text(encoding="utf-8")
        self.assertIn("contest_impulse_tests --check", makefile)
        self.assertIn("contest_impulse_tests --params", makefile)
        self.assertIn("contest_impulse.c", makefile)

    KEYS = {"restitution", "friction", "brace_mass_gain", "min_closing_speed",
            "max_impulse", "stumble_speed_ref", "default_mass_kg"}

    def test_parameter_file_sections_and_keys_are_documented(self):
        header = self.HEADER.read_text(encoding="utf-8")
        for key in self.KEYS:
            self.assertIn(key, header, "the header does not document " + key)
        sections = set()
        for line in self.PARAMS.read_text(encoding="utf-8").splitlines():
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            if line.startswith("["):
                sections.add(line.strip("[]"))
                continue
            self.assertIn("=", line)
            self.assertIn(line.split("=", 1)[0].strip(), self.KEYS,
                          f"contest_gaelic.txt uses a key the header does not document: {line!r}")
        self.assertEqual(sections, {"high_ball", "shoulder", "tackle"})
        # The doc has to name the file and the toggle or nobody can find them.
        doc = " ".join(self.DOC.read_text(encoding="utf-8").split())
        self.assertIn("contest_gaelic.txt", doc)
        self.assertIn("GF_CONTEST_PHYSICS", doc)


if __name__ == "__main__":
    unittest.main(verbosity=2)
