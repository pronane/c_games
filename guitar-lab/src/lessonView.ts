// Build a viewable/playable score for a graded version or a single lesson.
import { arrange, excerptLesson, findLessons, pieceInput, type ChordHint, type Grade, type Lesson } from "./arrangement";
import { exportGuitarPro, loadGuitarPro, type GpTrack } from "./guitarPro";
import { scoreToPiece, type TabPiece } from "./tabScore";
import type { model } from "@coderline/alphatab";

export type LessonView = {
  bytes: Uint8Array;
  score: model.Score;
  piece: TabPiece;
  lessons: Lesson[];
  grade: Grade;
  lessonId: string;
};

function shiftTempo(piece: TabPiece, from: number) {
  return (piece.tempoChanges ?? [{ time: 0, bpm: piece.bpm }])
    .filter((c) => c.time >= from - 1e-6)
    .map((c) => ({ time: Math.max(0, c.time - from), bpm: c.bpm }));
}

export function buildLessonView(
  piece: TabPiece,
  grade: Grade,
  lessonId: string,
  extra?: { chords?: ChordHint[]; tracks?: GpTrack[]; title?: string },
): LessonView {
  const arranged = arrange(pieceInput(piece, { chords: extra?.chords }), grade);
  const lesson = lessonId === "all" ? null : arranged.lessons.find((l) => l.id === lessonId) ?? null;
  const excerpt = lesson
    ? excerptLesson(
        {
          notes: arranged.notes,
          bars: arranged.bars,
          beats: arranged.beats,
          duration: arranged.duration,
        },
        lesson,
      )
    : arranged;
  const sections = lesson
    ? [{ name: lesson.name, start: 0 }]
    : arranged.lessons.map((l) => ({ name: l.name, start: l.start }));
  const tracks: GpTrack[] =
    extra?.tracks?.map((t) => ({
      ...t,
      notes: lesson
        ? t.notes
            .filter((n) => n.time >= lesson.start - 1e-6 && n.time < lesson.end)
            .map((n) => ({ ...n, time: n.time - lesson.start }))
        : t.notes,
    })) ?? [
      {
        name: piece.tracks.find((t) => t.index === piece.track)?.name ?? "Guitar",
        notes: excerpt.notes,
        tuning: piece.tuning.length ? piece.tuning : [64, 59, 55, 50, 45, 40],
        capo: piece.capo,
        program: piece.program,
      },
    ];
  if (extra?.tracks && tracks[0]) tracks[0] = { ...tracks[0], notes: excerpt.notes };
  const bytes = exportGuitarPro({
    title: extra?.title ?? piece.title,
    artist: piece.artist,
    bpm: piece.bpm,
    tracks,
    bars: excerpt.bars,
    duration: excerpt.duration,
    sections,
    tempoChanges: shiftTempo(piece, lesson?.start ?? 0),
  });
  const score = loadGuitarPro(bytes);
  const view = scoreToPiece(score, 0);
  return { bytes, score, piece: view, lessons: arranged.lessons, grade, lessonId: lesson?.id ?? "all" };
}

export function lessonsFor(piece: TabPiece, chords?: ChordHint[]) {
  return findLessons(pieceInput(piece, { chords }));
}

export function transcriptionPiece(opts: {
  title: string;
  notes: { time: number; duration: number; midi: number; string?: number | null; fret?: number | null }[];
  bars: number[];
  beats: number[];
  bpm: number;
  duration: number;
  tuning: number[];
  capo: number;
  sections?: { name: string; start: number; end: number }[];
}): TabPiece {
  const bars = (opts.bars.length ? opts.bars : [0]).map((time, i) => ({ number: i + 1, time }));
  const barOf = (t: number) => Math.max(1, bars.filter((b) => b.time <= t + 1e-6).length);
  return {
    title: opts.title,
    artist: "",
    track: 0,
    tracks: [{ index: 0, name: "Guitar", strings: opts.tuning.length, percussion: false }],
    notes: opts.notes
      .filter((n) => n.string && n.fret != null)
      .map((n) => ({
        time: n.time,
        duration: n.duration,
        midi: n.midi,
        string: n.string ?? null,
        fret: n.fret ?? null,
        bar: barOf(n.time),
      })),
    bars,
    beats: opts.beats,
    bpm: opts.bpm,
    tuning: opts.tuning,
    capo: opts.capo,
    duration: opts.duration,
    warnings: [],
    sections: opts.sections,
  };
}
