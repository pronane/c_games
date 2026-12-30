import { useEffect, useMemo, useRef, useState } from "react";
import { note as noteName } from "./analysis";
import { captureError } from "./audioInputs";
import type { BoardNote } from "./Fretboard";
import { EMPTY_PAD, padEdges, readPad, type PadAction } from "./gamepad";
import LatencyCheck from "./LatencyCheck";
import { LiveListen } from "./liveListen";
import { loadLatency, type LatencyResult } from "./practice";
import {
  buildHighway,
  compensateLatency,
  highwayX,
  LANE_COLOURS,
  liveFeedback,
  midiFromHz,
  scoreOnsets,
  soundingAt,
  type HighwayNote,
  type PlayedOnset,
  type ScoreSummary,
} from "./playAlongLogic";
import { Recorder } from "./recorder";
import { useHostAdapter } from "./useHostAdapter";
import type { CompanionCommand } from "./companion";
import BarStrip from "./BarStrip";
import {
  DEFAULT_SMART_LOOP,
  emptyProgress,
  judgePass,
  loadLoopProgress,
  saveLoopProgress,
  scheduleCountIn,
  type SmartLoop,
} from "./smartLoop";

export type PlayAlongAudio = {
  id: string;
  label: string;
  render: (from: number, to: number, speed: number) => Promise<AudioBuffer>;
};

export type PlayAlongBar = { number: number; time: number };

type Screen = "ready" | "playing" | "paused" | "summary";

const SPEEDS = [1, 0.95, 0.9, 0.85, 0.8, 0.75, 0.7, 0.65, 0.6, 0.55, 0.5];
const LOOK_AHEAD = 2.4;

export default function PlayAlong({
  title,
  notes,
  openStrings,
  maxFret,
  duration,
  bars,
  sources,
  initialSpeed = 1,
  initialLoop,
  latency,
  onLatency,
  onClose,
  onFinished,
  midiMin = 36,
  monitorSound = null,
  songKey = "",
  bpm = 100,
  initialSmart,
}: {
  title: string;
  notes: BoardNote[];
  openStrings: number[];
  maxFret: number;
  duration: number;
  bars: PlayAlongBar[];
  sources: PlayAlongAudio[];
  initialSpeed?: number;
  initialLoop?: { from: number; to: number } | null;
  latency: LatencyResult | null;
  onLatency: (result: LatencyResult) => void;
  onClose: () => void;
  onFinished: (summary: ScoreSummary, speed: number, fromBar: number, toBar: number) => void;
  midiMin?: number;
  monitorSound?: import("./guitarTone").GuitarSound | null;
  songKey?: string;
  bpm?: number;
  initialSmart?: SmartLoop;
}) {
  const highway = useMemo(() => buildHighway(notes, openStrings, maxFret), [notes, openStrings, maxFret]);
  const [screen, setScreen] = useState<Screen>("ready"),
    [sourceId, setSourceId] = useState(sources[0]?.id ?? ""),
    [speed, setSpeed] = useState(initialSpeed),
    [loopOn, setLoopOn] = useState(!!initialLoop),
    [fromBar, setFromBar] = useState(initialLoop?.from ?? 1),
    [toBar, setToBar] = useState(initialLoop?.to ?? Math.max(1, bars.length)),
    [error, setError] = useState(""),
    [preparing, setPreparing] = useState(false),
    [hud, setHud] = useState({ score: 0, streak: 0, percent: null as number | null, feedback: "", now: "" }),
    [summary, setSummary] = useState<ScoreSummary | null>(null),
    [menu, setMenu] = useState(0),
    [savedLatency, setSavedLatency] = useState<LatencyResult | null>(latency ?? loadLatency()),
    [smart, setSmart] = useState<SmartLoop>(initialSmart ?? DEFAULT_SMART_LOOP),
    [smartStatus, setSmartStatus] = useState(""),
    [counting, setCounting] = useState(0);
  const smartRef = useRef(smart),
    fromBarRef = useRef(fromBar),
    toBarRef = useRef(toBar),
    songKeyRef = useRef(songKey),
    lastSong = useRef(0),
    passLock = useRef(false);
  smartRef.current = smart;
  fromBarRef.current = fromBar;
  toBarRef.current = toBar;
  songKeyRef.current = songKey;
  const range = useMemo(() => {
    if (!loopOn || !bars.length) return { start: 0, end: duration };
    const a = bars[Math.max(0, fromBar - 1)]?.time ?? 0;
    const b = bars[Math.min(bars.length, toBar)]?.time ?? duration;
    return { start: a, end: Math.max(a + 0.4, b) };
  }, [loopOn, bars, fromBar, toBar, duration]);
  const canvas = useRef<HTMLCanvasElement | null>(null),
    ctx = useRef<AudioContext | null>(null),
    sourceNode = useRef<AudioBufferSourceNode | null>(null),
    listen = useRef<LiveListen | null>(null),
    rec = useRef<Recorder | null>(null),
    raf = useRef(0),
    padPrev = useRef(EMPTY_PAD),
    clock = useRef({ context: 0, song: 0, speed: 1, loop: null as null | { start: number; end: number } }),
    onsets = useRef<PlayedOnset[]>([]),
    judged = useRef<ScoreSummary | null>(null),
    screenRef = useRef(screen),
    menuRef = useRef(0),
    hudAt = useRef(0),
    finishing = useRef(false),
    rangeRef = useRef(range),
    loopRef = useRef(loopOn),
    speedRef = useRef(speed),
    highwayRef = useRef(highway),
    latencyRef = useRef(savedLatency);
  screenRef.current = screen;
  menuRef.current = menu;
  rangeRef.current = range;
  loopRef.current = loopOn;
  speedRef.current = speed;
  highwayRef.current = highway;
  latencyRef.current = savedLatency;

  const context = () => ctx.current ?? (ctx.current = new AudioContext({ latencyHint: "interactive" }));
  const recorder = () => rec.current ?? (rec.current = new Recorder(context()));

  const source = sources.find((s) => s.id === sourceId) ?? sources[0];

  function songTime() {
    const c = ctx.current;
    if (!c) return range.start;
    const { context: t0, song: s0, speed: sp, loop } = clock.current;
    let t = s0 + Math.max(0, c.currentTime - t0) * sp;
    if (loop && t > loop.end) t = loop.start + ((t - loop.start) % (loop.end - loop.start));
    return t;
  }

  function stopAudio() {
    try {
      sourceNode.current?.stop();
    } catch {}
    sourceNode.current = null;
  }

  function finish(until: number) {
    if (finishing.current) return;
    finishing.current = true;
    stopAudio();
    listen.current?.monitor(null);
    const span = rangeRef.current;
    const scored = scoreOnsets(
      highwayRef.current.filter((n) => n.time >= span.start - 0.01 && n.time < span.end + 0.01),
      onsets.current,
      until + 0.2,
    );
    judged.current = scored;
    setSummary(scored);
    setScreen("summary");
    const first = bars.find((b) => b.time >= span.start - 1e-3)?.number ?? fromBar;
    const last = [...bars].reverse().find((b) => b.time < span.end - 1e-3)?.number ?? toBar;
    onFinished(scored, speedRef.current, first, last);
  }

  async function startPlay() {
    if (!source) return;
    setError("");
    setPreparing(true);
    onsets.current = [];
    judged.current = null;
    finishing.current = false;
    try {
      const c = context();
      await c.resume();
      const live = listen.current ?? new LiveListen(c);
      await live.open();
      live.monitor(monitorSound, 0.8);
      listen.current = live;
      const span = rangeRef.current;
      const sp = speedRef.current;
      const looping = loopRef.current;
      const buffer = await source.render(span.start, span.end, sp);
      stopAudio();
      const node = c.createBufferSource();
      node.buffer = buffer;
      node.loop = looping;
      node.connect(c.destination);
      let when = c.currentTime + 0.08;
      if (looping && smartRef.current.on && smartRef.current.countIn) {
        setCounting(4);
        const beat = 60 / Math.max(1, bpm) / Math.max(0.25, sp);
        for (let i = 0; i < 4; i++) window.setTimeout(() => setCounting(4 - i), i * beat * 1000);
        window.setTimeout(() => setCounting(0), 4 * beat * 1000);
        when = scheduleCountIn(c, bpm, sp, when);
      }
      node.start(when);
      node.onended = () => {
        if (sourceNode.current === node && screenRef.current === "playing" && !loopRef.current) finish(span.end);
      };
      sourceNode.current = node;
      clock.current = { context: when, song: span.start, speed: sp, loop: looping ? span : null };
      setScreen("playing");
    } catch (e) {
      setError(captureError(e) || (e instanceof Error ? e.message : String(e)));
    } finally {
      setPreparing(false);
    }
  }

  function pause() {
    if (screenRef.current !== "playing") return;
    stopAudio();
    setScreen("paused");
  }

  function resume() {
    startPlay();
  }

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape") {
        if (screenRef.current === "playing" || screenRef.current === "paused") pause();
        else onClose();
      }
      if (e.key === " " || e.key === "Enter") {
        e.preventDefault();
        if (screenRef.current === "ready") startPlay();
        else if (screenRef.current === "playing") pause();
        else if (screenRef.current === "paused") resume();
        else if (screenRef.current === "summary") onClose();
      }
      if (screenRef.current === "ready" || screenRef.current === "paused") {
        if (e.key === "l" || e.key === "L") setLoopOn((v) => !v);
        if (e.key === "[") {
          setFromBar((n) => Math.max(1, n - 1));
          setLoopOn(true);
        }
        if (e.key === "]") {
          setToBar((n) => n + 1);
          setLoopOn(true);
        }
      }
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, []);

  useEffect(() => {
    const draw = () => {
      const canvasEl = canvas.current;
      const pad = readPad();
      const edges = padEdges(pad, padPrev.current);
      padPrev.current = pad;
      handlePad(edges);

      if (screenRef.current === "playing" && listen.current) {
        const delay = latencyRef.current?.ok
          ? latencyRef.current.ms / 1000
          : (context().outputLatency || 0) + (context().baseLatency || 0);
        const reading = listen.current.read(Math.max(25, 440 * 2 ** ((midiMin - 72) / 12)), 1500);
        const now = songTime();
        if (reading.onset) {
          const midi = reading.pitch ? midiFromHz(reading.pitch.hz) : null;
          onsets.current.push({
            time: compensateLatency(now, delay),
            midi,
            clarity: reading.pitch?.clarity ?? 0,
          });
        }
        const span = rangeRef.current;
        const expected = soundingAt(highwayRef.current, now).map((n) => n.midi);
        const fb = liveFeedback(reading.pitch, expected);
        const scored = scoreOnsets(
          highwayRef.current.filter((n) => n.time >= span.start - 0.01 && n.time < span.end + 0.01),
          onsets.current,
          now,
        );
        judged.current = scored;
        const label =
          fb.status === "right"
            ? "RIGHT"
            : fb.status === "wrong"
              ? "WRONG"
              : fb.status === "uncertain"
                ? "UNCERTAIN"
                : "";
        if (performance.now() - hudAt.current > 80) {
          hudAt.current = performance.now();
          setHud({
            score: scored.hits + scored.early + scored.late,
            streak: scored.streak,
            percent: scored.percent,
            feedback: label,
            now: expected.length ? expected.map(noteName).join(" ") : "",
          });
        }
        if (!loopRef.current && now >= span.end - 0.02) finish(span.end);
        if (loopRef.current && lastSong.current > span.start + 0.15 && now < lastSong.current - 0.12 && !passLock.current) {
          passLock.current = true;
          const scored = scoreOnsets(
            highwayRef.current.filter((n) => n.time >= span.start - 0.01 && n.time < span.end + 0.01),
            onsets.current,
            span.end + 0.2,
          );
          onsets.current = [];
          judged.current = scored;
          if (smartRef.current.on) {
            const from = fromBarRef.current,
              to = toBarRef.current,
              key = songKeyRef.current;
            const prev = (key && loadLoopProgress(key, from, to)) || emptyProgress(from, to, speedRef.current);
            const judgedPass = judgePass(smartRef.current, { ...prev, from, to, speed: speedRef.current }, scored.percent);
            if (key) saveLoopProgress(key, judgedPass.progress);
            setSmartStatus(judgedPass.status);
            if (judgedPass.speed !== speedRef.current) {
              speedRef.current = judgedPass.speed;
              setSpeed(judgedPass.speed);
              stopAudio();
              window.setTimeout(() => {
                passLock.current = false;
                startPlay();
              }, 40);
            } else {
              window.setTimeout(() => {
                passLock.current = false;
              }, 200);
            }
          } else {
            window.setTimeout(() => {
              passLock.current = false;
            }, 200);
          }
        }
        lastSong.current = now;
      }

      if (canvasEl)
        paint(
          canvasEl,
          highwayRef.current,
          screenRef.current === "playing" || screenRef.current === "paused" ? songTime() : rangeRef.current.start,
          openStrings.length,
          judged.current,
        );
      raf.current = requestAnimationFrame(draw);
    };
    raf.current = requestAnimationFrame(draw);
    return () => cancelAnimationFrame(raf.current);
  }, [highway, openStrings.length, range.start, range.end, loopOn, savedLatency, midiMin]);

  function handlePad(edges: PadAction[]) {
    for (const action of edges) {
      if (action === "pause") {
        if (screenRef.current === "playing") pause();
        else if (screenRef.current === "paused") resume();
      } else if (action === "back") {
        if (screenRef.current === "ready" || screenRef.current === "summary") onClose();
        else {
          stopAudio();
          setScreen("ready");
        }
      } else if (action === "select") {
        if (screenRef.current === "ready") startPlay();
        else if (screenRef.current === "paused") resume();
        else if (screenRef.current === "summary") onClose();
        else if (screenRef.current === "playing") pause();
      } else if (screenRef.current === "ready") {
        if (action === "down") setMenu((m) => Math.min(7, m + 1));
        if (action === "up") setMenu((m) => Math.max(0, m - 1));
        if (action === "left" || action === "right") nudgeMenu(action === "right" ? 1 : -1);
      }
    }
  }

  function nudgeMenu(dir: number) {
    const i = menuRef.current;
    if (i === 0 && sources.length) {
      const at = Math.max(0, sources.findIndex((s) => s.id === sourceId));
      setSourceId(sources[(at + dir + sources.length) % sources.length].id);
    } else if (i === 1) {
      const at = SPEEDS.indexOf(speed);
      setSpeed(SPEEDS[Math.max(0, Math.min(SPEEDS.length - 1, (at < 0 ? 0 : at) - dir))] ?? speed);
    } else if (i === 2) setLoopOn((v) => !v);
    else if (i === 3) {
      setFromBar((n) => Math.max(1, Math.min(bars.length || 1, n + dir)));
      setLoopOn(true);
    } else if (i === 4) {
      setToBar((n) => Math.max(fromBar, Math.min(bars.length || 1, n + dir)));
      setLoopOn(true);
    } else if (i === 5) setSmart((s) => ({ ...s, on: !s.on }));
  }

  useEffect(
    () => () => {
      stopAudio();
      listen.current?.close();
      rec.current?.release();
      ctx.current?.close().catch(() => {});
    },
    [],
  );

  async function companionCommand(cmd: CompanionCommand) {
    if (cmd.op === "play" || cmd.op === "phoneRecordStart") {
      if (screenRef.current === "paused") resume();
      else if (screenRef.current !== "playing") await startPlay();
    } else if (cmd.op === "pause") pause();
    else if (cmd.op === "stop" || cmd.op === "phoneRecordStop") {
      stopAudio();
      setScreen("ready");
    } else if (cmd.op === "setSpeed" && cmd.speed) setSpeed(cmd.speed);
    else if (cmd.op === "setLoop") {
      setLoopOn(cmd.on !== false);
      if (cmd.fromBar) setFromBar(Math.max(1, cmd.fromBar));
      if (cmd.toBar) setToBar(Math.max(cmd.fromBar ?? fromBar, cmd.toBar));
    } else if (cmd.op === "setSmartLoop") {
      const on = cmd.on !== false;
      setSmart((s) => ({ ...s, on }));
      if (on) {
        setLoopOn(true);
        setSpeed(smart.start);
      }
    } else if (cmd.op === "selectSection" && cmd.fromBar && cmd.toBar) {
      setLoopOn(true);
      setFromBar(cmd.fromBar);
      setToBar(cmd.toBar);
    }
  }

  useHostAdapter(
    "playalong",
    {
      getState: () => ({
        surface: "playalong",
        title,
        playing: screen === "playing",
        recording: false,
        speed,
        loopOn,
        fromBar,
        toBar,
        barCount: bars.length,
        sections: [],
        canPlay: highway.length > 0 && !!source,
        canRecord: true,
        smartLoopOn: smart.on,
        phoneHint: "The TV shows the highway. Use this phone to start, pause, loop, change speed or turn the smart loop on. The gamepad still works.",
      }),
      command: companionCommand,
    },
    2,
  );

  const menuItems = ["Audio", "Speed", "Loop", "From", "To", "Smart loop", "Start", "Back"];

  return (
    <div className="play-along-stage" role="dialog" aria-label="Play along" aria-modal="true">
      <canvas ref={canvas} className="play-along-canvas" />
      <div className="play-along-hud">
        <div className="play-along-title">{title}</div>
        {counting > 0 && <div className="play-along-count">{counting}</div>}
      {screen === "playing" && (
          <div className="play-along-stats">
            <b>{hud.percent == null ? "—" : `${hud.percent}%`}</b>
            <span>Streak {hud.streak}</span>
            <span className={"live-flag flag-" + hud.feedback.toLowerCase()}>{hud.feedback || "PLAY"}</span>
            {hud.now && <span className="expected-now">{hud.now}</span>}
            {smart.on && <span>{smartStatus || `Smart loop ${Math.round(speed * 100)}%`}</span>}
          </div>
        )}
      </div>

      {screen === "ready" && (
        <div className="play-along-menu">
          <h2>Play along</h2>
          <p>Notes scroll toward the line. Hit each fret as it arrives. Controller: A select, B back, Start pause.</p>
          <label className={menu === 0 ? "chosen" : ""}>
            Audio
            <select value={source?.id ?? ""} onChange={(e) => setSourceId(e.target.value)}>
              {sources.map((s) => (
                <option key={s.id} value={s.id}>
                  {s.label}
                </option>
              ))}
            </select>
          </label>
          <label className={menu === 1 ? "chosen" : ""}>
            Speed
            <select value={speed} onChange={(e) => setSpeed(Number(e.target.value))}>
              {SPEEDS.map((v) => (
                <option key={v} value={v}>
                  {Math.round(v * 100)}%
                </option>
              ))}
            </select>
          </label>
          <label className={"consent " + (menu === 2 ? "chosen" : "")}>
            <input type="checkbox" checked={loopOn} onChange={(e) => setLoopOn(e.target.checked)} />
            <span>Loop bars</span>
            <input aria-label="Play-along loop from" type="number" min={1} max={bars.length || 1} value={fromBar} onChange={(e) => setFromBar(Math.max(1, Number(e.target.value)))} />
            <span>to</span>
            <input aria-label="Play-along loop to" type="number" min={fromBar} max={bars.length || 1} value={toBar} onChange={(e) => setToBar(Math.max(fromBar, Number(e.target.value)))} />
          </label>
          <BarStrip
            count={bars.length}
            from={fromBar}
            to={toBar}
            loopOn={loopOn}
            onRange={(from, to) => {
              setFromBar(from);
              setToBar(to);
              setLoopOn(true);
            }}
          />
          <label className={"consent " + (menu === 5 ? "chosen" : "")}>
            <input
              type="checkbox"
              checked={smart.on}
              onChange={(e) => {
                const on = e.target.checked;
                setSmart((s) => ({ ...s, on }));
                if (on) {
                  setLoopOn(true);
                  setSpeed(smart.start);
                }
              }}
            />
            <span>Smart loop: speed up after {smart.needed} clean passes, drop back after a miss</span>
          </label>
          {smartStatus && <p className="helper">{smartStatus}</p>}
          <p className="helper">
            {savedLatency?.ok
              ? `Using the ${savedLatency.ms} ms delay measured on this device.`
              : "Measure recording delay once so late notes are not blamed on the hardware."}
          </p>
          <LatencyCheck recorder={recorder} latency={savedLatency} onMeasured={(r) => { setSavedLatency(r); onLatency(r); }} />
          {error && <p className="error">{error}</p>}
          <div className="play-along-actions">
            <button className={"primary " + (menu === 6 ? "chosen" : "")} disabled={preparing || !highway.length || !source} onClick={startPlay}>
              {preparing ? "Preparing…" : "Start"}
            </button>
            <button className={menu === 7 ? "chosen" : ""} onClick={onClose}>
              Back
            </button>
          </div>
          {!highway.length && <p className="error">No playable notes on this chart for the current tuning.</p>}
          <ol className="pad-hint">
            {menuItems.map((item, i) => (
              <li key={item} className={menu === i ? "chosen" : ""}>
                {item}
              </li>
            ))}
          </ol>
        </div>
      )}

      {screen === "paused" && (
        <div className="play-along-menu">
          <h2>Paused</h2>
          <div className="play-along-actions">
            <button className="primary" onClick={resume}>
              Resume
            </button>
            <button
              onClick={() => {
                stopAudio();
                setScreen("ready");
              }}
            >
              Back
            </button>
          </div>
        </div>
      )}

      {screen === "summary" && summary && (
        <div className="play-along-menu summary">
          <h2>Song complete</h2>
          <p className="summary-percent">{summary.percent == null ? "—" : `${summary.percent}%`}</p>
          <ul>
            <li>Hits {summary.hits}</li>
            <li>Early {summary.early}</li>
            <li>Late {summary.late}</li>
            <li>Missed {summary.misses}</li>
            <li>Uncertain {summary.uncertain}</li>
            <li>Best streak {summary.maxStreak}</li>
          </ul>
          <p className="helper">Uncertain detections are left out of the percentage. This run is saved with your other progress on this song.</p>
          {smartStatus && <p>{smartStatus}</p>}
          <button className="primary" onClick={onClose}>
            Done
          </button>
        </div>
      )}
    </div>
  );
}

function paint(
  canvas: HTMLCanvasElement,
  notes: HighwayNote[],
  now: number,
  strings: number,
  scored: ScoreSummary | null,
) {
  const dpr = Math.max(1, window.devicePixelRatio || 1);
  const w = canvas.clientWidth,
    h = canvas.clientHeight;
  if (canvas.width !== Math.floor(w * dpr) || canvas.height !== Math.floor(h * dpr)) {
    canvas.width = Math.floor(w * dpr);
    canvas.height = Math.floor(h * dpr);
  }
  const g = canvas.getContext("2d");
  if (!g) return;
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.fillStyle = "#05070c";
  g.fillRect(0, 0, w, h);

  const lanes = Math.max(1, strings);
  const top = h * 0.16,
    bottom = h * 0.9,
    laneH = (bottom - top) / lanes,
    hitX = w * 0.18,
    right = w * 0.96;
  const byId = new Map(scored?.results.map((r) => [r.id, r.kind]) ?? []);

  for (let s = 1; s <= lanes; s++) {
    const y = top + (s - 0.5) * laneH;
    g.strokeStyle = LANE_COLOURS[(s - 1) % LANE_COLOURS.length];
    g.globalAlpha = 0.35;
    g.lineWidth = Math.max(3, laneH * 0.08);
    g.beginPath();
    g.moveTo(hitX, y);
    g.lineTo(right, y);
    g.stroke();
    g.globalAlpha = 1;
    g.fillStyle = LANE_COLOURS[(s - 1) % LANE_COLOURS.length];
    g.font = `700 ${Math.round(laneH * 0.38)}px sans-serif`;
    g.textAlign = "right";
    g.fillText(String(s), hitX - 18, y + laneH * 0.12);
  }

  g.strokeStyle = "#ffffff";
  g.lineWidth = 6;
  g.beginPath();
  g.moveTo(hitX, top - 8);
  g.lineTo(hitX, bottom + 8);
  g.stroke();

  const groups = new Map<number, HighwayNote[]>();
  for (const n of notes) {
    const x = hitX + highwayX(n.time, now, LOOK_AHEAD) * (right - hitX);
    if (x < hitX - 80 || x > right + 40) continue;
    groups.set(n.group, [...(groups.get(n.group) ?? []), n]);
    const y = top + (n.string - 0.5) * laneH;
    const kind = byId.get(n.id);
    const size = Math.max(28, laneH * 0.62);
    g.fillStyle =
      kind === "hit" || kind === "early" || kind === "late"
        ? "#7CFF6B"
        : kind === "miss"
          ? "#ff4d4d"
          : kind === "uncertain"
            ? "#f0c14a"
            : LANE_COLOURS[(n.string - 1) % LANE_COLOURS.length];
    g.beginPath();
    g.roundRect(x - size / 2, y - size / 2, size, size, 8);
    g.fill();
    g.fillStyle = "#081018";
    g.font = `800 ${Math.round(size * 0.55)}px sans-serif`;
    g.textAlign = "center";
    g.textBaseline = "middle";
    g.fillText(String(n.fret), x, y + 1);
  }
  g.strokeStyle = "#ffffff";
  g.lineWidth = 4;
  for (const chord of groups.values()) {
    if (chord.length < 2) continue;
    const x = hitX + highwayX(chord[0].time, now, LOOK_AHEAD) * (right - hitX);
    const ys = chord.map((n) => top + (n.string - 0.5) * laneH);
    g.beginPath();
    g.moveTo(x, Math.min(...ys));
    g.lineTo(x, Math.max(...ys));
    g.stroke();
  }
}
