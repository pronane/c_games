// Smart practice loops: count-in, N clean passes, step up, drop back after a miss.
// Judged by the existing take-comparison (or play-along) score. Pure functions plus
// per-song browser storage. Does not change transcription or playback defaults.

export type SmartLoop = {
  on: boolean;
  start: number;
  step: number;
  /** Clean passes needed at the current speed before the tempo rises. */
  needed: number;
  pass: number;
  top: number;
  countIn: boolean;
};

export const DEFAULT_SMART_LOOP: SmartLoop = {
  on: false,
  start: 0.6,
  step: 0.05,
  needed: 2,
  pass: 85,
  top: 1,
  countIn: true,
};

export type LoopProgress = {
  from: number;
  to: number;
  speed: number;
  /** Consecutive clean passes at `speed`. */
  clean: number;
  bestSpeed: number;
  attempts: number;
  updated: number;
};

export type LoopJudgement = {
  progress: LoopProgress;
  speed: number;
  status: string;
  done: boolean;
  raised: boolean;
  dropped: boolean;
};

const clampSpeed = (v: number) => Math.round(Math.min(1, Math.max(0.25, v)) * 100) / 100;

export function emptyProgress(from: number, to: number, speed: number, now = Date.now()): LoopProgress {
  return { from, to, speed, clean: 0, bestSpeed: speed, attempts: 0, updated: now };
}

export function loopKey(from: number, to: number) {
  return `${from}-${to}`;
}

/** Click a bar to start a range; click another to set the other end. Shift keeps the first bar. */
export function selectBars(
  current: { from: number; to: number },
  bar: number,
  extend: boolean,
): { from: number; to: number } {
  const n = Math.max(1, Math.round(bar));
  if (!extend) return { from: n, to: n };
  return { from: Math.min(current.from, n), to: Math.max(current.to, n) };
}

/**
 * After one judged pass of the loop:
 * - a clean pass counts toward `needed`, then the tempo rises by `step`
 * - a miss drops the tempo by `step` (not below `start`) and clears the clean streak
 * - a missing score holds the current speed
 */
export function judgePass(
  settings: SmartLoop,
  progress: LoopProgress,
  score: number | null,
  now = Date.now(),
): LoopJudgement {
  const attempts = progress.attempts + 1;
  if (score == null) {
    const next = { ...progress, attempts, updated: now };
    return {
      progress: next,
      speed: progress.speed,
      status: `No score for that pass. Stay at ${Math.round(progress.speed * 100)}%.`,
      done: false,
      raised: false,
      dropped: false,
    };
  }
  const cleanEnough = score >= settings.pass;
  if (cleanEnough) {
    const clean = progress.clean + 1;
    if (clean >= settings.needed) {
      const speed = clampSpeed(Math.min(settings.top, progress.speed + settings.step));
      const done = score >= settings.pass && progress.speed >= settings.top - 1e-6;
      const next: LoopProgress = {
        ...progress,
        speed: done ? progress.speed : speed,
        clean: 0,
        bestSpeed: Math.max(progress.bestSpeed, done ? progress.speed : speed),
        attempts,
        updated: now,
      };
      if (done) {
        return {
          progress: next,
          speed: progress.speed,
          status: `Done: ${score}% at full speed after ${settings.needed} clean passes.`,
          done: true,
          raised: false,
          dropped: false,
        };
      }
      return {
        progress: next,
        speed,
        status: `${score}% — ${settings.needed} clean passes. Next at ${Math.round(speed * 100)}%.`,
        done: false,
        raised: speed > progress.speed,
        dropped: false,
      };
    }
    const next = { ...progress, clean, attempts, updated: now };
    return {
      progress: next,
      speed: progress.speed,
      status: `${score}% — clean pass ${clean} of ${settings.needed} at ${Math.round(progress.speed * 100)}%.`,
      done: false,
      raised: false,
      dropped: false,
    };
  }
  const speed = clampSpeed(Math.max(settings.start, progress.speed - settings.step));
  const next: LoopProgress = {
    ...progress,
    speed,
    clean: 0,
    attempts,
    updated: now,
  };
  return {
    progress: next,
    speed,
    status:
      speed < progress.speed
        ? `${score}% — below ${settings.pass}%. Drop back to ${Math.round(speed * 100)}%.`
        : `${score}% — aim for ${settings.pass}%. Stay at ${Math.round(speed * 100)}%.`,
    done: false,
    raised: false,
    dropped: speed < progress.speed,
  };
}

/** Seconds of count-in at the practice tempo (four beats). */
export function countInSeconds(bpm: number, speed: number, beats = 4) {
  return (beats * 60) / Math.max(1, bpm || 100) / Math.max(0.25, speed);
}

/** Play four count-in clicks. Returns the AudioContext time when the song should start. */
export function scheduleCountIn(
  ctx: AudioContext,
  bpm: number,
  speed: number,
  when: number,
  beats = 4,
) {
  const beat = 60 / Math.max(1, bpm || 100) / Math.max(0.25, speed);
  for (let i = 0; i < beats; i++) {
    const osc = ctx.createOscillator(),
      g = ctx.createGain();
    osc.frequency.value = i === 0 ? 1500 : 1000;
    g.gain.setValueAtTime(0.0001, when + i * beat);
    g.gain.exponentialRampToValueAtTime(0.4, when + i * beat + 0.005);
    g.gain.exponentialRampToValueAtTime(0.0001, when + i * beat + 0.08);
    osc.connect(g).connect(ctx.destination);
    osc.start(when + i * beat);
    osc.stop(when + i * beat + 0.1);
  }
  return when + beats * beat;
}

const KEY = "guitar-lab.smart-loop";
type Store = Record<string, Record<string, LoopProgress>>;

function read(): Store {
  try {
    return JSON.parse(localStorage.getItem(KEY) || "{}") as Store;
  } catch {
    return {};
  }
}

export function loadLoopProgress(song: string, from: number, to: number): LoopProgress | null {
  return read()[song]?.[loopKey(from, to)] ?? null;
}

export function loadSongLoops(song: string): LoopProgress[] {
  return Object.values(read()[song] ?? {}).sort((a, b) => b.updated - a.updated);
}

export function saveLoopProgress(song: string, progress: LoopProgress) {
  try {
    const all = read();
    all[song] = { ...(all[song] ?? {}), [loopKey(progress.from, progress.to)]: progress };
    localStorage.setItem(KEY, JSON.stringify(all));
  } catch {}
}

export function clearSongLoops(song: string) {
  try {
    const all = read();
    delete all[song];
    localStorage.setItem(KEY, JSON.stringify(all));
  } catch {}
}
