import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "validate_full_match_trace.py"
SPEC = importlib.util.spec_from_file_location("validate_full_match_trace", SCRIPT)
VALIDATOR = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(VALIDATOR)


def fixture_records():
    header = {
        "schema": "hurling-full-match-trace-v2",
        "seed": 7,
        "tick_hz": 60,
        "ticks": 252000,
        "visual_review": "required",
        "footage": "not_captured",
    }
    checkpoints = []
    for minute in range(1, 71):
        checkpoints.append({
            "type": "minute_checkpoint",
            "half": 1 if minute <= 35 else 2,
            "minute": minute if minute <= 35 else minute - 35,
            "match_minute": minute,
            "score": {"goals": [0, 0], "points": [0, 0]},
            "state_hash": f"{minute:08x}",
        })
    final = {
        "type": "final",
        "goals": [0, 0],
        "points": [0, 0],
        "event_counts_by_enum_id": [0],
        "final_hash": checkpoints[-1]["state_hash"],
        "simulation_gate": "pass",
        "human_visual_gate": "pending",
    }
    return [header, *checkpoints, final]


class FullMatchTraceTests(unittest.TestCase):
    def write_records(self, records):
        temporary = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", delete=False)
        with temporary:
            for record in records:
                temporary.write(json.dumps(record) + "\n")
        self.addCleanup(Path(temporary.name).unlink, missing_ok=True)
        return Path(temporary.name)

    def test_valid_trace_keeps_visual_gate_pending(self):
        result = VALIDATOR.validate(self.write_records(fixture_records()))
        self.assertEqual(result["checkpoints"], 70)
        self.assertEqual(result["human_visual_gate"], "pending")

    def test_human_visual_gate_cannot_be_marked_pass_by_automation(self):
        records = fixture_records()
        records[-1]["human_visual_gate"] = "pass"
        with self.assertRaises(VALIDATOR.TraceError):
            VALIDATOR.validate(self.write_records(records))

    def test_missing_checkpoint_is_rejected(self):
        records = fixture_records()
        del records[14]
        with self.assertRaises(VALIDATOR.TraceError):
            VALIDATOR.validate(self.write_records(records))

    def test_decreasing_score_is_rejected(self):
        records = fixture_records()
        records[22]["score"]["points"][0] = 2
        records[23]["score"]["points"][0] = 1
        with self.assertRaises(VALIDATOR.TraceError):
            VALIDATOR.validate(self.write_records(records))


if __name__ == "__main__":
    unittest.main()
