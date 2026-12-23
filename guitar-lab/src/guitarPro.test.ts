import { test } from "node:test";
import assert from "node:assert/strict";
import { exportGuitarPro, loadGuitarPro, readGpif, toAlphaTex } from "./guitarPro";
import { scoreToPiece } from "./tabScore";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const dropD = [64, 59, 55, 50, 45, 38];
const standard = [64, 59, 55, 50, 45, 40];

function study() {
  const bars = Array.from({ length: 4 }, (_, i) => ({ number: i + 1, time: i * 2 }));
  const lead = [
    { time: 0, duration: 0.5, midi: 55, string: 3, fret: 0, bar: 1 },
    { time: 0.5, duration: 0.5, midi: 57, string: 3, fret: 2, bar: 1 },
    { time: 1, duration: 1, midi: 59, string: 2, fret: 0, bar: 1 },
    { time: 2, duration: 2, midi: 62, string: 2, fret: 3, bar: 2 },
  ];
  const rhythm = [
    { time: 0, duration: 1, midi: 38, string: 6, fret: 0, bar: 1 },
    { time: 0, duration: 1, midi: 45, string: 5, fret: 0, bar: 1 },
    { time: 0, duration: 1, midi: 50, string: 4, fret: 0, bar: 1 },
    { time: 2, duration: 2, midi: 41, string: 6, fret: 3, bar: 2 },
    { time: 2, duration: 2, midi: 48, string: 5, fret: 3, bar: 2 },
  ];
  return {
    title: "Synthetic two-guitar study",
    artist: "Guitar Lab",
    bpm: 120,
    duration: 8,
    bars,
    sections: [
      { name: "Verse", start: 0 },
      { name: "Chorus", start: 4 },
    ],
    tempoChanges: [
      { time: 0, bpm: 120 },
      { time: 4, bpm: 90 },
    ],
    tracks: [
      { name: "Lead", notes: lead, tuning: standard, program: 30 },
      { name: "Rhythm", notes: rhythm, tuning: dropD, program: 29 },
    ],
  };
}

test("alphaTex names tracks, tuning, sections and a tempo change", () => {
  const tex = toAlphaTex(study());
  assert.match(tex, /\\track "Lead"/);
  assert.match(tex, /\\track "Rhythm"/);
  assert.match(tex, /\\section "Verse"/);
  assert.match(tex, /\\section "Chorus"/);
  assert.match(tex, /\\tempo 90/);
  assert.match(tex, /d2/);
});

test("GP7 export round-trips through alphaTab with strings, frets, tracks and sections", () => {
  const spec = study();
  const bytes = exportGuitarPro(spec);
  assert.ok(bytes.length > 100);
  assert.equal(bytes[0], 0x50); // PK zip
  assert.equal(bytes[1], 0x4b);
  const score = loadGuitarPro(bytes);
  assert.equal(score.tracks.length, 2);
  assert.equal(score.tracks[0].name, "Lead");
  assert.equal(score.tracks[1].name, "Rhythm");
  assert.deepEqual([...score.tracks[1].staves[0].tuning], dropD);
  const lead = scoreToPiece(score, 0);
  const rhythm = scoreToPiece(score, 1);
  assert.deepEqual(
    lead.notes.map((n) => [n.midi, n.string, n.fret]),
    spec.tracks[0].notes.map((n) => [n.midi, n.string, n.fret]),
  );
  assert.ok(rhythm.notes.some((n) => n.string === 6 && n.fret === 0 && n.midi === 38));
  const sections = score.masterBars.map((m) => m.section?.text).filter(Boolean);
  assert.ok(sections.includes("Verse"), String(sections));
  assert.ok(sections.includes("Chorus"), String(sections));
  const tempos = score.masterBars.flatMap((m) => m.tempoAutomations.map((a) => a.value));
  assert.ok(tempos.includes(90) || score.masterBars.some((m) => m.tempoAutomations.some((a) => a.value === 90)), String(tempos));
});

test("GP7 zip contains score.gpif with tuning, tempo, frets and section markers", async () => {
  const bytes = exportGuitarPro(study());
  const gpif = await readGpif(bytes);
  assert.match(gpif, /<GPIF>/);
  assert.match(gpif, /<Title>/);
  assert.match(gpif, /Synthetic two-guitar study/);
  assert.match(gpif, /<Pitches>38 45 50 55 59 64<\/Pitches>/);
  assert.match(gpif, /<Pitches>40 45 50 55 59 64<\/Pitches>/);
  assert.match(gpif, /Tempo/);
  assert.match(gpif, /120/);
  assert.match(gpif, /90/);
  assert.match(gpif, /Verse/);
  assert.match(gpif, /Chorus/);
  assert.match(gpif, /<String>/);
  assert.match(gpif, /<Fret>/);
  assert.match(gpif, /Lead/);
  assert.match(gpif, /Rhythm/);
});

test("existing alphaTab GP7 fixture still opens", () => {
  const path = fileURLToPath(new URL("../tests/fixtures/drop-d-riff.gp", import.meta.url));
  const bytes = new Uint8Array(readFileSync(path));
  const score = loadGuitarPro(bytes);
  const piece = scoreToPiece(score, 0);
  assert.ok(piece.notes.length > 10);
  assert.deepEqual(piece.tuning, dropD);
});

test("library licence for GP export is the existing MPL-2.0 alphaTab package", () => {
  const pkg = JSON.parse(readFileSync(fileURLToPath(new URL("../package.json", import.meta.url)), "utf8"));
  assert.equal(pkg.dependencies["@coderline/alphatab"] != null, true);
  assert.equal(pkg.dependencies["pyguitarpro"], undefined);
  const licence = readFileSync(fileURLToPath(new URL("../node_modules/@coderline/alphatab/package.json", import.meta.url)), "utf8");
  assert.match(licence, /MPL-2.0/);
});
