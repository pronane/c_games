import { test } from "node:test";
import assert from "node:assert/strict";
import { buildPlan, eventsFromReport, findPatterns, type TakeMemory } from "./coach";
import type { CompareReport, DiffNote } from "./compare";

const note = (partial: Partial<DiffNote> & Pick<DiffNote, "id" | "kind" | "bar" | "beat">): DiffNote => ({
  message: "",
  ...partial,
});

const report = (notes: DiffNote[]): CompareReport => ({
  source: "tab",
  label: "Tab",
  summary: { pitch_accuracy: 0.8, timing_accuracy: 0.8, completeness: 0.8, overall: 70 },
  notes,
  bars: [],
  worst_bars: [],
});

test("wrong octave, string change, rush and muted run are labelled from the comparison", () => {
  const events = eventsFromReport(
    report([
      note({ id: 0, kind: "wrong_pitch", bar: 4, beat: 2, target_midi: 64, take_midi: 76, message: "octave" }),
      note({ id: 1, kind: "wrong_string", bar: 5, beat: 1, message: "wrong string" }),
      note({ id: 2, kind: "early", bar: 6, beat: 1, message: "early" }),
      note({ id: 3, kind: "late", bar: 7, beat: 3, target_duration: 0.8, message: "late" }),
      note({ id: 4, kind: "missing", bar: 8, beat: 1 }),
      note({ id: 5, kind: "correct", bar: 8, beat: 1 }),
      note({ id: 6, kind: "correct", bar: 8, beat: 2 }),
      note({ id: 7, kind: "correct", bar: 8, beat: 2 }),
      note({ id: 8, kind: "correct", bar: 8, beat: 3 }),
      note({ id: 9, kind: "correct", bar: 8, beat: 4 }),
    ]),
    { song: "etude", speed: 0.7, at: 1, sectionBars: [6] },
  );
  const kinds = events.map((e) => e.kind);
  assert.ok(kinds.includes("wrong_octave"));
  assert.ok(kinds.includes("string_change"));
  assert.ok(kinds.includes("rush"));
  assert.ok(kinds.includes("section_drift"));
  assert.ok(kinds.includes("late_bend"));
  assert.ok(kinds.includes("muted_run"));
});

test("a pattern needs the same bar on two takes, then the plan names bars and speed", () => {
  const take = (at: number, bar: number): TakeMemory => ({
    at,
    song: "etude",
    from: 4,
    to: 8,
    speed: 0.7,
    score: 68,
    grade: "full",
    events: [{ at, song: "etude", bar, beat: 1, kind: "rush", speed: 0.7, detail: "early" }],
  });
  assert.equal(findPatterns([take(1, 4)]).length, 0);
  const patterns = findPatterns([take(1, 4), take(2, 4)]);
  assert.equal(patterns[0].kind, "rush");
  assert.deepEqual(patterns[0].bars, [4]);
  const plan = buildPlan("etude", "Night Watch", [take(1, 4), take(2, 4)], { grade: "full" });
  assert.match(plan.summary, /bars 4–4 at 60%/);
  assert.match(plan.steps[0].drill, /click/);
  assert.equal(plan.steps[0].grade, "intermediate");
});

test("a clean history asks to keep looping the last range a little faster", () => {
  const plan = buildPlan("etude", "Night Watch", [
    { at: 1, song: "etude", from: 1, to: 4, speed: 0.8, score: 92, grade: "full", events: [] },
  ]);
  assert.match(plan.summary, /85|90|faster|held together|Loop bars 1–4/);
  assert.equal(plan.steps[0].bars[0], 1);
});
