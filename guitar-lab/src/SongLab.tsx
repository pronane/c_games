import { lazy, Suspense, useEffect, useMemo, useRef, useState } from "react";
import {
  Upload,
  Link2,
  Play,
  Pause,
  Mic,
  Square,
  Download,
  Headphones,
  Music2,
  Repeat,
  SlidersHorizontal,
  Gauge,
  Timer,
  Search,
} from "lucide-react";
import {
  compareSongTake,
  compareSongTone,
  createSong,
  deleteSong,
  getSong,
  requestScore,
  locateTake,
  trackUrl,
  tuningName,
  type LocateResult,
  type Score,
  type Song,
  type SongPart,
  type ToneCompareResult,
} from "./songApi";
import {
  estimateOffset,
  loopRange,
  mixInto,
  buildTargets,
  targetSchedule,
  applySchedule,
  timeStretch,
  type Target,
} from "./songAudio";
import { encodeWav, api, type Health } from "./engineApi";
import { backingDownloadName, backingWav, loadBackingTrack, stretchBacking } from "./backingTrack";
import { synthesize } from "./tabScore";
import { soundFromEstimate, useGuitarSound } from "./guitarTone";
import GuitarSoundPicker from "./GuitarSoundPicker";
import TranscriberSelect, { useTranscriber } from "./TranscriberSelect";
import TabParts from "./TabParts";
import TranscriptionCheck from "./TranscriptionCheck";
import RefinementReport from "./RefinementReport";
import { addClicks, clickTimes, loadLatency, type LatencyResult } from "./practice";
import { Recorder } from "./recorder";
import LatencyCheck from "./LatencyCheck";
import type { TabSource } from "./TabLab";
import type { BarMark } from "./feedback";
import TakeReport from "./TakeReport";
import YourSound from "./YourSound";
import ToneMatch from "./ToneMatch";
import FollowAlong from "./FollowAlong";
import PlayAlong, { type PlayAlongAudio } from "./PlayAlong";
import type { BoardNote } from "./Fretboard";
import Progress, { TrainerControls } from "./Progress";
import { addEntry, clearProgress, DEFAULT_TRAINER, loadProgress, nextSpeed, saveProgress, songKey, trainerDone, type ProgressEntry, type Trainer } from "./progressModel";
import BarStrip from "./BarStrip";
import SmartLoopControls from "./SmartLoopControls";
import {
  DEFAULT_SMART_LOOP,
  emptyProgress,
  judgePass,
  loadLoopProgress,
  saveLoopProgress,
  scheduleCountIn,
  selectBars,
  type SmartLoop,
} from "./smartLoop";
import { eventsFromReport, planForSong, rememberSongTake, type PracticePlan } from "./coach";
import { reamp, usePlayerSound } from "./liveTone";
import { rememberTake, shownReport, type Comparison } from "./compare";
import { captureError } from "./audioInputs";
import { MEDIA_ACCEPT, needsBrowserDecode, toWav } from "./audioFiles";
import { names } from "./analysis";
import {
  resolveInstrument,
  type InstrumentSettings,
} from "./instruments";
import { practiceSections, type Grade, type Lesson } from "./arrangement";
import { buildLessonView, lessonsFor, transcriptionPiece } from "./lessonView";
import { exportGuitarPro, gpDownloadName } from "./guitarPro";
import LessonControls from "./LessonControls";
import { useHostAdapter } from "./useHostAdapter";
import { markLesson } from "./companionBus";
import { decodePhoneTake } from "./phoneTake";
import type { CompanionCommand, IncomingTake } from "./companion";
// alphaTab is large; load it only when someone opens the tab view.
const Notation = lazy(() => import("./Notation"));

type Clip = { name: string; buffer: AudioBuffer };
type Props = {
  onPracticeProject?: (seed: import("./practiceProject").PracticeSeed) => void;
  settings: InstrumentSettings;
  onSettings: (next: InstrumentSettings) => void;
  onCompare: (reference: Clip, take: Clip, start: number, length: number, bars?: BarMark[]) => void;
  processing?: "cpu" | "gpu";
  /** Open the generated tab in the tab lesson, e.g. after correcting it in a tab editor. */
  onPracticeTab?: (source: TabSource) => void;
};
type Track = { id: string; label: string; verdict: string; isPart: boolean };
/** A recorded take; `speed` is the playback speed it was played along to. */
type Take = { buffer: AudioBuffer; start: number; end: number; speed: number; target: string; detail: string; recorded?: boolean };
type TakeCheck = { id: string; label: string; part: string; role: string; comparison: Comparison; start?: number; speed?: number };
/** What the speakers play: the mixer as set, only the chosen part, or the band without it. */
type Listen = "mixer" | "only" | "without";

const GUIDE_LEVEL = 0.25;
const SPEEDS = [1, 0.95, 0.9, 0.85, 0.8, 0.75, 0.7, 0.65, 0.6, 0.55, 0.5];

export default function SongLab({ settings, onSettings, onCompare, processing = "cpu", onPracticeTab, onPracticeProject }: Props) {
  const profile = resolveInstrument(settings);
  const [mode, setMode] = useState<"file" | "url">("file"),
    [file, setFile] = useState<File | null>(null),
    [url, setUrl] = useState(""),
    [consent, setConsent] = useState(false),
    [song, setSong] = useState<Song | null>(null),
    [error, setError] = useState(""),
    [busy, setBusy] = useState(false),
    [buffers, setBuffers] = useState<Record<string, AudioBuffer>>({}),
    [loading, setLoading] = useState(false),
    [solo, setSolo] = useState<string | null>(null),
    [muted, setMuted] = useState<string[]>([]),
    [listen, setListen] = useState<Listen>("mixer"),
    [targetId, setTargetId] = useState(""),
    [speed, setSpeed] = useState(1),
    [preparing, setPreparing] = useState(false),
    [playing, setPlaying] = useState(false),
    [position, setPosition] = useState(0),
    [loopOn, setLoopOn] = useState(false),
    [fromBar, setFromBar] = useState(1),
    [toBar, setToBar] = useState(4),
    [guide, setGuide] = useState(false),
    [scorePart, setScorePart] = useState("all"),
    [scoreRole, setScoreRole] = useState("any"),
    [score, setScore] = useState<Score | null>(null),
    [grade, setGrade] = useState<Grade>("full"),
    [lessonId, setLessonId] = useState("all"),
    [lessons, setLessons] = useState<Lesson[]>([]),
    [viewBytes, setViewBytes] = useState<Uint8Array | null>(null),
    [gpUrl, setGpUrl] = useState(""),
    [scoreBusy, setScoreBusy] = useState(false),
    [recording, setRecording] = useState(false),
    [take, setTake] = useState<Take | null>(null),
    [checks, setChecks] = useState<TakeCheck[]>([]),
    [checkAt, setCheckAt] = useState(0),
    [checking, setChecking] = useState(false),
    [mixUrl, setMixUrl] = useState(""),
    [clickOn, setClickOn] = useState(false),
    [latency, setLatency] = useState<LatencyResult | null>(() => loadLatency()),
    [locating, setLocating] = useState(false),
    [located, setLocated] = useState<(LocateResult & { buffer: AudioBuffer }) | null>(null),
    [transcriber] = useTranscriber(),
    [songTone, setSongTone] = useState<"auto" | "clean" | "crunch" | "distorted">("auto"),
    [refine, setRefine] = useState(false),
    [refineAvailable, setRefineAvailable] = useState(false),
    [scorePlaying, setScorePlaying] = useState<"" | "part" | "written" | "both">(""),
    [sound, setSound] = useGuitarSound(),
    [mySound, setMySound] = usePlayerSound(),
    [tryingSound, setTryingSound] = useState(false),
    [tabParts, setTabParts] = useState<{ name: string; sections: { start: number; end: number }[]; notes: BoardNote[] }[]>([]),
    [markAgainst, setMarkAgainst] = useState(""),
    [trainer, setTrainerState] = useState<Trainer>(DEFAULT_TRAINER),
    [trainerStatus, setTrainerStatus] = useState(""),
    [history, setHistory] = useState<ProgressEntry[]>([]),
    [playAlong, setPlayAlong] = useState(false),
    [playNotes, setPlayNotes] = useState<BoardNote[]>([]),
    [smart, setSmartState] = useState<SmartLoop>(DEFAULT_SMART_LOOP),
    [smartStatus, setSmartStatus] = useState(""),
    [plan, setPlan] = useState<PracticePlan | null>(null);
  const [toneCompare, setToneCompare] = useState<ToneCompareResult | null>(null),
    [toneBusy, setToneBusy] = useState(false);
  const ctx = useRef<AudioContext | null>(null),
    current = useRef<AudioBufferSourceNode | null>(null),
    clock = useRef({ context: 0, song: 0, speed: 1, loop: null as null | { start: number; end: number } }),
    raf = useRef(0),
    songId = useRef<string | null>(null),
    rec = useRef<Recorder | null>(null);

  const result = song?.status === "complete" ? song.result : null;
  const parts: SongPart[] = result?.parts ?? [];
  const bars = result?.tempo.bars ?? [];
  const duration = result?.duration ?? 0;
  const targets: Target[] = useMemo(
    () => (result ? buildTargets(result.parts, profile.name) : []),
    [result, profile.name],
  );
  const target = targets.find((t) => t.id === targetId) ?? targets[0];
  const tracks: Track[] = useMemo(() => {
    if (!result) return [];
    const list: Track[] = [];
    for (const row of result.instruments) {
      if (row.verdict === "absent") continue;
      if (row.stem === result.selected_stem && result.parts.length > 1)
        result.parts.forEach((p) =>
          list.push({ id: p.id, label: p.label, verdict: p.role === "silent" ? "trace" : row.verdict, isPart: true }),
        );
      else
        list.push({
          id: row.stem,
          label: row.label,
          verdict: row.verdict,
          isPart: row.stem === result.selected_stem,
        });
    }
    return list;
  }, [result]);
  const range = loopOn
    ? loopRange(bars, fromBar, toBar, duration)
    : { start: 0, end: duration };

  const context = () =>
    ctx.current ??
    (ctx.current = new AudioContext({ latencyHint: "interactive" }));

  // ---------------------------------------------------------------- lifecycle
  useEffect(
    () => () => {
      stop();
      rec.current?.release();
      if (songId.current) deleteSong(songId.current).catch(() => {});
      ctx.current?.close().catch(() => {});
    },
    [],
  );
  useEffect(() => {
    api<Health>("/api/health")
      .then((health) => setRefineAvailable(!!health.refinement?.available))
      .catch(() => setRefineAvailable(false));
  }, []);
  useEffect(() => () => {
    if (mixUrl) URL.revokeObjectURL(mixUrl);
  }, [mixUrl]);
  // The tab view follows the part the player takes over.
  useEffect(() => {
    if (!target) return;
    setScorePart(target.parts.length === 1 ? target.parts[0] : "all");
    setScoreRole(target.role);
  }, [target?.id]);

  async function breakDown() {
    setError("");
    setBusy(true);
    stop();
    try {
      if (songId.current) await deleteSong(songId.current).catch(() => {});
      songId.current = null;
      setSong(null);
      setBuffers({});
      setScore(null);
      setTake(null);
      setToneCompare(null);
      setChecks([]);
      setCheckAt(0);
      // WebM, MP4, M4A and similar: decode the sound here so the engine doesn't need ffmpeg.
      let upload = file;
      if (mode === "file" && file && needsBrowserDecode(file.name)) {
        setSong({ id: "", name: file.name, instrument: settings.instrument, status: "queued", stage: "Reading the sound from your file", error: null, result: null, expires_at: 0 });
        upload = await toWav(file, context()).catch(() => file);
      }
      const created = await createSong(
        mode === "file" ? { file: upload! } : { url: url.trim() },
        settings.instrument,
        processing,
        profile.openStrings.length ? songTone : "auto",
        refine && profile.id === "guitar" && refineAvailable,
        transcriber,
      );
      songId.current = created.id;
      setSong(created);
      let latest = created;
      while (!["complete", "failed"].includes(latest.status)) {
        await new Promise((r) => setTimeout(r, 1500));
        if (songId.current !== created.id) return;
        latest = await getSong(created.id);
        setSong(latest);
      }
      if (latest.status === "failed")
        throw Error(latest.error ?? "The breakdown stopped.");
      const r = latest.result!;
      setTargetId(buildTargets(r.parts, profile.name)[0]?.id ?? "");
      setSound(soundFromEstimate(r.tone, sound));
      setSolo(null);
      setMuted([]);
      setListen("mixer");
      setFromBar(1);
      setToBar(Math.min(4, r.tempo.bars.length));
      await loadTracks(latest);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setBusy(false);
    }
  }

  async function loadTracks(s: Song) {
    setLoading(true);
    try {
      const r = s.result!;
      const ids = new Set<string>();
      r.instruments.forEach((row) => row.verdict !== "absent" && ids.add(row.stem));
      r.parts.forEach((p) => ids.add(p.id));
      const decoded: Record<string, AudioBuffer> = {};
      await Promise.all(
        [...ids].map(async (id) => {
          const response = await fetch(trackUrl(s.id, id));
          if (!response.ok) throw Error(`Could not load the ${id} track.`);
          decoded[id] = await context().decodeAudioData(await response.arrayBuffer());
        }),
      );
      // The dedicated song-minus-guitar track. Older sessions may not have it.
      const backing = await fetch(trackUrl(s.id, "backing"));
      if (backing.ok) decoded.backing = await context().decodeAudioData(await backing.arrayBuffer());
      setBuffers(decoded);
    } finally {
      setLoading(false);
    }
  }

  async function downloadBacking() {
    if (!song) return;
    setError("");
    try {
      const buffer = await loadBackingTrack(song.id, context());
      const channels = Array.from({ length: buffer.numberOfChannels }, (_, i) => buffer.getChannelData(i).slice());
      const blob = backingWav(channels, buffer.sampleRate, speed);
      const href = URL.createObjectURL(blob);
      const link = document.createElement("a");
      link.href = href;
      link.download = backingDownloadName(song.name, speed);
      link.click();
      URL.revokeObjectURL(href);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    }
  }

  // ---------------------------------------------------------------- rendering
  function mixerGain(id: string) {
    if (solo) return solo === id ? 1 : 0;
    return muted.includes(id) ? 0 : 1;
  }

  /**
   * Render [from, to) of the song to stereo channel data, as heard in `how`, then slow it
   * down without changing pitch. The guitar parts follow the chosen target; other
   * instruments play in full (or are silent when only the target is wanted).
   */
  function render(
    how: Listen,
    from: number,
    to: number,
    rate: number,
    opts: { guide?: boolean; speed?: number; click?: boolean } = {},
  ) {
    const atSpeed = opts.speed ?? speed;
    const frames = Math.max(1, Math.ceil((to - from) * rate)),
      out: [Float32Array, Float32Array] = [new Float32Array(frames), new Float32Array(frames)];
    const shift = (pts: { time: number; gain: number }[]) => pts.map((p) => ({ time: p.time - from, gain: p.gain }));
    for (const t of tracks) {
      const buffer = buffers[t.id];
      if (!buffer) continue;
      const startFrame = Math.round(from * buffer.sampleRate);
      const chans = Array.from({ length: buffer.numberOfChannels }, (_, c) =>
        buffer.getChannelData(c).subarray(startFrame, startFrame + frames),
      );
      const part = parts.find((p) => p.id === t.id);
      if (how === "mixer") {
        const g = mixerGain(t.id);
        if (g) mixInto(out, chans, g);
        continue;
      }
      if (!part || !target) {
        // Drums, bass, vocals...: the band keeps them; "only my part" drops them.
        if (how === "without") mixInto(out, chans, 1);
        continue;
      }
      const sched = targetSchedule(target, part, parts, how);
      if (!sched) mixInto(out, chans, 1);
      else if (!(sched.length === 1 && sched[0].gain === 0)) mixInto(out, applySchedule(chans, buffer.sampleRate, shift(sched)), 1);
      if (how === "without" && opts.guide) {
        const only = targetSchedule(target, part, parts, "only");
        if (!only) mixInto(out, chans, GUIDE_LEVEL);
        else if (!(only.length === 1 && only[0].gain === 0))
          mixInto(out, applySchedule(chans, buffer.sampleRate, shift(only)), GUIDE_LEVEL);
      }
    }
    const result = atSpeed === 1 ? out : (timeStretch(out, rate, atSpeed) as [Float32Array, Float32Array]);
    // Clicks go in after stretching so they stay short and crisp at any speed.
    if (opts.click) addClicks(result, rate, clickTimes(result_beats(), from, to), from, atSpeed);
    return result;
  }

  function result_beats() {
    return result?.tempo.beats ?? [];
  }

  function toBuffer(channels: Float32Array[], rate: number) {
    const c = context(),
      b = c.createBuffer(channels.length, Math.max(1, channels[0].length), rate);
    channels.forEach((ch, i) => b.getChannelData(i).set(ch));
    return b;
  }

  function stop() {
    try {
      current.current?.stop();
    } catch {}
    current.current = null;
    cancelAnimationFrame(raf.current);
    setPlaying(false);
    setScorePlaying("");
  }

  /** Start one rendered buffer at `when`; the clock maps context time back to song time. */
  function start(buffer: AudioBuffer, when: number, songFrom: number, playSpeed: number, loop: null | { start: number; end: number }) {
    const c = context(),
      source = c.createBufferSource();
    source.buffer = buffer;
    source.loop = !!loop;
    source.connect(c.destination);
    source.start(when);
    source.onended = () => {
      if (current.current === source) stop();
    };
    current.current = source;
    clock.current = { context: when, song: songFrom, speed: playSpeed, loop };
  }

  function tick() {
    const c = ctx.current;
    if (!c) return;
    const { context: t0, song: s0, speed: sp, loop } = clock.current;
    let t = s0 + Math.max(0, c.currentTime - t0) * sp;
    if (loop && t > loop.end) t = loop.start + ((t - loop.start) % (loop.end - loop.start));
    setPosition(Math.max(0, Math.min(duration, t)));
    raf.current = requestAnimationFrame(tick);
  }

  async function play(how: Listen = listen) {
    stop();
    const c = context();
    await c.resume();
    const from = loopOn ? range.start : position >= duration - 0.2 ? 0 : position;
    const to = loopOn ? range.end : duration;
    setPreparing(speed !== 1);
    await new Promise((r) => setTimeout(r, 0));
    try {
      const audio = toBuffer(render(how, from, to, c.sampleRate, { click: clickOn }), c.sampleRate);
      let when = c.currentTime + 0.05;
      if (loopOn && smart.on && smart.countIn) when = scheduleCountIn(c, result?.tempo.bpm || 100, speed, when);
      start(audio, when, from, speed, loopOn ? range : null);
      setPlaying(true);
      tick();
    } finally {
      setPreparing(false);
    }
  }

  function choose(next: Listen) {
    setListen(next);
    if (next !== "mixer") {
      setSolo(null);
      setMuted([]);
    }
  }
  // Re-render when what is heard changes mid-playback.
  useEffect(() => {
    if (playing && !recording) play();
  }, [solo, muted, listen, targetId, speed, clickOn]);

  // ---------------------------------------------------------------- play along + record
  const recorder = () => rec.current ?? (rec.current = new Recorder(context()));

  // ---------------------------------------------------------------- an earlier recording
  /** Upload a recording made elsewhere; find where in the song it belongs, then use it as a take. */
  async function findTake(file: File) {
    if (!song || !target) return;
    setError("");
    setLocated(null);
    setLocating(true);
    stop();
    try {
      const c = context(),
        decoded = await c.decodeAudioData(await file.arrayBuffer()),
        mono = new Float32Array(decoded.length);
      for (let ch = 0; ch < decoded.numberOfChannels; ch++) {
        const d = decoded.getChannelData(ch);
        for (let i = 0; i < d.length; i++) mono[i] += d[i] / decoded.numberOfChannels;
      }
      const buffer = c.createBuffer(1, mono.length, c.sampleRate);
      buffer.getChannelData(0).set(mono);
      const found = await locateTake(song.id, encodeWav([mono], c.sampleRate), target.parts, target.role);
      setLocated({ ...found, buffer });
      if (found.candidates[0]) useLocated(buffer, found.candidates[0].start);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setLocating(false);
    }
  }

  function useLocated(buffer: AudioBuffer, start: number) {
    if (!target) return;
    const end = Math.min(duration, start + buffer.duration);
    setTake({
      buffer,
      start,
      end,
      speed: 1,
      target: target.id,
      detail: `Placed at ${Math.floor(start / 60)}:${String(Math.floor(start % 60)).padStart(2, "0")} (bar ${barAt(start)}) by matching its notes to the original.`,
      recorded: false,
    });
    setMixUrl("");
  }

  async function recordAlong() {
    if (!target) return;
    setError("");
    setTake(null);
    setMixUrl("");
    stop();
    try {
      const c = context();
      await c.resume();
      await recorder().ensure();
      setTryingSound(false);
      recorder().monitor(mySound.monitor ? mySound : null, mySound.level);
      setPreparing(speed !== 1);
      await new Promise((r) => setTimeout(r, 0));
      const band = toBuffer(render("without", range.start, range.end, c.sampleRate, { guide, click: clickOn }), c.sampleRate);
      const reference = render("only", range.start, range.end, c.sampleRate);
      setPreparing(false);
      const beat = 60 / (result!.tempo.bpm || 100) / speed,
        countIn = 4 * beat,
        length = band.duration,
        now = c.currentTime + 0.15,
        songStart = now + countIn;
      // Count-in clicks at the practice tempo, accented on beat one.
      for (let i = 0; i < 4; i++) {
        const osc = c.createOscillator(),
          g = c.createGain();
        osc.frequency.value = i === 0 ? 1500 : 1000;
        g.gain.setValueAtTime(0.0001, now + i * beat);
        g.gain.exponentialRampToValueAtTime(0.4, now + i * beat + 0.005);
        g.gain.exponentialRampToValueAtTime(0.0001, now + i * beat + 0.08);
        osc.connect(g).connect(c.destination);
        osc.start(now + i * beat);
        osc.stop(now + i * beat + 0.1);
      }
      start(band, songStart, range.start, speed, null);
      setPlaying(true);
      tick();
      const recordFrom = c.currentTime;
      const totalFrames = Math.ceil((songStart - recordFrom + length + 0.6) * c.sampleRate);
      setRecording(true);
      const raw = await recorder().capture(totalFrames, length + countIn + 10);
      recorder().monitor(null);
      setRecording(false);
      stop();
      // Trim to the song start, then remove the delay: the measured one if this device has
      // been calibrated, otherwise what the browser reports (often an underestimate).
      const reported = recorder().delay(latency);
      const lead = Math.round((songStart - recordFrom + reported) * c.sampleRate);
      const aligned = raw.subarray(Math.min(raw.length, Math.max(0, lead)));
      // Refine against the music being replaced: attack-envelope cross-correlation.
      const refMono = new Float32Array(Math.min(aligned.length, reference[0].length));
      for (let i = 0; i < refMono.length; i++) refMono[i] = (reference[0][i] + reference[1][i]) / 2;
      const est = estimateOffset(refMono, aligned.subarray(0, refMono.length), c.sampleRate, 0.3);
      const shiftFrames = est ? Math.round(est.seconds * c.sampleRate) : 0;
      const final = aligned.subarray(Math.max(0, shiftFrames), Math.max(0, shiftFrames) + Math.round(length * c.sampleRate));
      const buffer = c.createBuffer(1, Math.max(1, final.length), c.sampleRate);
      buffer.getChannelData(0).set(final);
      setTake({
        buffer,
        start: range.start,
        end: range.end,
        speed,
        target: target.id,
        detail:
          (est
            ? `Lined up automatically: ${Math.round(reported * 1000)} ms ${latency?.ok ? "measured" : "reported"} device delay + ${Math.round(est.seconds * 1000)} ms from matching your attacks to the original.`
            : `Lined up using the ${Math.round(reported * 1000)} ms delay ${latency?.ok ? "measured on this device" : "your device reports"}. Your take did not match the original closely enough to fine-tune.`) +
          (speed !== 1 ? ` Recorded at ${Math.round(speed * 100)}% speed.` : ""),
        recorded: true,
      });
      setToneCompare(null);
    } catch (e) {
      rec.current?.monitor(null);
      setRecording(false);
      setPreparing(false);
      stop();
      setError(captureError(e));
    }
  }

  /** The band without the replaced music, with the player's take dropped in its place. */
  const markChosen = useRef(false);
  const progressKey = song && duration ? songKey(song.name, duration) : "";
  useEffect(() => {
    setHistory(progressKey ? loadProgress(progressKey) : []);
    setPlan(progressKey && song ? planForSong(progressKey, song.name, grade) : null);
  }, [progressKey]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const tag = (e.target as HTMLElement | null)?.tagName;
      if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") return;
      if (!song || recording) return;
      if (e.key === "l" || e.key === "L") setLoopOn((v) => !v);
      if (e.key === "[") {
        setFromBar(barAt(position));
        setLoopOn(true);
      }
      if (e.key === "]") {
        setToBar(Math.max(fromBar, barAt(position)));
        setLoopOn(true);
      }
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [song, recording, position, fromBar]);

  function setTrainer(next: Trainer) {
    if (next.on && !trainer.on) {
      // Start slow, looping the chosen bars.
      setSpeed(next.start);
      setLoopOn(true);
      setTrainerStatus(`Starting at ${Math.round(next.start * 100)}%. Record bars ${fromBar}–${toBar}.`);
    }
    if (!next.on) setTrainerStatus("");
    setTrainerState(next);
  }

  function setSmart(next: SmartLoop) {
    if (next.on && !smart.on) {
      setSpeed(next.start);
      setLoopOn(true);
      setSmartStatus(`Smart loop from ${Math.round(next.start * 100)}%. Record bars ${fromBar}–${toBar}.`);
    }
    if (!next.on) setSmartStatus("");
    setSmartState(next);
  }

  function pickBars(bar: number, extend: boolean) {
    const next = selectBars({ from: fromBar, to: toBar }, bar, extend);
    setFromBar(next.from);
    setToBar(next.to);
    setLoopOn(true);
  }

  function applyPlan(from: number, to: number, at: number, nextGrade?: PracticePlan["steps"][0]["grade"]) {
    practiseBars(from, to);
    setSpeed(at);
    if (nextGrade) setGrade(nextGrade);
  }

  // With the trainer or smart loop on, every take is reviewed straight away.
  useEffect(() => {
    if (take && (trainer.on || smart.on) && song?.instrument === "guitar") checkTake();
  }, [take]);

  /** Tab parts that play somewhere in the take's stretch of the song: the ones it can be marked against. */
  const tabNames = take
    ? tabParts.filter((p) => p.sections.some((sec) => sec.start < take.end && sec.end > take.start)).map((p) => p.name)
    : [];
  useEffect(() => {
    setMarkAgainst((prev) => (tabNames.includes(prev) ? prev : tabNames[0] ?? ""));
  }, [tabNames.join("|")]);

  /** Your take through your amp and pedals (the take itself is kept dry). */
  async function wetTake(t: Take) {
    return reamp(t.buffer, mySound);
  }

  async function compareTone() {
    if (!song || !take) return;
    setToneBusy(true);
    setError("");
    try {
      // Recorded takes are stored dry; compare the sound you hear through Your sound.
      const heard = take.recorded ? await wetTake(take) : take.buffer;
      const wav = encodeWav([heard.getChannelData(0)], heard.sampleRate);
      setToneCompare(await compareSongTone(song.id, wav));
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setToneBusy(false);
    }
  }

  async function bandWithTake(t: Take) {
    // Render at the speed the take was played at, so both line up.
    const band = render("without", t.start, t.end, context().sampleRate, { speed: t.speed });
    mixInto(band, [(await wetTake(t)).getChannelData(0)], 1);
    let peak = 0;
    for (const ch of band) for (const v of ch) peak = Math.max(peak, Math.abs(v));
    if (peak > 0.99) for (const ch of band) for (let i = 0; i < ch.length; i++) ch[i] *= 0.99 / peak;
    return band;
  }

  async function hearTake() {
    if (!take) return;
    stop();
    const c = context();
    await c.resume();
    start(toBuffer(await bandWithTake(take), c.sampleRate), c.currentTime + 0.05, take.start, take.speed, null);
    setPlaying(true);
    tick();
  }

  async function exportMix() {
    if (!take) return;
    const sr = context().sampleRate;
    setMixUrl(URL.createObjectURL(encodeWav(await bandWithTake(take), sr)));
  }

  /** Just your take, through your sound. */
  async function hearMine() {
    if (!take) return;
    stop();
    const c = context();
    await c.resume();
    const wet = await wetTake(take);
    start(toBuffer([wet.getChannelData(0), wet.getChannelData(0)], c.sampleRate), c.currentTime + 0.05, take.start, take.speed, null);
    setPlaying(true);
    tick();
  }

  /** The original recording over the same stretch, at the speed you played. */
  async function hearOriginal() {
    if (!take) return;
    stop();
    const c = context();
    await c.resume();
    start(toBuffer(render("mixer", take.start, take.end, c.sampleRate, { speed: take.speed }), c.sampleRate), c.currentTime + 0.05, take.start, take.speed, null);
    setPlaying(true);
    tick();
  }

  /** Loop the bars that went wrong, slower, ready to record them again. */
  function practiseBars(first: number, last = first) {
    stop();
    setFromBar(Math.max(1, first));
    setToBar(Math.max(first, last));
    setLoopOn(true);
    if (trainer.on) {
      setSpeed(trainer.start);
      setTrainerStatus(`Bars ${Math.max(1, first)}–${Math.max(first, last)} from ${Math.round(trainer.start * 100)}%.`);
    } else if (speed > 0.75) setSpeed(0.75);
    document.getElementById("loop-on")?.scrollIntoView({ behavior: "smooth", block: "center" });
  }

  /** Listen to yourself through your sound without recording, to set it up. */
  async function trySound() {
    try {
      if (tryingSound) {
        rec.current?.monitor(null);
        setTryingSound(false);
        return;
      }
      const c = context();
      await c.resume();
      await recorder().ensure();
      recorder().monitor(mySound, mySound.level);
      setTryingSound(true);
    } catch (e) {
      setError(captureError(e));
    }
  }

  async function checkTake() {
    if (!take || !song || song.instrument !== "guitar") return;
    const learned = targets.find((t) => t.id === take.target) ?? target;
    if (!learned) return;
    setChecking(true);
    setError("");
    // The chosen tab part, else the first one that plays here (a take reviewed the moment it is
    // recorded can arrive before the choice catches up). "" = the app's own transcription.
    const usedTab = markAgainst === "" && tabNames.length && markChosen.current ? "" : tabNames.includes(markAgainst) ? markAgainst : (tabNames[0] ?? "");
    try {
      const wav = encodeWav([take.buffer.getChannelData(0)], take.buffer.sampleRate);
      const comparison = await compareSongTake(song.id, wav, {
        transcriber,
        parts: learned.parts,
        role: learned.role,
        tuning: settings.tuning,
        capo: settings.capo,
        start: take.start,
        end: take.end,
        speed: take.speed,
        tabPart: usedTab || undefined,
      });
      const entry: TakeCheck = {
        id: comparison.take_id,
        label: comparison.history.at(-1)?.label ?? "Take",
        part: learned.parts.length === 1 ? learned.parts[0] : "all",
        role: learned.role,
        comparison,
        start: take.start,
        speed: take.speed,
      };
      setChecks((prev) => rememberTake(prev, entry));
      setCheckAt(Math.min(checks.length, 4));
      const score = comparison.history.at(-1)?.overall ?? null;
      if (progressKey) {
        const next = addEntry(history, {
          at: Date.now(),
          from: barAt(take.start + 1e-3),
          to: Math.max(barAt(take.start + 1e-3), barAt(take.end - 0.05)),
          speed: take.speed,
          score,
          against: usedTab ? `tab: ${usedTab}` : "transcription",
        });
        setHistory(next);
        saveProgress(progressKey, next);
      }
      if (trainer.on) {
        const at = Math.round(take.speed * 100);
        if (trainerDone(trainer, take.speed, score)) {
          setTrainerStatus(`Done: ${score}% at full speed. Turn the trainer off, or pick the next bars.`);
        } else {
          const next = nextSpeed(trainer, take.speed, score);
          setSpeed(next);
          setTrainerStatus(
            score == null
              ? `No score for that take (${at}%). Try again at ${Math.round(next * 100)}%.`
              : next > take.speed
                ? `${score}% at ${at}%: passed. Next take at ${Math.round(next * 100)}%.`
                : `${score}% at ${at}%: aim for ${trainer.pass}%. Try again at ${at}%.`,
          );
        }
      }
      const report = shownReport(comparison);
      const from = barAt(take.start + 1e-3);
      const to = Math.max(from, barAt(take.end - 0.05));
      if (progressKey && report) {
        rememberSongTake({
          at: Date.now(),
          song: progressKey,
          from,
          to,
          speed: take.speed,
          score,
          grade,
          events: eventsFromReport(report, {
            song: progressKey,
            speed: take.speed,
            sectionBars: lessons.map((l) => l.startBar),
          }),
        });
        setPlan(planForSong(progressKey, song.name, grade));
        window.dispatchEvent(new Event("guitar-lab-coach"));
      }
      if (smart.on && progressKey) {
        const prev = loadLoopProgress(progressKey, from, to) ?? emptyProgress(from, to, take.speed);
        const judged = judgePass(smart, { ...prev, from, to, speed: take.speed }, score);
        saveLoopProgress(progressKey, judged.progress);
        setSpeed(judged.speed);
        setSmartStatus(judged.status);
      }
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setChecking(false);
    }
  }

  function compareTake() {
    if (!take || !song) return;
    const c = context(),
      replaced = targets.find((t) => t.id === take.target) ?? target;
    const reference = render("only", take.start, take.end, c.sampleRate, { speed: take.speed });
    onCompare(
      { name: `${song.name} · ${replaced?.label ?? "isolated part"}`, buffer: toBuffer(reference, c.sampleRate) },
      { name: "Play-along take", buffer: take.buffer },
      0,
      Math.min(60, take.buffer.duration),
      // Bar numbers in the take's own time (it may have been played slower).
      bars
        .map((b, i) => ({ number: i + 1, time: (b - take.start) / take.speed }))
        .filter((b) => b.time > -0.05 && b.time < take.buffer.duration - 0.1)
        .map((b) => ({ ...b, time: Math.max(0, b.time) })),
    );
  }

  // ---------------------------------------------------------------- tab + notation
  async function showScore() {
    if (!song) return;
    setScoreBusy(true);
    setError("");
    try {
      const next = await requestScore(song.id, {
          part: scorePart,
          role: scoreRole,
          tuning: settings.tuning,
          capo: settings.capo,
        });
      setScore(next);
      setGrade("full");
      setLessonId("all");
      setViewBytes(null);
      const piece = transcriptionPiece({
        title: song.name,
        notes: next.notes,
        bars: result?.tempo.bars ?? [],
        beats: result?.tempo.beats ?? [],
        bpm: next.tempo.bpm,
        duration,
        tuning: profile.openStrings.map((m) => m - settings.capo),
        capo: settings.capo,
      });
      setLessons(lessonsFor(piece, next.chords));
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setScoreBusy(false);
    }
  }
  const xmlUrl = useMemo(
    () =>
      score
        ? URL.createObjectURL(new Blob([score.musicxml], { type: "application/vnd.recordare.musicxml+xml" }))
        : "",
    [score],
  );
  useEffect(() => () => {
    if (xmlUrl) URL.revokeObjectURL(xmlUrl);
  }, [xmlUrl]);
  useEffect(() => () => {
    if (gpUrl) URL.revokeObjectURL(gpUrl);
  }, [gpUrl]);

  function songPiece(src: Score) {
    return transcriptionPiece({
      title: song?.name ?? src.label,
      notes: src.notes,
      bars: result?.tempo.bars ?? [],
      beats: result?.tempo.beats ?? [],
      bpm: src.tempo.bpm,
      duration,
      tuning: profile.openStrings.map((m) => m - settings.capo),
      capo: settings.capo,
    });
  }

  function showSongVersion(nextGrade: Grade, nextLesson: string) {
    if (!score) return;
    setGrade(nextGrade);
    setLessonId(nextLesson);
    const piece = songPiece(score);
    const found = lessonsFor(piece, score.chords);
    setLessons(found);
    if (nextGrade === "full" && nextLesson === "all") {
      setViewBytes(null);
      return;
    }
    const view = buildLessonView(piece, nextGrade, nextLesson, { chords: score.chords, title: `${song?.name ?? score.label} · ${nextGrade}` });
    setViewBytes(view.bytes);
  }

  const viewNotes = useMemo(() => {
    if (!score) return [];
    if (!viewBytes) return score.notes;
    try {
      return buildLessonView(songPiece(score), grade, lessonId, { chords: score.chords }).piece.notes;
    } catch {
      return score.notes;
    }
  }, [score, viewBytes, grade, lessonId, result, duration, settings.capo, settings.tuning]);

  async function downloadGuitarPro() {
    if (!score || !song) return;
    try {
      const tracks = [];
      const parts = result?.parts?.length ? result.parts : [{ id: score.part, label: score.label }];
      for (const part of parts) {
        const scored =
          part.id === score.part
            ? score
            : await requestScore(song.id, { part: part.id, role: "any", tuning: settings.tuning, capo: settings.capo });
        const piece = transcriptionPiece({
          title: song.name,
          notes: scored.notes,
          bars: result?.tempo.bars ?? [],
          beats: result?.tempo.beats ?? [],
          bpm: scored.tempo.bpm,
          duration,
          tuning: profile.openStrings.map((m) => m - settings.capo),
          capo: settings.capo,
        });
        const arranged = grade === "full" ? piece : buildLessonView(piece, grade, "all", { chords: scored.chords }).piece;
        tracks.push({
          name: part.label,
          notes: arranged.notes,
          tuning: piece.tuning,
          capo: piece.capo,
        });
      }
      const base = songPiece(score);
      const view = lessonId === "all" ? base : buildLessonView(base, grade, lessonId, { chords: score.chords }).piece;
      const bytes = exportGuitarPro({
        title: song.name.replace(/\.[^.]+$/, ""),
        bpm: score.tempo.bpm,
        duration: view.duration,
        bars: view.bars,
        sections: lessons.map((l) => ({ name: l.name, start: lessonId === "all" ? l.start : 0 })),
        tracks: tracks.length ? tracks : [{ name: score.label, notes: view.notes, tuning: base.tuning, capo: base.capo }],
      });
      if (gpUrl) URL.revokeObjectURL(gpUrl);
      setGpUrl(URL.createObjectURL(new Blob([new Uint8Array(bytes)], { type: "application/octet-stream" })));
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    }
  }

  /**
   * Hear the written-out part: the separated audio the app transcribed, the notes as written
   * (on the app's guitar, through the chosen amp), or both (separated left, written right).
   */
  async function playScore(which: "part" | "written" | "both") {
    if (!score || !result) return;
    if (scorePlaying === which) return stop();
    stop();
    const c = context();
    await c.resume();
    const excerpt = !!(viewBytes && lessonId !== "all");
    const lesson = lessons.find((l) => l.id === lessonId);
    const playDuration = excerpt ? Math.max(0.1, (lesson?.end ?? duration) - (lesson?.start ?? 0)) : duration;
    const rate = c.sampleRate,
      from = excerpt ? 0 : position >= duration - 0.2 ? 0 : position,
      audioFrom = excerpt ? (lesson?.start ?? 0) : from,
      frames = Math.max(1, Math.ceil((playDuration - from) * rate));
    const ids = score.part === "all" ? (parts.length ? parts.map((p) => p.id) : [result.selected_stem]) : [score.part];
    const separated: [Float32Array, Float32Array] = [new Float32Array(frames), new Float32Array(frames)];
    for (const id of ids) {
      const b = buffers[id] ?? buffers[result.selected_stem];
      if (!b) continue;
      const at = Math.round(audioFrom * b.sampleRate);
      mixInto(separated, Array.from({ length: b.numberOfChannels }, (_, ch) => b.getChannelData(ch).subarray(at, at + frames)), 1);
    }
    const notes = viewNotes
      .filter((n) => n.string != null && n.time + n.duration > from)
      .map((n) => ({ ...n, time: n.time - from }));
    const written = synthesize(notes, rate, playDuration - from, 1, 0.3, sound);
    const left = which === "written" ? written : separated[0],
      right = which === "part" ? separated[1] : which === "written" ? written : written;
    if (which === "both") {
      // Separated part in the left ear, the notes as written in the right.
      const mono = separated[0].map((v, i) => 0.5 * (v + separated[1][i]));
      left.set(mono.subarray(0, left.length));
    }
    start(toBuffer([left, right], rate), c.currentTime + 0.05, from, 1, null);
    setPlaying(true);
    setScorePlaying(which);
    tick();
  }

  const tuning = result?.tuning;
  const songInstrumentMismatch = song && song.instrument !== settings.instrument;
  const fmt = (t: number) => `${Math.floor(t / 60)}:${String(Math.floor(t % 60)).padStart(2, "0")}`;
  const flatNames = ["C", "D♭", "D", "E♭", "E", "F", "G♭", "G", "A♭", "A", "B♭", "B"];
  const noteName = (m: number) =>
    ((result?.key?.fifths ?? 0) < 0 || settings.tuning.includes("half_step") || settings.tuning.includes("c_sharp") ? flatNames : names)[m % 12] +
    (Math.floor(m / 12) - 1);
  const barAt = (t: number) => Math.max(1, bars.filter((b) => b <= t + 1e-3).length);

  async function openPlayAlong() {
    stop();
    setError("");
    const fromTab = tabParts.find((p) => !/vocal|voice|bass|drum|percussion/i.test(p.name))?.notes ?? [];
    if (fromTab.length) {
      setPlayNotes(fromTab);
      setPlayAlong(true);
      return;
    }
    if (viewNotes.length) {
      setPlayNotes(viewNotes);
      setPlayAlong(true);
      return;
    }
    if (!song) return;
    setScoreBusy(true);
    try {
      const written = await requestScore(song.id, {
        part: scorePart,
        role: scoreRole,
        tuning: settings.tuning,
        capo: settings.capo,
      });
      setScore(written);
      setPlayNotes(written.notes);
      setPlayAlong(true);
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    } finally {
      setScoreBusy(false);
    }
  }

  async function acceptPhoneTake(incoming: IncomingTake) {
    if (!song || !target) throw Error("Load a song on the TV before sending a take.");
    const c = context();
    await c.resume();
    const buffer = await decodePhoneTake(c, incoming);
    const startAt = loopOn ? range.start : 0;
    const endAt = loopOn ? range.end : Math.min(duration, startAt + buffer.duration);
    const reference = render("only", startAt, endAt, c.sampleRate, { speed });
    const refMono = new Float32Array(Math.min(buffer.length, reference[0].length));
    for (let i = 0; i < refMono.length; i++) refMono[i] = (reference[0][i] + reference[1][i]) / 2;
    const est = estimateOffset(refMono, buffer.getChannelData(0).subarray(0, refMono.length), c.sampleRate, 0.3);
    const shift = est ? Math.round(est.seconds * c.sampleRate) : 0;
    const aligned = buffer.getChannelData(0).subarray(Math.max(0, shift));
    const length = Math.max(1, Math.round((endAt - startAt) * c.sampleRate / Math.max(0.5, speed)));
    const final = aligned.subarray(0, Math.min(aligned.length, length));
    const takeBuffer = c.createBuffer(1, Math.max(1, final.length), c.sampleRate);
    takeBuffer.getChannelData(0).set(final);
    setTake({
      buffer: takeBuffer,
      start: startAt,
      end: endAt,
      speed,
      target: target.id,
      detail:
        "Recorded on the paired phone and sent to this session." +
        (est ? ` Lined up by matching attacks (${Math.round(est.seconds * 1000)} ms).` : "") +
        (speed !== 1 ? ` Played at ${Math.round(speed * 100)}% speed.` : ""),
    });
    setMixUrl("");
  }

  async function companionCommand(cmd: CompanionCommand) {
    markLesson("song");
    if (cmd.op === "play") {
      if (!playing) await play();
    } else if (cmd.op === "pause" || cmd.op === "stop" || cmd.op === "phoneRecordStop") stop();
    else if (cmd.op === "phoneRecordStart") {
      if (!playing) await play();
    } else if (cmd.op === "setSpeed" && cmd.speed) setSpeed(cmd.speed);
    else if (cmd.op === "setLoop") {
      setLoopOn(cmd.on !== false);
      if (cmd.fromBar) setFromBar(Math.max(1, cmd.fromBar));
      if (cmd.toBar) setToBar(Math.max(cmd.fromBar ?? fromBar, cmd.toBar));
    } else if (cmd.op === "setSmartLoop") {
      setSmart({ ...smart, on: cmd.on !== false });
    } else if (cmd.op === "selectSection") {
      const lesson = lessons.find((l) => l.id === cmd.id);
      if (lesson) {
        showSongVersion(grade, lesson.id);
        setLoopOn(true);
        setFromBar(lesson.startBar);
        setToBar(lesson.endBar);
      } else if (cmd.fromBar && cmd.toBar) {
        setLoopOn(true);
        setFromBar(cmd.fromBar);
        setToBar(cmd.toBar);
      }
    }
  }

  useHostAdapter("song", {
    getState: () => ({
      surface: "song",
      title: song?.name ?? "",
      playing,
      recording,
      speed,
      loopOn,
      fromBar,
      toBar,
      barCount: bars.length,
      sections: lessons.map((l) => ({ id: l.id, label: l.name, fromBar: l.startBar, toBar: l.endBar })),
      canPlay: !!song && Object.keys(buffers).length > 0,
      canRecord: !!song && !!target,
      smartLoopOn: smart.on,
      phoneHint: song ? "Play, loop or pick a section. Record on the phone to send a take to this song." : "Load a song on the TV first.",
    }),
    command: companionCommand,
    receiveTake: acceptPhoneTake,
  });

  const playSources: PlayAlongAudio[] = [
    {
      id: "original",
      label: "The original",
      render: async (from, to, sp) => toBuffer(render("mixer", from, to, context().sampleRate, { speed: sp, click: clickOn }), context().sampleRate),
    },
    {
      id: "guitar",
      label: "The separated guitar",
      render: async (from, to, sp) => toBuffer(render("only", from, to, context().sampleRate, { speed: sp, click: clickOn }), context().sampleRate),
    },
    {
      id: "backing",
      label: "Backing without guitar",
      render: async (from, to, sp) => {
        const dedicated = buffers.backing;
        if (!dedicated) {
          return toBuffer(render("without", from, to, context().sampleRate, { speed: sp, click: clickOn }), context().sampleRate);
        }
        const rate = dedicated.sampleRate;
        const start = Math.max(0, Math.round(from * rate));
        const frames = Math.max(1, Math.ceil((to - from) * rate));
        const channels = [0, 1].map((c) => {
          const src = dedicated.getChannelData(Math.min(c, dedicated.numberOfChannels - 1));
          const slice = new Float32Array(frames);
          slice.set(src.subarray(start, Math.min(src.length, start + frames)));
          return slice;
        });
        const stretched = stretchBacking(channels, rate, sp) as [Float32Array, Float32Array];
        if (clickOn) addClicks(stretched, rate, clickTimes(result_beats(), from, to), from, sp);
        return toBuffer(stretched, rate);
      },
    },
  ];

  return (
    <section className="panel song-lab" id="song-lab" aria-labelledby="song-lab-title" onPointerDown={() => markLesson("song")}>
      <div className="eyebrow">LEARN A SONG</div>
      <h2 id="song-lab-title">Break a song into its instruments</h2>
      <p className="panel-desc">
        Add a song you want to learn. We separate every instrument, find your{" "}
        {profile.name.toLowerCase()} part, suggest the tuning, and write out tab and notation. Then play along
        with the band while your part is muted.
      </p>

      <div className="segmented" role="tablist" aria-label="Song source">
        <button className={mode === "file" ? "chosen" : ""} onClick={() => setMode("file")} disabled={busy}>
          <Upload size={13} /> Upload a file
        </button>
        <button className={mode === "url" ? "chosen" : ""} onClick={() => setMode("url")} disabled={busy}>
          <Link2 size={13} /> Link to an audio file
        </button>
      </div>
      {mode === "file" ? (
        <label className={"drop " + (file ? "loaded" : "")}>
          <input
            id="song-file"
            type="file"
            accept={MEDIA_ACCEPT}
            disabled={busy}
            onChange={(e) => setFile(e.target.files?.[0] ?? null)}
          />
          <span className="upload-icon"><Music2 size={22} /></span>
          <strong>{file ? file.name : "Choose the song"}</strong>
          <span>MP3, WAV, FLAC, OGG, M4A, or the sound of a WebM/MP4 video · up to 10 minutes</span>
        </label>
      ) : (
        <div className="song-url">
          <input
            id="song-url"
            type="url"
            inputMode="url"
            placeholder="https://example.com/my-song.mp3"
            value={url}
            disabled={busy}
            onChange={(e) => setUrl(e.target.value)}
          />
          <small>
            A direct link to an audio file you have the right to use. YouTube, Spotify and other streaming links
            can't be used: their terms forbid downloading and the audio is protected.
          </small>
        </div>
      )}
      <TranscriberSelect disabled={busy} />
      {profile.openStrings.length > 0 && (
        <label className="speed song-tone">
          Guitar sound in this song
          <select id="song-tone" value={songTone} disabled={busy} onChange={(e) => setSongTone(e.target.value as typeof songTone)}>
            <option value="auto">Work it out for me</option>
            <option value="clean">Clean</option>
            <option value="crunch">Crunch / light overdrive</option>
            <option value="distorted">Distorted / high gain</option>
          </select>
          <small className="helper">Distortion hides note starts; telling us helps the transcription catch more notes.</small>
        </label>
      )}
      {profile.id === "guitar" && (
        <label className="consent">
          <input
            id="song-refine"
            type="checkbox"
            checked={refine && refineAvailable}
            disabled={busy || !refineAvailable}
            onChange={(e) => setRefine(e.target.checked)}
          />
          <span>
            Refine until it matches
            <br />
            <small>
              {refineAvailable
                ? "After the guitar is transcribed, play it back and revise the notes until they stop getting closer to the original. A file or a direct audio link can be refined. Written notation is already exact, so that path is left alone."
                : "Available once the server is started with FRETWORK_REFINE=1. The switch stays off until then."}
            </small>
          </span>
        </label>
      )}
      <label className="consent">
        <input
          id="song-consent"
          type="checkbox"
          checked={consent}
          disabled={busy}
          onChange={(e) => setConsent(e.target.checked)}
        />
        <span>
          Upload this song to the analysis server. It is kept for one hour, then deleted, and is never shared or
          used for training.
        </span>
      </label>
      <button
        className="primary"
        disabled={busy || !consent || (mode === "file" ? !file : !url.trim())}
        onClick={breakDown}
      >
        {busy ? "Working…" : `Break it down for ${profile.name.toLowerCase()}`} <SlidersHorizontal size={15} />
      </button>
      {song && !result && (
        <p className="job-stage" role="status">
          <span className="status-dot" /> {song.stage}
          {song.status === "separating" && " · a 4-minute song takes a few minutes on a CPU"}
        </p>
      )}
      {error && <p className="error" role="alert">{error}</p>}

      {result && (
        <div className="song-results">
          {songInstrumentMismatch && (
            <p className="notice-strong">
              This breakdown was made for {song!.instrument}. Break it down again to get the {profile.name.toLowerCase()} part.
            </p>
          )}

          <div className="song-facts">
            <div><small>Key</small><b>{result.key?.key ?? "Unclear"}</b>{result.key && <span className={"chip " + result.key.confidence}>{result.key.confidence}</span>}</div>
            <div><small>Tempo</small><b>{result.tempo.bpm} BPM</b><span className="chip">{result.tempo.time_signature}</span></div>
            <div><small>Length</small><b>{fmt(duration)}</b><span className="chip">{bars.length} bars</span></div>
          </div>
          <RefinementReport refinement={result.refinement} />
          {result.key && result.key.confidence !== "high" && (
            <p className="helper">Could also be {result.key.alternatives.join(" or ")}.</p>
          )}

          {tuning && profile.openStrings.length > 0 && (
            <div className="tuning-card">
              <h3>Before you play: tune to the song</h3>
              <p>
                Suggested: <b>{tuningName(tuning.suggested)}</b>
                {Math.abs(tuning.reference_cents) >= 15 && <> at A4 = {tuning.reference_a4_hz} Hz</>}
              </p>
              <ul>{tuning.reasons.map((r) => <li key={r}>{r}</li>)}</ul>
              <div className="tuning-actions">
                <button
                  className="primary"
                  disabled={settings.tuning === tuning.suggested && (settings.referenceCents ?? 0) === (Math.abs(tuning.reference_cents) >= 15 ? tuning.reference_cents : 0)}
                  onClick={() =>
                    onSettings({
                      ...settings,
                      tuning: tuning.suggested,
                      referenceCents: Math.abs(tuning.reference_cents) >= 15 ? tuning.reference_cents : 0,
                    })
                  }
                >
                  {settings.tuning === tuning.suggested ? "Tuning set" : `Tune to ${tuningName(tuning.suggested)}`}
                </button>
                {tuning.options.length > 1 && (
                  <select
                    aria-label="Other tunings that fit"
                    value=""
                    onChange={(e) => e.target.value && onSettings({ ...settings, tuning: e.target.value })}
                  >
                    <option value="">Other tunings that fit…</option>
                    {tuning.options.slice(1).map((t) => <option key={t} value={t}>{tuningName(t)}</option>)}
                  </select>
                )}
              </div>
              <p className="helper">
                Then switch on the tuner under "Your take" and play each open string: {profile.openStrings.map((m) => noteName(m)).join(" · ")}.
              </p>
            </div>
          )}

          {song?.instrument !== "piano" && result.tone_match && <ToneMatch match={result.tone_match} />}

          <h3 className="section-title">What's in this song</h3>
          {loading && <p className="helper">Loading the separated tracks…</p>}
          <div className="mixer" role="group" aria-label="Instrument mixer">
            {tracks.map((t) => {
              const part = parts.find((p) => p.id === t.id);
              const audible = listen !== "mixer" || mixerGain(t.id) > 0;
              const inTarget = !!target?.parts.includes(t.id);
              return (
                <div key={t.id} className={"mixer-row " + (audible ? "" : "silent ") + (inTarget ? "mine" : "")}>
                  <div className="mixer-name">
                    <b>{t.label}</b>
                    <small>
                      {t.verdict === "trace" ? "faint / mostly bleed" : "detected"}
                      {part && part.role !== "silent" && ` · ${part.role}`}
                      {part?.doubled && " · same part double-tracked"}
                    </small>
                  </div>
                  <button
                    aria-pressed={listen === "mixer" && solo === t.id}
                    className={listen === "mixer" && solo === t.id ? "on" : ""}
                    onClick={() => { setListen("mixer"); setSolo(solo === t.id ? null : t.id); }}
                  >
                    Solo
                  </button>
                  <button
                    aria-pressed={listen === "mixer" && muted.includes(t.id)}
                    className={listen === "mixer" && muted.includes(t.id) ? "on" : ""}
                    onClick={() => { setListen("mixer"); setMuted(muted.includes(t.id) ? muted.filter((m) => m !== t.id) : [...muted, t.id]); }}
                  >
                    Mute
                  </button>
                </div>
              );
            })}
          </div>
          {targets.length > 0 && (
            <div className="part-picker">
              <label>
                What I'll play
                <select id="my-part" value={target?.id ?? ""} onChange={(e) => setTargetId(e.target.value)}>
                  {targets.map((t) => (
                    <option key={t.id} value={t.id}>
                      {t.label} · {t.detail}
                    </option>
                  ))}
                </select>
              </label>
              {parts.length > 1 && (
                <p className="helper">
                  We found {parts.filter((p) => p.role !== "silent").length} {profile.name.toLowerCase()} parts from the stereo pan when
                  that cue is present, otherwise from timbre, register and whether the part is playing rhythm or lead. Each bar is
                  marked as lead or rhythm. Pick one guitar, or every lead passage whichever guitar plays it.
                </p>
              )}
            </div>
          )}
          <div className="presets" role="group" aria-label="What to hear">
            <button className={listen === "mixer" && !solo && !muted.length ? "on" : ""} onClick={() => choose("mixer")}>Full song</button>
            <button className={listen === "only" ? "on" : ""} onClick={() => choose("only")}>Only what I'll play</button>
            <button className={listen === "without" ? "on" : ""} onClick={() => choose("without")}>Band without it</button>
          </div>

          <div className="transport">
            <button className="primary" disabled={loading || recording || preparing || !Object.keys(buffers).length} onClick={() => (playing ? stop() : play())}>
              {playing ? <Pause size={15} /> : <Play size={15} />} {preparing ? "Preparing…" : playing ? "Pause" : "Play"}
            </button>
            <input
              aria-label="Song position"
              type="range"
              min={0}
              max={duration}
              step={0.1}
              value={position}
              onChange={(e) => { setPosition(Number(e.target.value)); if (playing) stop(); }}
            />
            <span className="mono">{fmt(position)} · bar {barAt(position)}</span>
            <label className="speed">
              <input id="click-on" type="checkbox" checked={clickOn} onChange={(e) => setClickOn(e.target.checked)} />
              <Timer size={13} /> Click
            </label>
            <label className="speed">
              <Gauge size={13} /> Speed
              <select id="speed" value={speed} disabled={recording} onChange={(e) => setSpeed(Number(e.target.value))}>
                {SPEEDS.map((v) => <option key={v} value={v}>{Math.round(v * 100)}%</option>)}
              </select>
            </label>
          </div>
          {speed !== 1 && (
            <p className="helper">
              Slowed to {Math.round(speed * 100)}% without changing pitch, so you can still tune and play along in key.
            </p>
          )}
          <div className="loop">
            <label className="consent">
              <input id="loop-on" type="checkbox" checked={loopOn} onChange={(e) => setLoopOn(e.target.checked)} />
              <span><Repeat size={12} /> Loop bars</span>
            </label>
            <input aria-label="Loop from bar" type="number" min={1} max={bars.length} value={fromBar} onChange={(e) => setFromBar(Math.max(1, Number(e.target.value)))} />
            <span>to</span>
            <input aria-label="Loop to bar" type="number" min={fromBar} max={bars.length} value={toBar} onChange={(e) => setToBar(Math.max(fromBar, Number(e.target.value)))} />
            <span className="helper">{fmt(range.start)}–{fmt(range.end)}</span>
          </div>

          <div className="chord-strip" aria-label="Chords">
            {result.chords.filter((c) => c.chord !== "N").map((c, i) => (
              <button key={i} className={position >= c.start && position < c.end ? "now" : ""} onClick={() => setPosition(c.start)}>
                <b>{c.chord}</b><small>bar {barAt(c.start)}</small>
              </button>
            ))}
          </div>

          <div className="play-along-launch">
            <button className="primary" disabled={loading || recording || preparing || !Object.keys(buffers).length || profile.openStrings.length === 0} onClick={openPlayAlong}>
              Play-along highway
            </button>
            <p className="helper">Full-screen scrolling tab for a TV: six string lanes, fret numbers, live scoring from your mic or amp.</p>
          </div>

          <FollowAlong
            chords={result.chords}
            trainedChords={!!result.provenance?.chords?.startsWith("BTC")}
            time={position}
            openStrings={profile.openStrings}
            sources={[
              ...tabParts.filter((p) => !/vocal|voice|bass|drum|percussion/i.test(p.name)).map((p) => ({ id: `tab:${p.name}`, label: `Your tab: ${p.name}`, notes: p.notes })),
              ...(score ? [{ id: "score", label: `The app's transcription: ${score.label}`, notes: score.notes }] : []),
            ]}
            take={
              checks[checkAt]?.start != null
                ? {
                    marks: shownReport(checks[checkAt].comparison)?.notes ?? [],
                    start: checks[checkAt].start!,
                    speed: checks[checkAt].speed ?? 1,
                    label: checks[checkAt].label,
                  }
                : null
            }
          />

          <h3 className="section-title">Tab and notation</h3>
          <div className="score-controls">
            {parts.length > 1 && (
              <label>
                Part
                <select id="score-part" value={scorePart} onChange={(e) => setScorePart(e.target.value)}>
                  <option value="all">All {profile.name.toLowerCase()} parts</option>
                  {parts.map((p) => <option key={p.id} value={p.id}>{p.label}</option>)}
                </select>
              </label>
            )}
            <label>
              Passages
              <select id="score-role" value={scoreRole} onChange={(e) => setScoreRole(e.target.value)}>
                <option value="any">Everything</option>
                <option value="lead">Lead passages only (any {profile.name.toLowerCase()})</option>
                <option value="rhythm">Rhythm / chords only</option>
              </select>
            </label>
            <span className="helper">Tab for {tuningName(settings.tuning)}{settings.capo ? `, capo ${settings.capo}` : ""}</span>
            <button className="primary" disabled={scoreBusy} onClick={showScore}>
              {scoreBusy ? "Writing it out…" : "Show tab & notation"}
            </button>
          </div>
          {song && result && parts.length > 0 && <TranscriptionCheck songId={song.id} parts={parts} />}
          {song && result && song.instrument === "guitar" && <TabParts
              songId={song.id}
              songTitle={song.name}
              onParts={setTabParts}
            />}
          {score && (
            <div className="score">
              <p className="helper">
                {score.label} · {viewNotes.length} notes · {score.key?.key ?? ""} · {score.tempo.bpm} BPM. Automatic transcription:
                check it by ear and against a trusted source before relying on it.
              </p>
              <LessonControls
                grade={grade}
                lessonId={lessonId}
                lessons={lessons}
                disabled={recording}
                onGrade={(g) => showSongVersion(g, lessonId)}
                onLesson={(id) => showSongVersion(grade, id)}
              />
              {score.unplayable_notes > 0 && (
                <p className="notice-strong">
                  {score.unplayable_notes} {score.unplayable_notes === 1 ? "note is" : "notes are"} below the lowest string in{" "}
                  {tuningName(settings.tuning)}, so {score.unplayable_notes === 1 ? "it is" : "they are"} left out of the tab and
                  notation. Often that's bass bleeding into the guitar part; if the song really goes that low, use the
                  suggested tuning above.
                </p>
              )}
              <div className="score-listen">
                <p className="helper">
                  Listen from {fmt(position >= duration - 0.2 ? 0 : position)}: compare what the app separated with what it wrote down.
                </p>
                <div className="presets">
                  {(["part", "written", "both"] as const).map((w) => (
                    <button key={w} className={scorePlaying === w ? "on" : ""} disabled={loading} onClick={() => playScore(w)}>
                      {scorePlaying === w ? <Square size={13} /> : <Play size={13} />}{" "}
                      {w === "part" ? "What it heard (separated part)" : w === "written" ? "The tab as written" : "Both (heard left, written right)"}
                    </button>
                  ))}
                </div>
                <GuitarSoundPicker sound={sound} onChange={setSound} detected={result.tone} />
              </div>
              <Suspense fallback={<p className="helper">Loading the notation view…</p>}>
                <Notation
                  musicxml={viewBytes ? undefined : score.musicxml}
                  bytes={viewBytes ?? undefined}
                  tab={profile.openStrings.length > 0}
                  marks={
                    !viewBytes &&
                    checks[checkAt] &&
                    checks[checkAt].part === score.part &&
                    checks[checkAt].role === score.role
                      ? shownReport(checks[checkAt].comparison)?.notes
                      : undefined
                  }
                  onBarSelect={pickBars}
                />
              </Suspense>
              <BarStrip
                count={bars.length}
                from={fromBar}
                to={toBar}
                loopOn={loopOn}
                disabled={recording}
                onRange={(from, to) => {
                  setFromBar(from);
                  setToBar(to);
                  setLoopOn(true);
                }}
              />
              <a className="download" href={xmlUrl} download={`${song!.name.replace(/\.[^.]+$/, "")} - ${score.label}.musicxml`}>
                <Download size={14} /> Download MusicXML (opens in MuseScore, Guitar Pro, Sibelius)
              </a>
              <div className="presets">
                <button type="button" onClick={() => downloadGuitarPro()}>
                  Prepare Guitar Pro download
                </button>
                {gpUrl && (
                  <a className="download" href={gpUrl} download={gpDownloadName(song!.name.replace(/\.[^.]+$/, ""))}>
                    <Download size={14} /> Download as Guitar Pro (opens in Guitar Pro 7/8, TuxGuitar, Songsterr)
                  </a>
                )}
              </div>
              {onPracticeTab && (
                <div className="presets">
                  <button
                    onClick={() =>
                      onPracticeTab(
                        viewBytes
                          ? { name: `${song!.name.replace(/\.[^.]+$/, "")} - ${score.label} · ${grade}`, bytes: viewBytes }
                          : { name: `${song!.name.replace(/\.[^.]+$/, "")} - ${score.label}`, musicxml: score.musicxml },
                      )
                    }
                  >
                    Practise from this tab
                  </button>
                </div>
              )}
              {score && onPracticeProject && <button disabled={recording || duration > 600 || !viewNotes.length} onClick={() => {
                stop();
                const piece = songPiece(score);
                const chosen = lessonId === "all" ? lessons : lessons.filter((l) => l.id === lessonId);
                const practiceDuration = viewBytes ? Math.max(...viewNotes.map((n) => n.time + n.duration), 0.1) : duration;
                onPracticeProject({
                  title: `${song!.name} · ${grade}`,
                  part: score.label,
                  tuning: settings.tuning,
                  capo: settings.capo,
                  bpm: score.tempo.bpm,
                  duration: Math.min(600, practiceDuration),
                  notes: viewNotes,
                  origin: "transcription",
                  sections: practiceSections(
                    chosen.map((l) => (lessonId === "all" ? l : { ...l, start: 0, end: practiceDuration })),
                    Math.min(600, practiceDuration),
                  ),
                });
              }}>Review → practise → retry this part</button>}
              <p className="helper">
                Notes look wrong? Download the MusicXML, fix it in MuseScore or Guitar Pro, then load it under "Learn from a tab
                or score" below. Or use a tab you already have.
              </p>
            </div>
          )}

          <h3 className="section-title">Play along and record</h3>
          <p className="panel-desc">
            Wear headphones. You get a four-beat count-in, then the band plays without{" "}
            <b>{target ? target.label.toLowerCase() : "your part"}</b>
            {loopOn ? ` for bars ${fromBar}–${toBar}` : " for the whole song"}
            {speed !== 1 ? ` at ${Math.round(speed * 100)}% speed` : ""} while we record you. Afterwards your take
            drops into the song in its place.
          </p>
          <p className="helper">
            The backing track is the song minus the guitar. Speed uses the control above and keeps pitch.
          </p>
          <div className="presets">
            <button disabled={!song || loading} onClick={() => downloadBacking()}>
              <Download size={13} /> Download backing track
            </button>
          </div>
          <TrainerControls trainer={trainer} onChange={setTrainer} status={trainerStatus} disabled={recording} />
          <SmartLoopControls loop={smart} onChange={setSmart} status={smartStatus} disabled={recording} />
          <YourSound
            sound={mySound}
            onChange={(next) => {
              setMySound(next);
              if (tryingSound) rec.current?.monitor(next, next.level);
            }}
            latencyMs={latency?.ok ? latency.ms : null}
            trying={tryingSound}
            onTry={trySound}
            disabled={recording}
          />
          <LatencyCheck
            recorder={recorder}
            latency={latency}
            disabled={recording}
            onBefore={stop}
            onMeasured={setLatency}
          />
          <label className="consent">
            <input id="guide" type="checkbox" checked={guide} onChange={(e) => setGuide(e.target.checked)} />
            <span>Keep the original quietly in my headphones as a guide</span>
          </label>
          <div className="record-row">
            {!recording ? (
              <button className="primary" disabled={loading || preparing || !target || !Object.keys(buffers).length} onClick={recordAlong}>
                <Mic size={15} /> Play along & record
              </button>
            ) : (
              <button className="primary recording" onClick={() => rec.current?.stop()}>
                <Square size={15} /> Stop
              </button>
            )}
            {recording && <span className="job-stage"><span className="status-dot" /> Recording · bar {barAt(position)}</span>}
          </div>
          <label className="drop compact">
            <input
              id="earlier-take"
              type="file"
              accept={MEDIA_ACCEPT}
              disabled={locating || recording}
              onChange={(e) => e.target.files?.[0] && findTake(e.target.files[0])}
            />
            <Search size={15} />
            <span>{locating ? "Finding where it fits…" : "Or upload a recording you made earlier and we'll find where it fits"}</span>
          </label>
          {located && (
            <div className="located" role="status">
              <p className="helper">
                {located.confidence === "repeated"
                  ? "This part repeats in the song. Pick the right place:"
                  : located.confidence === "low"
                    ? "Not a confident match. Check the place, or pick another:"
                    : "Found it:"}
              </p>
              <div className="presets">
                {located.candidates.map((c, i) => (
                  <button
                    key={i}
                    className={take?.buffer === located.buffer && Math.abs(take.start - c.start) < 0.01 ? "on" : ""}
                    onClick={() => useLocated(located.buffer, c.start)}
                  >
                    Bar {c.bar ?? "?"} · {fmt(c.start)} · {Math.round(c.similarity * 100)}%
                  </button>
                ))}
              </div>
            </div>
          )}
          {take && (
            <div className="take-card">
              <p className="helper">{take.detail}</p>
              <div className="presets">
                <button onClick={hearTake}>
                  <Headphones size={13} /> Hear yourself in the band
                </button>
                <button onClick={hearMine}>
                  <Mic size={13} /> Just me
                </button>
                <button onClick={hearOriginal}>
                  <Music2 size={13} /> The original
                </button>
                <button onClick={exportMix}><Download size={13} /> Make a mix to keep</button>
                <button onClick={compareTake}>Compare with the original part</button>
                {song?.instrument !== "piano" && result.tone_match && !result.tone_match.error && (
                  <button disabled={toneBusy} onClick={compareTone}>
                    {toneBusy ? "Comparing tone…" : "Compare my tone with the song"}
                  </button>
                )}
                {song?.instrument === "guitar" && tabNames.length > 0 && (
                  <label className="speed">
                    Mark against
                    <select
                      id="mark-against"
                      value={markAgainst}
                      onChange={(e) => {
                        markChosen.current = true;
                        setMarkAgainst(e.target.value);
                      }}
                    >
                      {tabNames.map((n) => (
                        <option key={n} value={n}>
                          Your tab: {n}
                        </option>
                      ))}
                      <option value="">The app's transcription</option>
                    </select>
                  </label>
                )}
                {song?.instrument === "guitar" && (
                  <button className="primary" disabled={checking} onClick={checkTake}>
                    {checking ? "Checking the take…" : "Review my take"}
                  </button>
                )}
              </div>
              {toneCompare && (
                <p className="notice-strong" role="status">
                  {toneCompare.summary}
                  {take.recorded
                    ? " Compared using the amp and pedals under Your sound, because the take itself is recorded clean."
                    : " Compared from the uploaded recording as it is."}
                  {toneCompare.note ? ` ${toneCompare.note}` : ""}
                </p>
              )}
              {checks.length > 1 && (
                <div className="presets" role="tablist" aria-label="Recent takes">
                  {checks.map((item, i) => (
                    <button key={item.id} className={i === checkAt ? "on" : ""} onClick={() => setCheckAt(i)}>
                      {item.label}
                    </button>
                  ))}
                </div>
              )}
              {checks[checkAt] && (
                <TakeReport
                  comparison={checks[checkAt].comparison}
                  onPractise={practiseBars}
                  plan={plan}
                  onPlanLoop={applyPlan}
                />
              )}
              {!tabNames.length && song?.instrument === "guitar" && (
                <p className="helper">
                  {tabParts.length
                    ? "None of your tab's parts plays in this stretch of the song, so the take is marked against the app's own transcription."
                    : 'Load your tab for this song under "Name the guitar parts from a tab file" to be marked against the tab instead of the app\'s own transcription, which is much less reliable on band recordings.'}
                </p>
              )}
              {mixUrl && (
                <a className="download" href={mixUrl} download={`${song!.name.replace(/\.[^.]+$/, "")} - with me.wav`}>
                  <Download size={14} /> Download your version (WAV)
                </a>
              )}
            </div>
          )}
          <Progress
            history={history}
            pass={trainer.pass}
            onPractise={practiseBars}
            onClear={() => {
              if (progressKey) clearProgress(progressKey);
              setHistory([]);
            }}
          />
          {playAlong && song && (
            <PlayAlong
              title={song.name}
              notes={playNotes}
              openStrings={profile.openStrings}
              maxFret={profile.maxFret}
              duration={
                viewBytes && lessonId !== "all"
                  ? Math.max(0.1, (lessons.find((l) => l.id === lessonId)?.end ?? duration) - (lessons.find((l) => l.id === lessonId)?.start ?? 0))
                  : duration
              }
              bars={
                viewBytes && lessonId !== "all"
                  ? bars
                      .filter((t) => {
                        const lesson = lessons.find((l) => l.id === lessonId);
                        return lesson ? t >= lesson.start - 1e-6 && t < lesson.end : true;
                      })
                      .map((time, i) => ({ number: i + 1, time: time - (lessons.find((l) => l.id === lessonId)?.start ?? 0) }))
                  : bars.map((time, i) => ({ number: i + 1, time }))
              }
              sources={playSources}
              initialSpeed={speed}
              initialLoop={loopOn ? { from: fromBar, to: toBar } : null}
              latency={latency}
              onLatency={setLatency}
              midiMin={profile.midi_min}
              monitorSound={mySound.monitor ? mySound : null}
              songKey={progressKey}
              bpm={result?.tempo.bpm || 100}
              initialSmart={smart}
              onClose={() => setPlayAlong(false)}
              onFinished={(summary, playedSpeed, from, to) => {
                if (!progressKey) return;
                const next = addEntry(history, {
                  at: Date.now(),
                  from,
                  to,
                  speed: playedSpeed,
                  score: summary.percent,
                  against: playNotes === score?.notes ? "play-along: transcription" : "play-along: tab",
                });
                setHistory(next);
                saveProgress(progressKey, next);
              }}
            />
          )}
          <details className="provenance">
            <summary>How reliable is this?</summary>
            <ul>{result.warnings.map((w) => <li key={w}>{w}</li>)}</ul>
          </details>
        </div>
      )}
    </section>
  );
}
