import { test } from "node:test";
import assert from "node:assert/strict";
import {
  DEFAULT_SMART_LOOP,
  countInSeconds,
  emptyProgress,
  judgePass,
  selectBars,
} from "./smartLoop";

const loop = { ...DEFAULT_SMART_LOOP, on: true, needed: 2, start: 0.6, step: 0.05, pass: 85 };

test("bar click starts a one-bar loop; shift-click extends the range", () => {
  assert.deepEqual(selectBars({ from: 1, to: 4 }, 6, false), { from: 6, to: 6 });
  assert.deepEqual(selectBars({ from: 6, to: 6 }, 3, true), { from: 3, to: 6 });
  assert.deepEqual(selectBars({ from: 3, to: 6 }, 8, true), { from: 3, to: 8 });
});

test("two clean passes raise the tempo; a miss drops it back", () => {
  let p = emptyProgress(3, 6, 0.6, 1);
  let j = judgePass(loop, p, 90, 2);
  assert.equal(j.speed, 0.6);
  assert.equal(j.progress.clean, 1);
  assert.match(j.status, /clean pass 1 of 2/);
  j = judgePass(loop, j.progress, 88, 3);
  assert.equal(j.speed, 0.65);
  assert.equal(j.raised, true);
  assert.equal(j.progress.clean, 0);
  j = judgePass(loop, j.progress, 70, 4);
  assert.equal(j.speed, 0.6);
  assert.equal(j.dropped, true);
});

test("a miss at the start speed stays there; full speed plus clean passes is done", () => {
  let p = emptyProgress(1, 2, 0.6, 1);
  let j = judgePass(loop, p, 50, 2);
  assert.equal(j.speed, 0.6);
  assert.equal(j.dropped, false);
  p = emptyProgress(1, 2, 1, 1);
  j = judgePass(loop, p, 90, 2);
  j = judgePass(loop, j.progress, 92, 3);
  assert.equal(j.done, true);
  assert.equal(j.speed, 1);
});

test("a missing score holds the current speed", () => {
  const j = judgePass(loop, emptyProgress(1, 4, 0.7, 1), null, 2);
  assert.equal(j.speed, 0.7);
  assert.equal(j.progress.clean, 0);
});

test("count-in lasts four beats at the practice tempo", () => {
  assert.equal(countInSeconds(120, 1), 2);
  assert.equal(countInSeconds(120, 0.5), 4);
});
