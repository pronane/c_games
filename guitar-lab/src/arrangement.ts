// Graded versions and verse/chorus/solo lessons from an existing tab or transcription.
// Reuses chord shapes, the tab note model and the song's named sections. Does not
// transcribe or change decoder defaults.
import { chordShape, parseChord, shapeNotes, type Shape } from "./chordShapes";
import type { TabNote, TabPiece } from "./tabScore";

export type Grade = "beginner" | "intermediate" | "full";
export type LessonKind = "verse" | "chorus" | "solo" | "bridge" | "intro" | "outro" | "other";
export type Lesson = {
  id: string;
  name: string;
  kind: LessonKind;
  start: number;
  end: number;
  startBar: number;
  endBar: number;
};
export type ChordHint = { chord: string; start: number; end: number };
export type ArrangeInput = {
  notes: TabNote[];
  bars: { number: number; time: number }[];
  beats: number[];
  bpm: number;
  duration: number;
  tuning: number[];
  capo?: number;
  chords?: ChordHint[];
  sections?: { name: string; start: number; end: number }[];
};
export type Arranged = {
  grade: Grade;
  notes: TabNote[];
  bars: { number: number; time: number }[];
  beats: number[];
  bpm: number;
  duration: number;
  lessons: Lesson[];
};

const ONSET = 0.03;
const BEGINNER_SPAN = 4;
const INTERMEDIATE_SPAN = 5;
const STANDARD = [64, 59, 55, 50, 45, 40];

const NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

export function gradeLabel(grade: Grade) {
  return grade === "beginner" ? "Beginner" : grade === "intermediate" ? "Intermediate" : "Full";
}

function soundingOpen(tuning: number[], capo: number) {
  return tuning.map((m) => m + capo);
}

function isStandard(tuning: number[]) {
  return tuning.length === 6 && STANDARD.every((m, i) => tuning[i] === m);
}

/** Fret span of fretted notes (open strings do not stretch the hand). */
export function fretSpan(notes: { fret: number | null }[]) {
  const frets = notes.map((n) => n.fret).filter((f): f is number => f != null && f > 0);
  return frets.length ? Math.max(...frets) - Math.min(...frets) : 0;
}

function candidates(midi: number, open: number[], maxFret: number) {
  const out: { string: number; fret: number }[] = [];
  for (let s = 0; s < open.length; s++) {
    const fret = midi - open[s];
    if (fret >= 0 && fret <= maxFret) out.push({ string: s + 1, fret });
  }
  return out;
}

function placeOne(
  midi: number,
  open: number[],
  maxFret: number,
  preferFret: number | null,
  maxSpan: number,
): { string: number; fret: number } | null {
  const opts = candidates(midi, open, maxFret);
  if (!opts.length) return null;
  return opts.sort((a, b) => {
    const da = preferFret == null ? a.fret : Math.abs(a.fret - preferFret) + (a.fret === 0 ? -0.2 : 0);
    const db = preferFret == null ? b.fret : Math.abs(b.fret - preferFret) + (b.fret === 0 ? -0.2 : 0);
    const spanA = preferFret != null && a.fret > 0 && preferFret > 0 ? Math.abs(a.fret - preferFret) : 0;
    const spanB = preferFret != null && b.fret > 0 && preferFret > 0 ? Math.abs(b.fret - preferFret) : 0;
    return da - db || spanA - spanB || a.fret - b.fret || (spanA > maxSpan ? 1 : 0) - (spanB > maxSpan ? 1 : 0);
  })[0];
}

function placeGroup(
  group: TabNote[],
  open: number[],
  maxFret: number,
  maxSpan: number,
  hand: number | null,
): TabNote[] {
  const ordered = [...group].sort((a, b) => a.midi - b.midi);
  const used = new Set<number>();
  const placed: TabNote[] = [];
  let anchor = hand;
  for (const n of ordered) {
    const keep =
      n.string != null &&
      n.fret != null &&
      n.string >= 1 &&
      n.string <= open.length &&
      open[n.string - 1] + n.fret === n.midi &&
      !used.has(n.string);
    let choice = keep ? { string: n.string!, fret: n.fret! } : null;
    if (choice && anchor != null && choice.fret > 0 && Math.abs(choice.fret - anchor) > maxSpan) choice = null;
    if (!choice) {
      const opts = candidates(n.midi, open, maxFret).filter((c) => !used.has(c.string));
      const ranked = opts.sort((a, b) => {
        const span = (c: { fret: number }) =>
          anchor == null || c.fret === 0 || anchor === 0 ? 0 : Math.abs(c.fret - anchor);
        const over = (c: { fret: number }) => (span(c) > maxSpan ? 10 : 0);
        return over(a) - over(b) || span(a) - span(b) || a.fret - b.fret;
      });
      choice = ranked[0] ?? placeOne(n.midi, open, maxFret, anchor, maxSpan);
    }
    if (!choice) {
      placed.push({ ...n, string: n.string, fret: n.fret });
      continue;
    }
    used.add(choice.string);
    if (choice.fret > 0) anchor = choice.fret;
    placed.push({ ...n, string: choice.string, fret: choice.fret });
  }
  // If the chord still overspans, refinger from the lowest fret that covers every pitch.
  if (fretSpan(placed) > maxSpan) {
    const retry = refingerSpan(ordered, open, maxFret, maxSpan);
    if (retry) return retry.map((p, i) => ({ ...ordered[i], string: p.string, fret: p.fret }));
  }
  return placed;
}

function refingerSpan(group: TabNote[], open: number[], maxFret: number, maxSpan: number): { string: number; fret: number }[] | null {
  let best: { string: number; fret: number }[] | null = null;
  let bestCost = Infinity;
  const search = (i: number, used: Set<number>, acc: { string: number; fret: number }[]) => {
    if (i === group.length) {
      const span = fretSpan(acc);
      if (span > maxSpan) return;
      const frets = acc.map((c) => c.fret);
      const cost = span * 4 + Math.max(...frets) + frets.reduce((s, f) => s + f, 0) * 0.1;
      if (cost < bestCost) {
        bestCost = cost;
        best = acc.map((c) => ({ ...c }));
      }
      return;
    }
    for (const c of candidates(group[i].midi, open, maxFret)) {
      if (used.has(c.string)) continue;
      used.add(c.string);
      acc.push(c);
      search(i + 1, used, acc);
      acc.pop();
      used.delete(c.string);
    }
  };
  search(0, new Set(), []);
  return best;
}

export function fingerNotes(notes: TabNote[], tuning: number[], capo = 0, maxSpan = INTERMEDIATE_SPAN, maxFret = 24) {
  if (!tuning.length) return notes.map((n) => ({ ...n }));
  const open = soundingOpen(tuning, capo);
  const groups = onsetGroups(notes);
  const out: TabNote[] = [];
  let hand: number | null = null;
  for (const g of groups) {
    const placed = placeGroup(g, open, maxFret, maxSpan, hand);
    const frets = placed.map((n) => n.fret).filter((f): f is number => f != null && f > 0);
    if (frets.length) hand = Math.round(frets.reduce((s, f) => s + f, 0) / frets.length);
    out.push(...placed);
  }
  return out.sort((a, b) => a.time - b.time || a.midi - b.midi);
}

export function onsetGroups(notes: TabNote[], window = ONSET) {
  const sorted = [...notes].sort((a, b) => a.time - b.time || a.midi - b.midi);
  const groups: TabNote[][] = [];
  for (const n of sorted) {
    const last = groups[groups.length - 1];
    if (last && Math.abs(n.time - last[0].time) <= window) last.push(n);
    else groups.push([n]);
  }
  return groups;
}

function barIndex(bars: { time: number }[], t: number) {
  let i = 0;
  while (i + 1 < bars.length && bars[i + 1].time <= t + 1e-6) i++;
  return i;
}

function barEnd(bars: { time: number }[], duration: number, i: number) {
  return i + 1 < bars.length ? bars[i + 1].time : duration;
}

function nearest(values: number[], t: number) {
  if (!values.length) return t;
  let best = values[0];
  for (const v of values) if (Math.abs(v - t) < Math.abs(best - t)) best = v;
  return best;
}

function inferChordName(midis: number[], hint?: string | null) {
  if (hint && hint !== "N" && parseChord(hint)) return hint;
  if (!midis.length) return null;
  const pcs = new Set(midis.map((m) => ((m % 12) + 12) % 12));
  const bass = ((Math.min(...midis) % 12) + 12) % 12;
  const qualities: [string, number[]][] = [
    ["5", [0, 7]],
    ["", [0, 4, 7]],
    ["m", [0, 3, 7]],
    ["7", [0, 4, 7, 10]],
    ["m7", [0, 3, 7, 10]],
    ["sus4", [0, 5, 7]],
    ["sus2", [0, 2, 7]],
  ];
  let best: { name: string; score: number } | null = null;
  for (const root of [bass, ...pcs]) {
    for (const [q, ints] of qualities) {
      const tones = ints.map((i) => (root + i) % 12);
      const hit = tones.filter((t) => pcs.has(t)).length;
      const extra = [...pcs].filter((p) => !tones.includes(p)).length;
      const score = hit * 2 - extra + (root === bass ? 0.5 : 0) + (pcs.has(root) ? 0.3 : 0);
      if (hit >= Math.min(2, tones.length) && (!best || score > best.score))
        best = { name: NAMES[root] + q, score };
    }
  }
  return best?.name ?? NAMES[bass];
}

function chordAt(chords: ChordHint[] | undefined, t: number) {
  return chords?.find((c) => c.start - 1e-6 <= t && t < c.end)?.chord ?? null;
}

function shapeToNotes(shape: Shape, tuning: number[], capo: number, time: number, duration: number, bar: number): TabNote[] {
  // chordShapes lists frets from the lowest string; tab strings count from the highest.
  const openLow = [...tuning].reverse();
  const notes: TabNote[] = [];
  shape.frets.forEach((fret, i) => {
    if (fret == null) return;
    const string = tuning.length - i;
    notes.push({
      time,
      duration,
      midi: openLow[i] + fret + capo,
      string,
      fret,
      bar,
    });
  });
  return notes;
}

function powerChord(rootMidi: number, tuning: number[], capo: number, time: number, duration: number, bar: number, maxFret: number): TabNote[] {
  const open = soundingOpen(tuning, capo);
  const rootPc = ((rootMidi % 12) + 12) % 12;
  let root: { string: number; fret: number; midi: number } | null = null;
  for (let s = open.length; s >= 1; s--) {
    for (let fret = 0; fret <= Math.min(7, maxFret); fret++) {
      const midi = open[s - 1] + fret;
      if (((midi % 12) + 12) % 12 === rootPc) {
        root = { string: s, fret, midi };
        break;
      }
    }
    if (root) break;
  }
  if (!root) {
    const one = placeOne(rootMidi, open, maxFret, 0, BEGINNER_SPAN);
    return one ? [{ time, duration, midi: rootMidi, string: one.string, fret: one.fret, bar }] : [];
  }
  const fifthMidi = root.midi + 7;
  const fifth = candidates(fifthMidi, open, maxFret)
    .filter((c) => c.string !== root!.string)
    .sort((a, b) => Math.abs(a.fret - root!.fret) - Math.abs(b.fret - root!.fret) || a.fret - b.fret)[0];
  const notes: TabNote[] = [{ time, duration, midi: root.midi, string: root.string, fret: root.fret, bar }];
  if (fifth) notes.push({ time, duration, midi: fifthMidi, string: fifth.string, fret: fifth.fret, bar });
  return notes;
}

function beatGrid(input: ArrangeInput) {
  if (input.beats.length >= 2) return input.beats;
  const step = 60 / (input.bpm || 120);
  const beats: number[] = [];
  for (let t = 0; t < input.duration - 1e-6; t += step) beats.push(t);
  return beats.length ? beats : [0];
}

function eighthGrid(beats: number[]) {
  const out: number[] = [];
  for (let i = 0; i < beats.length; i++) {
    out.push(beats[i]);
    const next = beats[i + 1] ?? beats[i] + (beats[i] - (beats[i - 1] ?? beats[i] - 0.5));
    out.push((beats[i] + next) / 2);
  }
  return out;
}

function notesIn(notes: TabNote[], from: number, to: number) {
  return notes.filter((n) => n.time >= from - 1e-6 && n.time < to - 1e-6);
}

function simplifyBeginner(input: ArrangeInput): TabNote[] {
  const beats = beatGrid(input);
  const open = soundingOpen(input.tuning, input.capo ?? 0);
  const standard = isStandard(input.tuning) && !(input.capo ?? 0);
  const out: TabNote[] = [];
  for (let i = 0; i < beats.length; i++) {
    const t = beats[i];
    const next = beats[i + 1] ?? input.duration;
    const window = notesIn(input.notes, t - (i ? (t - beats[i - 1]) / 2 : 0.06), next - (next - t) / 2);
    if (!window.length) continue;
    const bar = barIndex(input.bars, t) + 1;
    const duration = Math.max(0.08, next - t);
    const chordal = onsetGroups(window).some((g) => g.length >= 2) || new Set(window.map((n) => n.midi % 12)).size >= 3;
    if (chordal && input.tuning.length >= 4) {
      const name = inferChordName(
        window.map((n) => n.midi),
        chordAt(input.chords, t),
      );
      const parsed = name ? parseChord(name) : null;
      if (standard && name) {
        const openShape = chordShape(name) ?? (parsed ? chordShape(NAMES[parsed.root]) : null);
        if (openShape && (openShape.barre == null || openShape.barre <= 1 || chordShape(name)?.barre == null)) {
          const shaped = shapeToNotes(openShape, input.tuning, input.capo ?? 0, t, duration, bar);
          if (shaped.length) {
            out.push(...shaped);
            continue;
          }
        }
        const power = parsed ? chordShape(NAMES[parsed.root] + "5") : null;
        if (power) {
          out.push(...shapeToNotes(power, input.tuning, input.capo ?? 0, t, duration, bar));
          continue;
        }
      }
      const rootMidi = Math.min(...window.map((n) => n.midi));
      out.push(...powerChord(rootMidi, input.tuning, input.capo ?? 0, t, duration, bar, 12));
      continue;
    }
    // Melody / roots: the note closest to the beat, preferring the lowest of a near-tie.
    const ranked = [...window].sort(
      (a, b) => Math.abs(a.time - t) - Math.abs(b.time - t) || a.midi - b.midi,
    );
    const pick = ranked[0];
    const placed = placeOne(pick.midi, open, 12, 0, BEGINNER_SPAN);
    out.push({
      ...pick,
      time: t,
      duration,
      bar,
      string: placed?.string ?? pick.string,
      fret: placed?.fret ?? pick.fret,
      palmMute: undefined,
      letRing: undefined,
      bend: undefined,
    });
  }
  return fingerNotes(out, input.tuning, input.capo ?? 0, BEGINNER_SPAN, 15);
}

function simplifyIntermediate(input: ArrangeInput): TabNote[] {
  const beats = beatGrid(input);
  const grid = eighthGrid(beats);
  const sixteenth = (beats[1] ?? 0.5) - beats[0] > 0 ? ((beats[1] ?? beats[0] + 0.5) - beats[0]) / 4 : 0.125;
  const kept: TabNote[] = [];
  for (const g of onsetGroups(input.notes)) {
    const t = g[0].time;
    const onEighth = Math.abs(nearest(grid, t) - t) <= sixteenth * 0.6;
    const longEnough = g.some((n) => n.duration >= sixteenth * 0.9);
    const chord = g.length >= 2;
    // Drop short off-grid ornaments, grace-like notes and leftover embellishments.
    if (!onEighth && !chord && !longEnough) continue;
    if (!onEighth && g.every((n) => n.duration < sixteenth * 1.1) && !chord) continue;
    const snap = nearest(grid, t);
    const bar = barIndex(input.bars, snap) + 1;
    const slim = g.length > 4 ? [...g].sort((a, b) => a.midi - b.midi).filter((_, i, a) => i === 0 || i === a.length - 1 || i === Math.floor(a.length / 2)) : g;
    for (const n of slim) {
      kept.push({
        ...n,
        time: snap,
        bar,
        bend: n.bend && n.duration >= sixteenth * 2 ? n.bend : undefined,
      });
    }
  }
  // Merge consecutive duplicates created by snapping.
  const merged: TabNote[] = [];
  for (const n of kept.sort((a, b) => a.time - b.time || a.midi - b.midi)) {
    const prev = [...merged].reverse().find((p) => p.midi === n.midi && p.string === n.string && Math.abs(p.time - n.time) < 1e-4);
    if (prev) {
      prev.duration = Math.max(prev.duration, n.time + n.duration - prev.time);
      continue;
    }
    merged.push({ ...n });
  }
  return fingerNotes(merged, input.tuning, input.capo ?? 0, INTERMEDIATE_SPAN);
}

function barSignature(notes: TabNote[], bars: { time: number }[], duration: number, i: number) {
  const from = bars[i]?.time ?? 0,
    to = barEnd(bars, duration, i);
  const slice = notesIn(notes, from, to);
  if (!slice.length) return "rest";
  const step = Math.max(0.05, (to - from) / 8);
  const cells: string[] = [];
  for (let c = 0; c < 8; c++) {
    const a = from + c * step,
      b = a + step;
    const pcs = [...new Set(notesIn(slice, a, b).map((n) => n.midi % 12))].sort((x, y) => x - y);
    cells.push(pcs.join("."));
  }
  return cells.join("|");
}

function kindFromName(name: string): LessonKind {
  const n = name.toLowerCase();
  if (/\b(chorus|refrain|hook)\b/.test(n)) return "chorus";
  if (/\b(solo|lead)\b/.test(n)) return "solo";
  if (/\b(verse)\b/.test(n)) return "verse";
  if (/\b(bridge)\b/.test(n)) return "bridge";
  if (/\b(intro)\b/.test(n)) return "intro";
  if (/\b(outro|ending|coda)\b/.test(n)) return "outro";
  return "other";
}

function lesson(name: string, kind: LessonKind, start: number, end: number, startBar: number, endBar: number, i: number): Lesson {
  return { id: `${kind}-${i}-${startBar}`, name, kind, start, end: Math.max(start + 0.1, end), startBar, endBar };
}

function namedLessons(input: ArrangeInput): Lesson[] | null {
  const named = (input.sections ?? []).filter((s) => s.name.trim() && s.end > s.start);
  if (!named.length) return null;
  return named.map((s, i) => {
    const startBar = barIndex(input.bars, s.start) + 1;
    const endBar = Math.max(startBar, barIndex(input.bars, Math.max(s.start, s.end - 1e-3)) + 1);
    return lesson(s.name.trim(), kindFromName(s.name), s.start, s.end, startBar, endBar, i);
  });
}

function phraseSignature(sigs: string[], start: number, len: number) {
  return sigs.slice(start, start + len).join("||");
}

function detectRepeatLessons(input: ArrangeInput): Lesson[] {
  const bars = input.bars.length ? input.bars : [{ number: 1, time: 0 }];
  const sigs = bars.map((_, i) => barSignature(input.notes, bars, input.duration, i));
  const labels: (LessonKind | null)[] = bars.map(() => null);
  // Prefer longer repeated phrases so a two-bar riff is one chorus, not four one-bar lessons.
  for (const len of [8, 4, 2]) {
    if (bars.length < len * 2) continue;
    const counts = new Map<string, number>();
    for (let i = 0; i + len <= bars.length; i++) {
      const key = phraseSignature(sigs, i, len);
      if (key.includes("rest") && sigs.slice(i, i + len).every((s) => s === "rest")) continue;
      counts.set(key, (counts.get(key) ?? 0) + 1);
    }
    for (let i = 0; i + len <= bars.length; i++) {
      if (labels.slice(i, i + len).some((l) => l != null)) continue;
      const key = phraseSignature(sigs, i, len);
      if ((counts.get(key) ?? 0) >= 2) for (let k = 0; k < len; k++) labels[i + k] = "chorus";
    }
  }
  let i = 0;
  while (i < labels.length) {
    if (labels[i]) {
      i++;
      continue;
    }
    let j = i + 1;
    while (j < labels.length && !labels[j]) j++;
    const slice = notesIn(input.notes, bars[i].time, j < bars.length ? bars[j].time : input.duration);
    const groups = onsetGroups(slice);
    const chords = groups.filter((g) => g.length >= 2).length;
    const kind: LessonKind = j - i >= 2 && groups.length > 0 && chords === 0 && slice.length >= 4 ? "solo" : "verse";
    for (let k = i; k < j; k++) labels[k] = kind;
    i = j;
  }
  const lessons: Lesson[] = [];
  i = 0;
  const namesUsed: Record<string, number> = {};
  while (i < labels.length) {
    let j = i + 1;
    while (j < labels.length && labels[j] === labels[i]) j++;
    const kind = labels[i] ?? "verse";
    namesUsed[kind] = (namesUsed[kind] ?? 0) + 1;
    const title = kind[0].toUpperCase() + kind.slice(1);
    const repeats = labels.filter((l) => l === kind).length > j - i;
    const name = repeats || namesUsed[kind] > 1 ? `${title} ${namesUsed[kind]}` : title;
    const start = bars[i].time;
    const end = j < bars.length ? bars[j].time : input.duration;
    lessons.push(lesson(name, kind, start, end, i + 1, j, lessons.length));
    i = j;
  }
  return lessons.length ? lessons : [lesson("Verse", "verse", 0, input.duration, 1, bars.length, 0)];
}

export function findLessons(input: ArrangeInput): Lesson[] {
  return namedLessons(input) ?? detectRepeatLessons(input);
}

export function arrange(input: ArrangeInput, grade: Grade): Arranged {
  const lessons = findLessons(input);
  const notes =
    grade === "full"
      ? input.notes.map((n) => ({ ...n }))
      : grade === "beginner"
        ? simplifyBeginner(input)
        : simplifyIntermediate(input);
  return {
    grade,
    notes,
    bars: input.bars.map((b) => ({ ...b })),
    beats: input.beats.slice(),
    bpm: input.bpm,
    duration: input.duration,
    lessons,
  };
}

export function excerptLesson<T extends { notes: TabNote[]; bars: { number: number; time: number }[]; beats: number[]; duration: number }>(
  piece: T,
  lesson: Lesson,
): T {
  const from = lesson.start,
    to = lesson.end;
  const notes = piece.notes
    .filter((n) => n.time >= from - 1e-6 && n.time < to)
    .map((n) => ({ ...n, time: n.time - from, bar: Math.max(1, n.bar - lesson.startBar + 1) }));
  const bars = piece.bars
    .filter((b) => b.time >= from - 1e-6 && b.time < to)
    .map((b, i) => ({ number: i + 1, time: b.time - from }));
  const beats = piece.beats.filter((t) => t >= from - 1e-6 && t < to).map((t) => t - from);
  return { ...piece, notes, bars: bars.length ? bars : [{ number: 1, time: 0 }], beats, duration: Math.max(0.1, to - from) };
}

export function pieceInput(piece: TabPiece, extra?: Partial<ArrangeInput>): ArrangeInput {
  return {
    notes: piece.notes,
    bars: piece.bars,
    beats: piece.beats,
    bpm: piece.bpm,
    duration: piece.duration,
    tuning: piece.tuning,
    capo: piece.capo,
    sections: piece.sections,
    ...extra,
  };
}

/** Practice phrases must be 0.1–60 s; split a long lesson without renaming its kind. */
export function practiceSections(lessons: Lesson[], duration: number, maxLen = 60) {
  const out: { name: string; start: number; end: number }[] = [];
  const source = lessons.length ? lessons : [{ name: "Practice phrase", start: 0, end: duration } as Lesson];
  for (const s of source) {
    const start = Math.max(0, s.start),
      end = Math.min(duration, s.end);
    if (end - start < 0.1) continue;
    if (end - start <= maxLen) {
      out.push({ name: s.name, start, end });
      continue;
    }
    let t = start,
      n = 1;
    while (t < end - 0.1) {
      const next = Math.min(end, t + maxLen);
      out.push({ name: `${s.name} (${n})`, start: t, end: next });
      t = next;
      n++;
    }
  }
  return out.length ? out : [{ name: "Practice phrase", start: 0, end: Math.min(20, duration) }];
}
