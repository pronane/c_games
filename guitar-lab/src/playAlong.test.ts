import { test } from "node:test";
import assert from "node:assert/strict";
import {
  buildHighway,
  compensateLatency,
  detectOnset,
  highwayX,
  liveFeedback,
  scoreOnsets,
  soundingAt,
  summarise,
  HIT_WINDOW,
  LATE_WINDOW,
  CLARITY_SURE,
} from "./playAlongLogic";
import { padEdges, readPad, EMPTY_PAD } from "./gamepad";
import { tunerStatus } from "./tuner";

const OPEN = [64, 59, 55, 50, 45, 40];

test("highway places notes on strings and groups a chord", () => {
  const notes = buildHighway(
    [
      { time: 1, duration: 0.4, midi: 40, string: 6, fret: 0 },
      { time: 1.01, duration: 0.4, midi: 47, string: 5, fret: 2 },
      { time: 1.02, duration: 0.4, midi: 52, string: 4, fret: 2 },
      { time: 2, duration: 0.3, midi: 64 },
    ],
    OPEN,
    22,
  );
  assert.equal(notes.length, 4);
  assert.equal(notes[0].group, notes[1].group);
  assert.equal(notes[1].group, notes[2].group);
  assert.notEqual(notes[2].group, notes[3].group);
  assert.equal(notes[3].string, 1);
  assert.equal(notes[3].fret, 0);
});

test("latency compensation moves a late hearing back onto the song clock", () => {
  assert.equal(compensateLatency(1.08, 0.08), 1);
  assert.equal(compensateLatency(1.08, 0), 1.08);
});

test("perfect, early, late and missed hits", () => {
  const notes = buildHighway(
    [
      { time: 1, duration: 0.2, midi: 64, string: 1, fret: 0 },
      { time: 2, duration: 0.2, midi: 59, string: 2, fret: 0 },
      { time: 3, duration: 0.2, midi: 55, string: 3, fret: 0 },
      { time: 4, duration: 0.2, midi: 50, string: 4, fret: 0 },
    ],
    OPEN,
    22,
  );
  const scored = scoreOnsets(
    notes,
    [
      { time: 1.02, midi: 64, clarity: 0.97 },
      { time: 2 - HIT_WINDOW - 0.03, midi: 59, clarity: 0.96 },
      { time: 3 + HIT_WINDOW + 0.04, midi: 55, clarity: 0.96 },
    ],
    4 + LATE_WINDOW + 0.01,
  );
  assert.equal(scored.hits, 1);
  assert.equal(scored.early, 1);
  assert.equal(scored.late, 1);
  assert.equal(scored.misses, 1);
  assert.equal(scored.percent, 75);
  assert.equal(scored.maxStreak, 3);
});

test("low-clarity onset is uncertain, not a miss or a wrong note", () => {
  const notes = buildHighway([{ time: 1, duration: 0.2, midi: 64, string: 1, fret: 0 }], OPEN, 22);
  const scored = scoreOnsets(notes, [{ time: 1.01, midi: 64, clarity: CLARITY_SURE - 0.05 }], 1.5);
  assert.equal(scored.uncertain, 1);
  assert.equal(scored.misses, 0);
  assert.equal(scored.percent, null);
});

test("a confident wrong pitch does not steal the written note", () => {
  const notes = buildHighway([{ time: 1, duration: 0.2, midi: 64, string: 1, fret: 0 }], OPEN, 22);
  const scored = scoreOnsets(notes, [{ time: 1.01, midi: 65, clarity: 0.98 }], 1.5);
  assert.equal(scored.misses, 1);
  assert.equal(scored.hits, 0);
});

test("a chord is claimed when any of its tones is heard", () => {
  const notes = buildHighway(
    [
      { time: 1, duration: 0.5, midi: 40, string: 6, fret: 0 },
      { time: 1.01, duration: 0.5, midi: 47, string: 5, fret: 2 },
      { time: 1.02, duration: 0.5, midi: 52, string: 4, fret: 2 },
    ],
    OPEN,
    22,
  );
  const scored = scoreOnsets(notes, [{ time: 1.03, midi: 47, clarity: 0.97 }], 2);
  assert.equal(scored.hits, 3);
  assert.equal(scored.percent, 100);
});

test("streak resets on a miss and percentage ignores uncertain notes", () => {
  const summary = summarise([
    { id: 0, kind: "hit", offset: 0 },
    { id: 1, kind: "hit", offset: 0 },
    { id: 2, kind: "miss", offset: null },
    { id: 3, kind: "late", offset: 0.1 },
    { id: 4, kind: "uncertain", offset: 0 },
  ]);
  assert.equal(summary.maxStreak, 2);
  assert.equal(summary.streak, 1);
  assert.equal(summary.percent, 75);
});

test("live feedback is uncertain when clarity is low", () => {
  const sure = liveFeedback({ hz: 329.63, clarity: 0.97 }, [64]);
  assert.equal(sure.status, "right");
  const wrong = liveFeedback({ hz: 349.23, clarity: 0.97 }, [64]);
  assert.equal(wrong.status, "wrong");
  const unsure = liveFeedback({ hz: 349.23, clarity: 0.7 }, [64]);
  assert.equal(unsure.status, "uncertain");
  assert.equal(liveFeedback(null, [64]).status, "uncertain");
});

test("tuner status never calls a weak reading sharp or flat", () => {
  assert.equal(tunerStatus(null, null), "silent");
  assert.equal(tunerStatus({ hz: 442, clarity: 0.7 }, 8), "uncertain");
  assert.equal(tunerStatus({ hz: 440, clarity: 0.97 }, 1), "in-tune");
  assert.equal(tunerStatus({ hz: 445, clarity: 0.97 }, 20), "sharp");
  assert.equal(tunerStatus({ hz: 430, clarity: 0.97 }, -40), "flat");
});

test("highway x is 0 on the hit line and 1 a look-ahead later", () => {
  assert.equal(highwayX(2, 2, 2.5), 0);
  assert.equal(highwayX(4.5, 2, 2.5), 1);
});

test("onset detector needs a jump and respects debounce", () => {
  assert.equal(detectOnset(0.05, 0.01, 1, 0), true);
  assert.equal(detectOnset(0.05, 0.01, 1.02, 1), false);
  assert.equal(detectOnset(0.005, 0.004, 2, 0), false);
});

test("sounding notes cover the hit window", () => {
  const notes = buildHighway([{ time: 1, duration: 0.4, midi: 64, string: 1, fret: 0 }], OPEN, 22);
  assert.equal(soundingAt(notes, 1).length, 1);
  assert.equal(soundingAt(notes, 1.5).length, 0);
});

test("gamepad A/B/Start map to select, back and pause", () => {
  const pad = {
    connected: true,
    buttons: Array.from({ length: 16 }, (_, i) => ({ pressed: i === 0, value: i === 0 ? 1 : 0 })),
    axes: [0, 0],
  } as unknown as Gamepad;
  const now = readPad([pad]);
  assert.equal(now.select, true);
  assert.deepEqual(padEdges(now, EMPTY_PAD), ["select"]);
  const start = {
    ...pad,
    buttons: Array.from({ length: 16 }, (_, i) => ({ pressed: i === 9, value: i === 9 ? 1 : 0 })),
  } as unknown as Gamepad;
  assert.deepEqual(padEdges(readPad([start]), EMPTY_PAD), ["pause"]);
  const back = {
    ...pad,
    buttons: Array.from({ length: 16 }, (_, i) => ({ pressed: i === 1, value: i === 1 ? 1 : 0 })),
  } as unknown as Gamepad;
  assert.deepEqual(padEdges(readPad([back]), EMPTY_PAD), ["back"]);
});
