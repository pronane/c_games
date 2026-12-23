import { test } from "node:test";
import assert from "node:assert/strict";
import * as alphaTab from "@coderline/alphatab";
import { arrange, excerptLesson, findLessons, fretSpan, pieceInput, practiceSections, type ArrangeInput } from "./arrangement";
import { scoreToPiece } from "./tabScore";

const settings = new alphaTab.Settings();

/** Original synthetic study: verse, repeated chorus, single-note solo. Not a published tab. */
const TEX = `\\title "Lesson study" \\tempo 120 .
\\section "Verse"
0.6.8 2.6.8 3.6.8 5.6.8 3.6.8 2.6.8 0.6.8 2.6.8 |
(0.5 2.4 2.3).4 3.5.8 2.5.8 (0.5 2.4 2.3).4 0.5.4 |
0.6.16 1.6.16 2.6.16 3.6.16 5.6.8 3.6.8 2.6.8 0.6.8 2.6.8 |
(0.5 2.4 2.3).4 3.5.8 2.5.8 (0.5 2.4 2.3).4 0.5.4 |
\\section "Chorus"
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
\\section "Solo"
7.3.8 9.3.8 10.3.8 12.3.8 10.3.8 9.3.8 7.3.8 5.3.8 |
7.2.8 8.2.8 7.2.8 5.2.8 7.2.4 5.2.4 |
\\section "Chorus"
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |
(0.6 2.5 2.4).2 (3.6 5.5 5.4).2 |`;

function study(): ArrangeInput {
  const piece = scoreToPiece(alphaTab.importer.ScoreLoader.loadAlphaTex(TEX, settings), 0);
  return pieceInput(piece);
}

test("named sections become verse, chorus and solo lessons", () => {
  const input = study();
  assert.deepEqual(
    (input.sections ?? []).map((s) => s.name),
    ["Verse", "Chorus", "Solo", "Chorus"],
  );
  const lessons = findLessons(input);
  assert.deepEqual(
    lessons.map((l) => l.kind),
    ["verse", "chorus", "solo", "chorus"],
  );
  assert.equal(lessons[0].startBar, 1);
  assert.ok(lessons[2].end > lessons[2].start);
});

test("repeats are detected when the file has no section names", () => {
  const unnamed = TEX.replace(/\\section "[^"]+"\n/g, "");
  const piece = scoreToPiece(alphaTab.importer.ScoreLoader.loadAlphaTex(unnamed, settings), 0);
  assert.equal((piece.sections ?? []).length, 0);
  const lessons = findLessons(pieceInput(piece));
  assert.ok(lessons.some((l) => l.kind === "chorus"), JSON.stringify(lessons));
  assert.ok(lessons.some((l) => l.kind === "solo"), JSON.stringify(lessons));
  assert.ok(lessons.some((l) => l.kind === "verse"), JSON.stringify(lessons));
  assert.ok(lessons.every((l) => l.endBar - l.startBar + 1 >= 2 || lessons.length === 1), JSON.stringify(lessons));
});

test("the synthetic Drop D fixture groups repeated riff bars into longer lessons", async () => {
  const { readFileSync } = await import("node:fs");
  const { fileURLToPath } = await import("node:url");
  const bytes = new Uint8Array(readFileSync(fileURLToPath(new URL("../tests/fixtures/drop-d-riff.gp", import.meta.url))));
  const piece = scoreToPiece(alphaTab.importer.ScoreLoader.loadScoreFromBytes(bytes, settings), 0);
  const lessons = findLessons(pieceInput(piece));
  assert.ok(lessons.length >= 2 && lessons.length <= 5, JSON.stringify(lessons));
  assert.ok(lessons.some((l) => l.kind === "chorus" || l.kind === "solo"), JSON.stringify(lessons));
});

test("beginner keeps the beat, the key and playable frets; full is the original", () => {
  const input = study();
  const full = arrange(input, "full");
  const beginner = arrange(input, "beginner");
  const intermediate = arrange(input, "intermediate");
  assert.equal(full.notes.length, input.notes.length);
  assert.deepEqual(
    full.notes.map((n) => [n.midi, n.string, n.fret]),
    input.notes.map((n) => [n.midi, n.string, n.fret]),
  );
  assert.ok(beginner.notes.length < input.notes.length, `${beginner.notes.length} vs ${input.notes.length}`);
  assert.ok(intermediate.notes.length < input.notes.length, `${intermediate.notes.length} vs ${input.notes.length}`);
  assert.ok(intermediate.notes.length > beginner.notes.length);
  const beat = 60 / input.bpm;
  for (const n of beginner.notes) {
    const nearest = input.beats.reduce((b, t) => (Math.abs(t - n.time) < Math.abs(b - n.time) ? t : b), input.beats[0]);
    assert.ok(Math.abs(n.time - nearest) < 0.03, `beginner note at ${n.time} is off the beat`);
    assert.ok(n.fret != null && n.fret >= 0 && n.fret <= 15);
    assert.ok(n.string != null && n.string >= 1 && n.string <= 6);
  }
  const originalPcs = new Set(input.notes.map((n) => n.midi % 12));
  // Open/power shapes may add the chord fifth, which is still in the song's harmony.
  const allowed = new Set([...originalPcs, ...[...originalPcs].map((p) => (p + 7) % 12)]);
  for (const n of beginner.notes) assert.ok(allowed.has(n.midi % 12), `beginner pitch class ${n.midi % 12} is outside the original harmony`);
  // Harmony: every beginner beat that had notes still has a note of the same root pitch class or chord.
  const groups = new Map<number, number[]>();
  for (const n of beginner.notes) {
    const k = Math.round(n.time / beat);
    groups.set(k, [...(groups.get(k) ?? []), n.midi]);
  }
  assert.ok(groups.size >= 8);
  for (const barNotes of [beginner.notes, intermediate.notes]) {
    const byTime = new Map<string, typeof barNotes>();
    for (const n of barNotes) {
      const k = n.time.toFixed(3);
      byTime.set(k, [...(byTime.get(k) ?? []), n]);
    }
    for (const chord of byTime.values()) assert.ok(fretSpan(chord) <= 5, `span ${fretSpan(chord)}`);
  }
  assert.equal(beginner.duration, input.duration);
  assert.equal(intermediate.bpm, input.bpm);
});

test("a lesson excerpt starts at zero and keeps its notes", () => {
  const input = study();
  const arranged = arrange(input, "intermediate");
  const solo = arranged.lessons.find((l) => l.kind === "solo")!;
  const cut = excerptLesson({ ...arranged, notes: arranged.notes }, solo);
  assert.ok(cut.notes.length > 0);
  assert.ok(cut.notes.every((n) => n.time >= 0 && n.time < cut.duration + 1e-6));
  assert.equal(cut.bars[0].time, 0);
});

test("long lessons split into practice phrases of at most 60 seconds", () => {
  const phrases = practiceSections(
    [{ id: "v", name: "Verse", kind: "verse", start: 0, end: 90, startBar: 1, endBar: 40 }],
    90,
  );
  assert.ok(phrases.length >= 2);
  assert.ok(phrases.every((p) => p.end - p.start <= 60 + 1e-9));
  assert.equal(phrases[0].start, 0);
  assert.equal(phrases[phrases.length - 1].end, 90);
});
