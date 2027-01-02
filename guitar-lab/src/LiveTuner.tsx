import { useEffect, useRef, useState } from "react";
import { note } from "./analysis";
import { captureError } from "./audioInputs";
import { instruments, resolveInstrument, type InstrumentSettings } from "./instruments";
import { LiveListen } from "./liveListen";
import { liveFeedback } from "./playAlongLogic";
import { tunerStatus, tuningReading } from "./tuner";

const NOTE_NAMES = ["Chromatic (nearest note)", "Open strings of this tuning"];

/**
 * Always-on chromatic / open-string tuner, plus optional live right/wrong feedback against
 * notes that should be sounding. Low-confidence readings are labelled uncertain.
 */
export default function LiveTuner({
  settings,
  expectedMidi = [],
  compact = false,
}: {
  settings: InstrumentSettings;
  expectedMidi?: number[];
  compact?: boolean;
}) {
  const profile = resolveInstrument(settings);
  const [on, setOn] = useState(false),
    [mode, setMode] = useState<"chromatic" | "strings">(profile.openStrings.length ? "strings" : "chromatic"),
    [tuning, setTuning] = useState(settings.tuning),
    [error, setError] = useState(""),
    [reading, setReading] = useState<{
      label: string;
      status: string;
      cents: number | null;
      hz: number | null;
      feedback: string;
    } | null>(null);
  const ctx = useRef<AudioContext | null>(null),
    listen = useRef<LiveListen | null>(null),
    raf = useRef(0),
    expected = useRef(expectedMidi);
  expected.current = expectedMidi;

  const tunings = instruments.find((p) => p.id === settings.instrument)?.tunings ?? {};
  const open =
    tunings[tuning]?.map((m) => m + settings.capo) ?? profile.openStrings;

  useEffect(() => {
    setTuning(settings.tuning);
  }, [settings.tuning, settings.instrument]);

  useEffect(() => {
    if (!on) {
      cancelAnimationFrame(raf.current);
      listen.current?.close();
      listen.current = null;
      setReading(null);
      return;
    }
    let alive = true;
    (async () => {
      try {
        const context = ctx.current ?? (ctx.current = new AudioContext({ latencyHint: "interactive" }));
        await context.resume();
        const live = new LiveListen(context);
        await live.open();
        if (!alive) {
          live.close();
          return;
        }
        listen.current = live;
        setError("");
        const tick = () => {
          if (!alive || !listen.current) return;
          const minHz = Math.max(20, 440 * 2 ** ((profile.midi_min - 72) / 12));
          const sample = listen.current.read(minHz, 1500);
          const pitch = sample.pitch;
          const targets = mode === "strings" ? open : [];
          const tuned = pitch ? tuningReading(pitch.hz, targets, null, settings.referenceCents ?? 0) : null;
          const status = tunerStatus(pitch, tuned?.cents ?? null);
          const fb = liveFeedback(pitch, expected.current, settings.referenceCents ?? 0);
          const name = tuned ? note(tuned.target) : "—";
          const label =
            status === "silent"
              ? "Play a clear single note"
              : status === "uncertain"
                ? `${name} · uncertain — play one clean note`
                : status === "in-tune"
                  ? `${name} · in tune`
                  : `${name} · ${status} ${tuned ? `${tuned.cents >= 0 ? "+" : ""}${tuned.cents.toFixed(0)} cents` : ""}`;
          const feedback =
            !expected.current.length
              ? ""
              : fb.status === "right"
                ? `Right note (${note(fb.midi ?? expected.current[0])})`
                : fb.status === "wrong"
                  ? `Heard ${fb.midi != null ? note(fb.midi) : "another pitch"}, expected ${expected.current.map(note).join(" ")}`
                  : "Uncertain — not scored as wrong";
          setReading({
            label,
            status,
            cents: tuned?.cents ?? null,
            hz: pitch?.hz ?? null,
            feedback,
          });
          raf.current = requestAnimationFrame(tick);
        };
        tick();
      } catch (e) {
        if (alive) setError(captureError(e));
      }
    })();
    return () => {
      alive = false;
      cancelAnimationFrame(raf.current);
      listen.current?.close();
      listen.current = null;
    };
  }, [on, mode, tuning, settings.capo, settings.instrument, settings.referenceCents, profile.midi_min, open.join(",")]);

  const cents = reading?.cents ?? 0;
  const needle = Math.max(-50, Math.min(50, cents));
  return (
    <section className={"live-tuner-panel" + (compact ? " compact" : "")} aria-label="Live tuner">
      <div className="live-tuner-head">
        <h3>Live tuner</h3>
        <label className="consent">
          <input id="live-tuner-on" type="checkbox" checked={on} onChange={(e) => setOn(e.target.checked)} />
          <span>Listen</span>
        </label>
      </div>
      <p className="helper">
        Chromatic or open-string tuning through your microphone or amp. A weak or noisy reading is shown as uncertain, not as out of tune.
      </p>
      <div className="live-tuner-controls">
        <label>
          Mode
          <select aria-label="Tuner mode" value={mode} onChange={(e) => setMode(e.target.value as "chromatic" | "strings")}>
            <option value="chromatic">{NOTE_NAMES[0]}</option>
            {profile.openStrings.length > 0 && <option value="strings">{NOTE_NAMES[1]}</option>}
          </select>
        </label>
        {Object.keys(tunings).length > 0 && (
          <label>
            Tuning
            <select aria-label="Tuner tuning" value={tuning} onChange={(e) => setTuning(e.target.value)}>
              {Object.keys(tunings).map((id) => (
                <option key={id} value={id}>
                  {id.replace(/_/g, " ")}
                </option>
              ))}
            </select>
          </label>
        )}
      </div>
      {error && <p className="error" role="alert">{error}</p>}
      <div className={"tuner-dial status-" + (reading?.status ?? "silent")} role="status">
        <div className="tuner-note">{reading?.label ?? (on ? "Listening…" : "Turn Listen on, then play one string.")}</div>
        <div className="tuner-meter" aria-hidden="true">
          <i style={{ left: `${50 + needle}%` }} />
        </div>
        {reading?.hz != null && <small>{reading.hz.toFixed(1)} Hz</small>}
        {reading?.feedback && <p className="tuner-feedback">{reading.feedback}</p>}
      </div>
    </section>
  );
}
