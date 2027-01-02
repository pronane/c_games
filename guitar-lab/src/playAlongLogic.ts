// Play-along highway, live scoring and timing. Pure functions: the canvas UI and tests share them.
import { place } from "./Fretboard";
import type { BoardNote } from "./Fretboard";

export type HighwayNote = {
  id: number;
  time: number;
  duration: number;
  midi: number;
  string: number;
  fret: number;
  /** Notes that start together share a group (a chord). */
  group: number;
};

export type HitKind = "hit" | "early" | "late" | "miss" | "uncertain";

export type PlayedOnset = {
  /** Song time of the attack, already compensated for device latency. */
  time: number;
  midi: number | null;
  clarity: number;
};

export type NoteResult = {
  id: number;
  kind: HitKind;
  /** Seconds late (negative = early). Null when missed or uncertain. */
  offset: number | null;
};

export type ScoreSummary = {
  notes: number;
  hits: number;
  early: number;
  late: number;
  misses: number;
  uncertain: number;
  /** Hits + early + late, over notes that were judged (uncertain notes stay out of the denominator). */
  percent: number | null;
  maxStreak: number;
  streak: number;
  results: NoteResult[];
};

/** Perfect window: within this of the written time is a clean hit. */
export const HIT_WINDOW = 0.07;
/** Outside the perfect window but inside this is early or late, still a hit for the percentage. */
export const LATE_WINDOW = 0.16;
/** Notes whose attacks fall within this of each other are one chord. */
export const CHORD_WINDOW = 0.035;
/** YIN clarity below this is treated as uncertain, never as a wrong note. */
export const CLARITY_SURE = 0.9;
/** Cents either side of the written pitch that still count as the same note. */
export const PITCH_CENTS = 50;

export const LANE_COLOURS = ["#ff4d4d", "#ffd84d", "#4da6ff", "#ff9a3c", "#5dff7a", "#d07aff"];

/** Song time after removing the measured (or reported) device delay. */
export function compensateLatency(heardAt: number, latencySeconds: number) {
  return heardAt - Math.max(0, latencySeconds);
}

/** Place every note on a string and group simultaneous attacks into chords. */
export function buildHighway(
  notes: BoardNote[],
  openStrings: number[],
  maxFret: number,
  chordWindow = CHORD_WINDOW,
): HighwayNote[] {
  const placed: HighwayNote[] = [];
  for (const n of notes) {
    const pos = place(n, openStrings, maxFret);
    if (!pos) continue;
    placed.push({
      id: placed.length,
      time: n.time,
      duration: Math.max(0.08, n.duration),
      midi: n.midi,
      string: pos.string,
      fret: pos.fret,
      group: 0,
    });
  }
  placed.sort((a, b) => a.time - b.time || a.string - b.string);
  let group = 0;
  for (let i = 0; i < placed.length; i++) {
    if (i === 0 || placed[i].time - placed[i - 1].time > chordWindow) group++;
    placed[i].group = group;
    placed[i].id = i;
  }
  return placed;
}

export function midiFromHz(hz: number, referenceCents = 0) {
  const a4 = 440 * 2 ** (referenceCents / 1200);
  return 69 + 12 * Math.log2(hz / a4);
}

export function centsOff(hz: number, midi: number, referenceCents = 0) {
  const a4 = 440 * 2 ** (referenceCents / 1200);
  return 1200 * Math.log2(hz / (a4 * 2 ** ((midi - 69) / 12)));
}

/**
 * How a live pitch reading relates to the notes that should be sounding now.
 * Low clarity is uncertain, never wrong.
 */
export function liveFeedback(
  heard: { hz: number; clarity: number } | null,
  expectedMidi: number[],
  referenceCents = 0,
): { status: "idle" | "right" | "wrong" | "uncertain"; midi: number | null; cents: number | null } {
  if (!heard) return { status: expectedMidi.length ? "uncertain" : "idle", midi: null, cents: null };
  const midi = Math.round(midiFromHz(heard.hz, referenceCents));
  const cents = centsOff(heard.hz, midi, referenceCents);
  if (heard.clarity < CLARITY_SURE) return { status: "uncertain", midi, cents };
  if (!expectedMidi.length) return { status: "idle", midi, cents };
  const match = expectedMidi.some((m) => Math.abs(centsOff(heard.hz, m, referenceCents)) <= PITCH_CENTS);
  return { status: match ? "right" : "wrong", midi, cents };
}

function pitchMatches(heardMidi: number | null, clarity: number, target: number) {
  if (clarity < CLARITY_SURE || heardMidi == null) return "uncertain" as const;
  return Math.abs(heardMidi - target) < 0.5 ? ("match" as const) : ("wrong" as const);
}

function timingKind(offset: number): HitKind {
  if (Math.abs(offset) <= HIT_WINDOW) return "hit";
  if (offset < 0 && offset >= -LATE_WINDOW) return "early";
  if (offset > 0 && offset <= LATE_WINDOW) return "late";
  return "miss";
}

/**
 * Match live onsets to highway notes. Each onset can claim at most one note (or a whole chord
 * group when the heard pitch is one of the chord tones). Unmatched notes past the late window
 * are misses. A low-clarity onset near a note marks that note uncertain rather than missed.
 */
export function scoreOnsets(
  notes: HighwayNote[],
  onsets: PlayedOnset[],
  until: number,
): ScoreSummary {
  const claimed = new Set<number>();
  const results = new Map<number, NoteResult>();
  const unused = onsets.slice().sort((a, b) => a.time - b.time);

  const groups = new Map<number, HighwayNote[]>();
  for (const n of notes) groups.set(n.group, [...(groups.get(n.group) ?? []), n]);

  for (const onset of unused) {
    let best: { note: HighwayNote; offset: number; dist: number } | null = null;
    for (const n of notes) {
      if (claimed.has(n.id)) continue;
      const offset = onset.time - n.time;
      if (Math.abs(offset) > LATE_WINDOW) continue;
      const dist = Math.abs(offset);
      if (!best || dist < best.dist) best = { note: n, offset, dist };
    }
    if (!best) continue;

    const chord = groups.get(best.note.group) ?? [best.note];
    const targets = chord.map((n) => n.midi);
    const heard = onset.midi == null ? null : Math.round(onset.midi);
    const sure = onset.clarity >= CLARITY_SURE && heard != null;
    const pitchOk = sure && targets.some((m) => Math.abs(heard! - m) < 0.5);

    if (!sure) {
      for (const n of chord) {
        if (claimed.has(n.id)) continue;
        claimed.add(n.id);
        results.set(n.id, { id: n.id, kind: "uncertain", offset: best.offset });
      }
      continue;
    }
    if (!pitchOk) continue; // confident wrong pitch: leave the written notes for a later onset or a miss

    const kind = timingKind(best.offset);
    if (kind === "miss") continue;
    for (const n of chord) {
      if (claimed.has(n.id)) continue;
      claimed.add(n.id);
      results.set(n.id, { id: n.id, kind, offset: onset.time - n.time });
    }
  }

  for (const n of notes) {
    if (results.has(n.id)) continue;
    if (until >= n.time + LATE_WINDOW) results.set(n.id, { id: n.id, kind: "miss", offset: null });
  }

  const ordered = notes.map((n) => results.get(n.id)).filter((r): r is NoteResult => !!r);
  return summarise(ordered, notes.length);
}

export function summarise(results: NoteResult[], total = results.length): ScoreSummary {
  let hits = 0,
    early = 0,
    late = 0,
    misses = 0,
    uncertain = 0,
    streak = 0,
    maxStreak = 0;
  for (const r of results) {
    if (r.kind === "hit") {
      hits++;
      streak++;
    } else if (r.kind === "early") {
      early++;
      streak++;
    } else if (r.kind === "late") {
      late++;
      streak++;
    } else if (r.kind === "miss") {
      misses++;
      streak = 0;
    } else {
      uncertain++;
    }
    maxStreak = Math.max(maxStreak, streak);
  }
  const judged = hits + early + late + misses;
  return {
    notes: total,
    hits,
    early,
    late,
    misses,
    uncertain,
    percent: judged ? Math.round(((hits + early + late) / judged) * 100) : null,
    maxStreak,
    streak,
    results,
  };
}

/** Notes whose hit line is "now", used for live right/wrong feedback. */
export function soundingAt(notes: HighwayNote[], time: number, hold = 0.12) {
  return notes.filter((n) => time >= n.time - 0.04 && time <= n.time + Math.max(hold, n.duration * 0.5));
}

/** Highway x position: 0 at the hit line, 1 at the right edge, for a note `ahead` seconds away. */
export function highwayX(noteTime: number, now: number, lookAhead: number) {
  return (noteTime - now) / lookAhead;
}

/** Attack detector: a jump in short-window RMS. Returns onset times in the same clock as `now`. */
export function detectOnset(
  rms: number,
  previous: number,
  now: number,
  lastOnset: number,
  floor = 0.012,
  ratio = 2.4,
  debounce = 0.045,
) {
  if (now - lastOnset < debounce) return false;
  return rms >= floor && rms > previous * ratio && rms - previous > floor * 0.6;
}

export function rmsOf(samples: Float32Array) {
  let e = 0;
  for (const n of samples) e += n * n;
  return Math.sqrt(e / Math.max(1, samples.length));
}
