// Guitar Pro 7+ (.gp) export. Builds an alphaTab score from timed tab notes and writes
// the GPIF zip Guitar Pro 7/8, TuxGuitar and Songsterr read. alphaTab is already a
// dependency (MPL-2.0). No extra Guitar Pro library is added.
import * as alphaTab from "@coderline/alphatab";
import type { TabNote } from "./tabScore";

export type GpTrack = {
  name: string;
  notes: TabNote[];
  tuning: number[];
  capo?: number;
  program?: number;
};

export type GpExport = {
  title: string;
  artist?: string;
  bpm: number;
  tracks: GpTrack[];
  bars: { number: number; time: number }[];
  duration: number;
  sections?: { name: string; start: number }[];
  tempoChanges?: { time: number; bpm: number }[];
  beatsPerBar?: number;
};

const DURATIONS: { beats: number; tex: number }[] = [
  { beats: 4, tex: 1 },
  { beats: 3, tex: 2 }, // dotted half written as half; leftover filled by the next rest/note split
  { beats: 2, tex: 2 },
  { beats: 1.5, tex: 4 },
  { beats: 1, tex: 4 },
  { beats: 0.75, tex: 8 },
  { beats: 0.5, tex: 8 },
  { beats: 0.375, tex: 16 },
  { beats: 0.25, tex: 16 },
  { beats: 0.125, tex: 32 },
];

function midiName(midi: number) {
  const names = ["c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b"];
  return `${names[((midi % 12) + 12) % 12]}${Math.floor(midi / 12) - 1}`;
}

function escapeTex(s: string) {
  return s.replace(/\\/g, "\\\\").replace(/"/g, '\\"');
}

function barIndex(bars: { time: number }[], t: number) {
  let i = 0;
  while (i + 1 < bars.length && bars[i + 1].time <= t + 1e-6) i++;
  return i;
}

function barEnd(bars: { time: number }[], duration: number, i: number) {
  return i + 1 < bars.length ? bars[i + 1].time : duration;
}

function nearestDuration(beats: number) {
  let best = DURATIONS[DURATIONS.length - 1];
  for (const d of DURATIONS) if (Math.abs(d.beats - beats) < Math.abs(best.beats - beats)) best = d;
  return best.tex;
}

function groupsInBar(notes: TabNote[], from: number, to: number) {
  const slice = notes
    .filter((n) => n.time >= from - 1e-6 && n.time < to - 1e-6 && n.string && n.fret != null)
    .sort((a, b) => a.time - b.time || (a.string ?? 0) - (b.string ?? 0));
  const groups: TabNote[][] = [];
  for (const n of slice) {
    const last = groups[groups.length - 1];
    if (last && Math.abs(n.time - last[0].time) < 0.03) last.push(n);
    else groups.push([n]);
  }
  return groups;
}

function beatTex(group: TabNote[], durationTex: number) {
  const body =
    group.length === 1
      ? `${group[0].fret}.${group[0].string}`
      : `(${group.map((n) => `${n.fret}.${n.string}`).join(" ")})`;
  const fx: string[] = [];
  if (group.some((n) => n.palmMute)) fx.push("pm");
  if (group.some((n) => n.letRing)) fx.push("lr");
  return `${body}.${durationTex}${fx.length ? `{${fx.join(" ")}}` : ""}`;
}

function trackBars(track: GpTrack, bars: { number: number; time: number }[], duration: number, bpm: number, sections: { name: string; start: number }[], tempoChanges: { time: number; bpm: number }[]) {
  const lines: string[] = [];
  const beatSec = 60 / (bpm || 120);
  for (let i = 0; i < Math.max(1, bars.length); i++) {
    const from = bars[i]?.time ?? 0,
      to = barEnd(bars, duration, i);
    const section = sections.find((s) => Math.abs(s.start - from) < 0.05 || (s.start >= from - 1e-6 && s.start < to && (i === 0 || s.start >= from)));
    if (section && Math.abs(section.start - from) < 0.08) lines.push(`\\section "${escapeTex(section.name)}"`);
    const tempo = tempoChanges.find((c) => Math.abs(c.time - from) < 0.08);
    if (tempo && (i > 0 || Math.abs(tempo.bpm - bpm) > 0.1)) lines.push(`\\tempo ${Math.round(tempo.bpm)}`);
    const groups = groupsInBar(track.notes, from, to);
    if (!groups.length) {
      lines.push("r.1 |");
      continue;
    }
    const parts: string[] = [];
    let cursor = from;
    for (let g = 0; g < groups.length; g++) {
      const t = Math.max(cursor, groups[g][0].time);
      const gap = t - cursor;
      if (gap > beatSec * 0.12) parts.push(`r.${nearestDuration(gap / beatSec)}`);
      const nextT = g + 1 < groups.length ? groups[g + 1][0].time : to;
      const held = Math.max(groups[g][0].duration, Math.min(nextT, to) - t);
      parts.push(beatTex(groups[g], nearestDuration(held / beatSec)));
      cursor = t + held;
    }
    if (to - cursor > beatSec * 0.12) parts.push(`r.${nearestDuration((to - cursor) / beatSec)}`);
    lines.push(`${parts.join(" ")} |`);
  }
  return lines.join("\n");
}

export function toAlphaTex(spec: GpExport) {
  const bars = spec.bars.length ? spec.bars : [{ number: 1, time: 0 }];
  const sections = spec.sections ?? [];
  const tempos = spec.tempoChanges?.length ? spec.tempoChanges : [{ time: 0, bpm: spec.bpm }];
  const tracks = spec.tracks.length ? spec.tracks : [{ name: "Guitar", notes: [], tuning: [64, 59, 55, 50, 45, 40] }];
  const chunks = [`\\title "${escapeTex(spec.title || "Untitled")}"`];
  if (spec.artist) chunks.push(`\\artist "${escapeTex(spec.artist)}"`);
  chunks.push(`\\tempo ${Math.round(spec.bpm || 120)}`);
  tracks.forEach((track, i) => {
    chunks.push(`\\track "${escapeTex(track.name || `Track ${i + 1}`)}"`);
    if (track.tuning.length) chunks.push(`\\tuning ${track.tuning.map(midiName).join(" ")}`);
    if (track.capo) chunks.push(`\\capo ${track.capo}`);
    chunks.push(".");
    chunks.push(trackBars(track, bars, spec.duration, spec.bpm, sections, tempos));
  });
  return chunks.join("\n");
}

function stampSections(score: alphaTab.model.Score, spec: GpExport) {
  const bars = spec.bars.length ? spec.bars : [{ number: 1, time: 0 }];
  for (const section of spec.sections ?? []) {
    const i = barIndex(bars, section.start);
    const master = score.masterBars[i];
    if (!master) continue;
    const marker = new alphaTab.model.Section();
    marker.marker = section.name.slice(0, 8);
    marker.text = section.name;
    master.section = marker;
  }
  for (const change of spec.tempoChanges ?? []) {
    const i = barIndex(bars, change.time);
    const master = score.masterBars[i];
    if (!master) continue;
    const auto = alphaTab.model.Automation.buildTempoAutomation(false, 0, change.bpm, spec.bpm);
    master.tempoAutomations = [auto];
  }
}

export function exportGuitarPro(spec: GpExport): Uint8Array {
  const settings = new alphaTab.Settings();
  const tex = toAlphaTex(spec);
  const score = alphaTab.importer.ScoreLoader.loadAlphaTex(tex, settings);
  stampSections(score, spec);
  score.title = spec.title || score.title;
  if (spec.artist) score.artist = spec.artist;
  spec.tracks.forEach((t, i) => {
    if (score.tracks[i] && t.program) score.tracks[i].playbackInfo.program = t.program;
  });
  const data = new alphaTab.exporter.Gp7Exporter().export(score, settings);
  return data instanceof Uint8Array ? data : new Uint8Array(data);
}

export function loadGuitarPro(bytes: Uint8Array) {
  return alphaTab.importer.ScoreLoader.loadScoreFromBytes(bytes, new alphaTab.Settings());
}

/** Read Content/score.gpif from a GP7+ zip without adding a zip library. */
export async function readGpif(bytes: Uint8Array): Promise<string> {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  let offset = 0;
  while (offset + 30 <= bytes.length) {
    const sig = view.getUint32(offset, true);
    if (sig !== 0x04034b50) break;
    const method = view.getUint16(offset + 8, true);
    const comp = view.getUint32(offset + 18, true);
    const nameLen = view.getUint16(offset + 26, true);
    const extraLen = view.getUint16(offset + 28, true);
    const name = new TextDecoder().decode(bytes.subarray(offset + 30, offset + 30 + nameLen));
    const start = offset + 30 + nameLen + extraLen;
    const payload = bytes.subarray(start, start + comp);
    offset = start + comp;
    if (name !== "Content/score.gpif" && name !== "score.gpif") continue;
    if (method === 0) return new TextDecoder().decode(payload);
    if (method === 8) {
      const ds = new DecompressionStream("deflate-raw");
      const stream = new Blob([payload.slice()]).stream().pipeThrough(ds);
      return await new Response(stream).text();
    }
    throw Error(`Unsupported zip method ${method} for ${name}`);
  }
  throw Error("GP7 file has no Content/score.gpif");
}

export function gpDownloadName(title: string) {
  return `${(title || "tab").replace(/[\\/:*?"<>|]+/g, "-")}.gp`;
}
