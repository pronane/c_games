// A practice coach that learns from the player's own takes. Rule-based: it reads the
// existing comparison report, keeps a lightweight local history, and writes a short
// next-session plan. No audio is stored and no external service is called.

import type { CompareReport, DiffNote } from "./compare";
import type { Grade } from "./arrangement";
import { loadSongLoops, type LoopProgress } from "./smartLoop";

export type MistakeKind =
  | "rush"
  | "drag"
  | "string_change"
  | "late_bend"
  | "wrong_octave"
  | "muted_run"
  | "section_drift"
  | "wrong_pitch"
  | "missing"
  | "extra";

export type MistakeEvent = {
  at: number;
  song: string;
  bar: number;
  beat: number;
  kind: MistakeKind;
  speed: number;
  detail: string;
};

export type TakeMemory = {
  at: number;
  song: string;
  from: number;
  to: number;
  speed: number;
  score: number | null;
  grade: Grade;
  events: MistakeEvent[];
};

export type Pattern = {
  kind: MistakeKind;
  bars: number[];
  count: number;
  takes: number;
  text: string;
};

export type PlanStep = {
  bars: [number, number];
  speed: number;
  grade?: Grade;
  drill: string;
};

export type PracticePlan = {
  song: string;
  title: string;
  summary: string;
  steps: PlanStep[];
  patterns: Pattern[];
};

const USER_KEY = "guitar-lab.coach.user";
const SONG_KEY = "guitar-lab.coach.songs";
const TAKE_LIMIT = 40;
const EVENT_LIMIT = 400;

function octaveOff(note: DiffNote) {
  if (note.take_midi == null || note.target_midi == null) return false;
  const d = Math.abs(note.take_midi - note.target_midi);
  return d === 12 || d === 24;
}

function heldNote(note: DiffNote) {
  return (note.target_duration ?? 0) >= 0.45;
}

/** Turn one comparison report into labelled mistake events. Uncertain notes are ignored. */
export function eventsFromReport(
  report: CompareReport,
  ctx: { song: string; speed: number; at?: number; sectionBars?: number[] },
): MistakeEvent[] {
  const at = ctx.at ?? Date.now();
  const notes = report.notes.filter((n) => n.kind !== "uncertain" && n.kind !== "correct");
  const byBar = new Map<number, DiffNote[]>();
  for (const n of report.notes) {
    const list = byBar.get(n.bar) ?? [];
    list.push(n);
    byBar.set(n.bar, list);
  }
  const events: MistakeEvent[] = [];
  const push = (kind: MistakeKind, n: DiffNote, detail: string) => {
    events.push({
      at,
      song: ctx.song,
      bar: n.bar,
      beat: n.beat,
      kind,
      speed: ctx.speed,
      detail,
    });
  };

  for (const n of notes) {
    if (n.kind === "early") push("rush", n, n.message || `bar ${n.bar}: early`);
    else if (n.kind === "late") {
      push("drag", n, n.message || `bar ${n.bar}: late`);
      if (heldNote(n)) push("late_bend", n, `bar ${n.bar} beat ${n.beat}: late on a held note`);
    } else if (n.kind === "wrong_string") push("string_change", n, n.message || `bar ${n.bar}: wrong string`);
    else if (n.kind === "wrong_pitch" && octaveOff(n)) push("wrong_octave", n, n.message || `bar ${n.bar}: wrong octave`);
    else if (n.kind === "wrong_pitch") push("wrong_pitch", n, n.message || `bar ${n.bar}: wrong note`);
    else if (n.kind === "missing") {
      const density = (byBar.get(n.bar) ?? []).filter((x) => x.kind !== "extra").length;
      if (density >= 6 || n.heard_faintly) push("muted_run", n, n.message || `bar ${n.bar}: missed or muted in a run`);
      else push("missing", n, n.message || `bar ${n.bar}: missed note`);
    } else if (n.kind === "extra") push("extra", n, n.message || `bar ${n.bar}: extra note`);

    const section = ctx.sectionBars?.includes(n.bar) || n.beat === 1;
    if (section && (n.kind === "early" || n.kind === "late"))
      push("section_drift", n, `bar ${n.bar}: timing slipped at a section or bar start`);
  }
  return events;
}

function readSongs(): Record<string, TakeMemory[]> {
  try {
    return JSON.parse(localStorage.getItem(SONG_KEY) || "{}") as Record<string, TakeMemory[]>;
  } catch {
    return {};
  }
}

function readUser(): TakeMemory[] {
  try {
    return JSON.parse(localStorage.getItem(USER_KEY) || "[]") as TakeMemory[];
  } catch {
    return [];
  }
}

export function loadSongTakes(song: string): TakeMemory[] {
  return readSongs()[song] ?? [];
}

export function loadUserTakes(): TakeMemory[] {
  return readUser();
}

export function rememberSongTake(take: TakeMemory) {
  try {
    const songs = readSongs();
    songs[take.song] = [...(songs[take.song] ?? []), take].slice(-TAKE_LIMIT);
    localStorage.setItem(SONG_KEY, JSON.stringify(songs));
    const user = [...readUser(), take].slice(-EVENT_LIMIT);
    localStorage.setItem(USER_KEY, JSON.stringify(user));
  } catch {}
}

export function clearSongTakes(song: string) {
  try {
    const songs = readSongs();
    delete songs[song];
    localStorage.setItem(SONG_KEY, JSON.stringify(songs));
    localStorage.setItem(USER_KEY, JSON.stringify(readUser().filter((t) => t.song !== song)));
  } catch {}
}

const LABEL: Record<MistakeKind, string> = {
  rush: "rushing",
  drag: "dragging",
  string_change: "missed string changes",
  late_bend: "late bends or held notes",
  wrong_octave: "wrong-octave notes",
  muted_run: "muted or missed notes in fast runs",
  section_drift: "timing drift at section changes",
  wrong_pitch: "wrong notes",
  missing: "missed notes",
  extra: "extra notes",
};

/** Recurring patterns: the same kind in the same bar on two or more takes, or three hits on one take. */
export function findPatterns(takes: TakeMemory[]): Pattern[] {
  const groups = new Map<string, { kind: MistakeKind; bar: number; count: number; takes: Set<number> }>();
  takes.forEach((take, i) => {
    for (const e of take.events) {
      const key = `${e.kind}|${e.bar}`;
      const g = groups.get(key) ?? { kind: e.kind, bar: e.bar, count: 0, takes: new Set<number>() };
      g.count++;
      g.takes.add(i);
      groups.set(key, g);
    }
  });
  const byKind = new Map<MistakeKind, { bars: Set<number>; count: number; takes: Set<number> }>();
  for (const g of groups.values()) {
    if (g.takes.size < 2 && g.count < 3) continue;
    const row = byKind.get(g.kind) ?? { bars: new Set<number>(), count: 0, takes: new Set<number>() };
    row.bars.add(g.bar);
    row.count += g.count;
    g.takes.forEach((t) => row.takes.add(t));
    byKind.set(g.kind, row);
  }
  return [...byKind.entries()]
    .map(([kind, row]) => {
      const bars = [...row.bars].sort((a, b) => a - b);
      const where = bars.length === 1 ? `bar ${bars[0]}` : `bars ${bars[0]}–${bars[bars.length - 1]}`;
      return {
        kind,
        bars,
        count: row.count,
        takes: row.takes.size,
        text: `${LABEL[kind]} in ${where} (${row.count} times across ${row.takes.size} take${row.takes.size === 1 ? "" : "s"})`,
      };
    })
    .sort((a, b) => b.count - a.count);
}

function suggestSpeed(last: TakeMemory | undefined, loops: LoopProgress[], bars: [number, number]) {
  const loop = loops.find((l) => l.from === bars[0] && l.to === bars[1]);
  if (loop) return loop.speed;
  const score = last?.score;
  if (score == null) return 0.7;
  if (score < 70) return 0.6;
  if (score < 85) return 0.75;
  return Math.min(1, Math.round(((last?.speed ?? 0.8) + 0.05) * 100) / 100);
}

function drillFor(kind: MistakeKind, bars: number[]) {
  const span = bars.length === 1 ? `bar ${bars[0]}` : `bars ${bars[0]}–${bars[bars.length - 1]}`;
  if (kind === "rush") return `Play ${span} with the click and wait for each beat before you pick.`;
  if (kind === "drag") return `Play ${span} with the click and land every note on the beat, not after it.`;
  if (kind === "string_change") return `Isolate the string change in ${span}: two notes, slow, same fingers, no rush.`;
  if (kind === "late_bend") return `Hold the target pitch in ${span} and start the bend on the beat, not after it.`;
  if (kind === "wrong_octave") return `Check the octave in ${span}: same note name, correct string and fret.`;
  if (kind === "muted_run") return `Slow ${span} until every note in the run rings; then add speed.`;
  if (kind === "section_drift") return `Count in and land the first note of ${span} exactly on beat one.`;
  if (kind === "wrong_pitch") return `Loop ${span} slowly and say the fret numbers before you play.`;
  if (kind === "missing") return `Play ${span} and make sure every written note sounds.`;
  return `Loop ${span} and leave out any extra notes.`;
}

function spanOf(bars: number[]): [number, number] {
  const from = Math.min(...bars);
  const to = Math.max(...bars);
  return [from, Math.max(from, to)];
}

/** Short plain-English plan for the next session. */
export function buildPlan(
  song: string,
  title: string,
  takes: TakeMemory[],
  opts: { grade?: Grade; loops?: LoopProgress[] } = {},
): PracticePlan {
  const patterns = findPatterns(takes);
  const last = takes[takes.length - 1];
  const loops = opts.loops ?? [];
  const grade = opts.grade ?? last?.grade ?? "full";
  const steps: PlanStep[] = [];

  if (!takes.length) {
    return {
      song,
      title,
      summary: "Record a take on this song and the coach will pick the bars to loop next.",
      steps: [],
      patterns: [],
    };
  }

  if (!patterns.length) {
    const score = last.score;
    const bars: [number, number] = [last.from, last.to];
    const speed = score != null && score >= 85 ? Math.min(1, last.speed + 0.05) : last.speed;
    steps.push({
      bars,
      speed,
      drill:
        score != null && score >= 85
          ? `Bars ${bars[0]}–${bars[1]} held together. Loop them at ${Math.round(speed * 100)}% and keep the same fingering.`
          : `Loop bars ${bars[0]}–${bars[1]} at ${Math.round(speed * 100)}% until the last take's slips are gone.`,
    });
  } else {
    for (const p of patterns.slice(0, 3)) {
      const bars = spanOf(p.bars);
      const speed = suggestSpeed(last, loops, bars);
      const drop =
        grade === "full" && (last.score ?? 100) < 70
          ? "intermediate"
          : grade === "intermediate" && (last.score ?? 100) < 60
            ? "beginner"
            : undefined;
      steps.push({
        bars,
        speed,
        grade: drop,
        drill: drillFor(p.kind, p.bars) + (drop ? ` Drop to the ${drop} version for this section.` : ""),
      });
    }
  }

  const first = steps[0];
  const summary = first
    ? `Next: loop bars ${first.bars[0]}–${first.bars[1]} at ${Math.round(first.speed * 100)}%. ${first.drill}`
    : "Keep the last clean loop going, then try the next section.";
  return { song, title, summary, steps, patterns };
}

export function todaysPractice(): PracticePlan | null {
  const user = readUser();
  if (!user.length) return null;
  const last = user[user.length - 1];
  const takes = loadSongTakes(last.song);
  return buildPlan(last.song, last.song, takes, { grade: last.grade, loops: loadSongLoops(last.song) });
}

export function planForSong(song: string, title: string, grade: Grade = "full"): PracticePlan {
  return buildPlan(song, title, loadSongTakes(song), { grade, loops: loadSongLoops(song) });
}
