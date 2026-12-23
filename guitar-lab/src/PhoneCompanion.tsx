import { useEffect, useRef, useState } from "react";
import { Mic, Pause, Play, Square } from "lucide-react";
import {
  EMPTY_STATE,
  SPEEDS,
  asState,
  command,
  micBlockedReason,
  normalizeCode,
  parseCompanionMessage,
  validCode,
  wsUrl,
  type CompanionState,
} from "./companion";
import { encodeWav } from "./engineApi";

/** Phone page: pair with the TV, drive playback, record a take and send it. */
export default function PhoneCompanion() {
  const params = new URLSearchParams(window.location.search);
  const [code, setCode] = useState(normalizeCode(params.get("code") || ""));
  const [joined, setJoined] = useState(false);
  const [host, setHost] = useState(false);
  const [error, setError] = useState("");
  const [state, setState] = useState<CompanionState>(EMPTY_STATE);
  const [recording, setRecording] = useState(false);
  const [sending, setSending] = useState(false);
  const [level, setLevel] = useState(0);
  const ws = useRef<WebSocket | null>(null);
  const rec = useRef<MediaRecorder | null>(null);
  const chunks = useRef<Blob[]>([]);
  const stream = useRef<MediaStream | null>(null);
  const meter = useRef<number>(0);
  const audioCtx = useRef<AudioContext | null>(null);

  const secure = window.isSecureContext;
  const micReason = micBlockedReason(secure, !!navigator.mediaDevices?.getUserMedia);

  useEffect(() => {
    if (validCode(code) && params.get("code")) join(code);
    return () => {
      ws.current?.close();
      stopMeter();
      stream.current?.getTracks().forEach((t) => t.stop());
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  function send(payload: object) {
    if (ws.current?.readyState === WebSocket.OPEN) ws.current.send(JSON.stringify(payload));
  }

  function join(next = code) {
    const clean = normalizeCode(next);
    setCode(clean);
    setError("");
    if (!validCode(clean)) {
      setError("Enter the 6-character code from the TV.");
      return;
    }
    ws.current?.close();
    const socket = new WebSocket(wsUrl(window.location.origin, clean, "phone"));
    socket.binaryType = "arraybuffer";
    ws.current = socket;
    socket.onopen = () => setJoined(true);
    socket.onmessage = (event) => {
      if (typeof event.data !== "string") return;
      const msg = parseCompanionMessage(event.data);
      if (!msg) return;
      if (msg.type === "hello") setHost(!!msg.host);
      if (msg.type === "host") setHost(!!msg.connected);
      if (msg.type === "state") setState(asState(msg));
      if (msg.type === "error") setError(String(msg.error || "Companion error"));
    };
    socket.onclose = () => {
      setJoined(false);
      setHost(false);
    };
  }

  function stopMeter() {
    cancelAnimationFrame(meter.current);
    audioCtx.current?.close().catch(() => {});
    audioCtx.current = null;
  }

  async function startRecord() {
    setError("");
    if (micReason) {
      setError(micReason);
      return;
    }
    try {
      const media = await navigator.mediaDevices.getUserMedia({
        audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false },
        video: false,
      });
      stream.current = media;
      const ctx = new AudioContext();
      audioCtx.current = ctx;
      const source = ctx.createMediaStreamSource(media);
      const analyser = ctx.createAnalyser();
      analyser.fftSize = 512;
      source.connect(analyser);
      const data = new Uint8Array(analyser.fftSize);
      const tick = () => {
        analyser.getByteTimeDomainData(data);
        let peak = 0;
        for (const v of data) peak = Math.max(peak, Math.abs(v - 128) / 128);
        setLevel(peak);
        meter.current = requestAnimationFrame(tick);
      };
      tick();
      const mime = MediaRecorder.isTypeSupported("audio/webm;codecs=opus")
        ? "audio/webm;codecs=opus"
        : MediaRecorder.isTypeSupported("audio/mp4")
          ? "audio/mp4"
          : "";
      const recorder = mime ? new MediaRecorder(media, { mimeType: mime }) : new MediaRecorder(media);
      chunks.current = [];
      recorder.ondataavailable = (e) => {
        if (e.data.size) chunks.current.push(e.data);
      };
      rec.current = recorder;
      recorder.start(250);
      setRecording(true);
      send(command("phoneRecordStart"));
    } catch (e) {
      setError(e instanceof Error ? e.message : "Could not open the microphone.");
    }
  }

  async function stopRecord() {
    const recorder = rec.current;
    if (!recorder) return;
    setRecording(false);
    send(command("phoneRecordStop"));
    const blob: Blob = await new Promise((resolve) => {
      recorder.onstop = () => resolve(new Blob(chunks.current, { type: recorder.mimeType || "audio/webm" }));
      recorder.stop();
    });
    stream.current?.getTracks().forEach((t) => t.stop());
    stream.current = null;
    stopMeter();
    setLevel(0);
    setSending(true);
    try {
      const wav = await blobToWav(blob);
      const bytes = await wav.arrayBuffer();
      send({
        type: "take-begin",
        mime: "audio/wav",
        size: bytes.byteLength,
        start: null,
        end: null,
        speed: state.speed,
        fromBar: state.fromBar,
        toBar: state.toBar,
        surface: state.surface,
      });
      const chunk = 64 * 1024;
      for (let i = 0; i < bytes.byteLength; i += chunk) {
        ws.current?.send(bytes.slice(i, i + chunk));
      }
      send({ type: "take-end" });
    } catch (e) {
      setError(e instanceof Error ? e.message : "Could not send the take.");
    } finally {
      setSending(false);
    }
  }

  return (
    <div className="phone-companion">
      <header className="phone-head">
        <strong>Guitar Lab</strong>
        <span>Phone companion</span>
      </header>
      {!joined ? (
        <section className="phone-card">
          <h1>Pair with the TV</h1>
          <p>On the TV, open Phone companion and enter the code, or scan the QR.</p>
          <label>
            Pairing code
            <input
              id="pair-code"
              inputMode="text"
              autoCapitalize="characters"
              autoCorrect="off"
              maxLength={6}
              value={code}
              onChange={(e) => setCode(normalizeCode(e.target.value))}
            />
          </label>
          <button className="primary" onClick={() => join()}>
            Connect
          </button>
        </section>
      ) : (
        <>
          <section className="phone-card">
            <p className="helper">{host ? "Connected to the TV." : "Waiting for the TV session…"}</p>
            <h1>{state.title || "Nothing loaded yet"}</h1>
            <p className="helper">
              {state.surface === "playalong" ? "Play-along highway" : state.surface === "tab" ? "Tab lesson" : state.surface === "song" ? "Song lesson" : "Studio"}
              {state.playing ? " · playing" : " · stopped"}
              {` · ${Math.round(state.speed * 100)}%`}
              {state.loopOn ? ` · loop bars ${state.fromBar}–${state.toBar}` : ""}
            </p>
            <p className="helper">{state.phoneHint}</p>
          </section>
          <section className="phone-card phone-transport">
            <button className="primary" disabled={!state.canPlay} onClick={() => send(command(state.playing ? "pause" : "play"))}>
              {state.playing ? <Pause size={22} /> : <Play size={22} />} {state.playing ? "Pause" : "Play"}
            </button>
            <button disabled={!state.canPlay} onClick={() => send(command("stop"))}>
              Stop
            </button>
            <label>
              Speed
              <select
                value={state.speed}
                onChange={(e) => send(command("setSpeed", { speed: Number(e.target.value) }))}
              >
                {SPEEDS.concat(state.speed).filter((v, i, a) => a.indexOf(v) === i).sort((a, b) => b - a).map((v) => (
                  <option key={v} value={v}>
                    {Math.round(v * 100)}%
                  </option>
                ))}
              </select>
            </label>
            <label className="consent">
              <input
                type="checkbox"
                checked={state.loopOn}
                onChange={(e) => send(command("setLoop", { on: e.target.checked, fromBar: state.fromBar, toBar: state.toBar }))}
              />
              Loop bars
            </label>
            <label className="consent">
              <input
                type="checkbox"
                checked={state.smartLoopOn}
                onChange={(e) => send(command("setSmartLoop", { on: e.target.checked }))}
              />
              Smart loop
            </label>
            <div className="phone-loop">
              <input
                aria-label="Loop from bar"
                type="number"
                min={1}
                max={state.barCount || 1}
                value={state.fromBar}
                onChange={(e) => send(command("setLoop", { on: true, fromBar: Number(e.target.value), toBar: state.toBar }))}
              />
              <span>to</span>
              <input
                aria-label="Loop to bar"
                type="number"
                min={state.fromBar}
                max={state.barCount || 1}
                value={state.toBar}
                onChange={(e) => send(command("setLoop", { on: true, fromBar: state.fromBar, toBar: Number(e.target.value) }))}
              />
            </div>
          </section>
          {state.sections.length > 0 && (
            <section className="phone-card">
              <h2>Sections</h2>
              <div className="phone-sections">
                {state.sections.map((s) => (
                  <button key={s.id} onClick={() => send(command("selectSection", { id: s.id, fromBar: s.fromBar, toBar: s.toBar }))}>
                    {s.label}
                    <small>
                      bars {s.fromBar}–{s.toBar}
                    </small>
                  </button>
                ))}
              </div>
            </section>
          )}
          <section className="phone-card">
            <h2>Record a take</h2>
            <p className="helper">The TV plays the current bars. Hold the phone near the guitar, then send the take to the PC for the usual check.</p>
            {micReason && <p className="notice-strong">{micReason}</p>}
            {!recording ? (
              <button className="primary" disabled={!state.canRecord || sending || !!micReason} onClick={startRecord}>
                <Mic size={20} /> {sending ? "Sending…" : "Record on this phone"}
              </button>
            ) : (
              <button className="primary recording" onClick={stopRecord}>
                <Square size={20} /> Stop and send
              </button>
            )}
            {recording && (
              <div className="phone-meter" aria-hidden="true">
                <i style={{ width: `${Math.round(level * 100)}%` }} />
              </div>
            )}
          </section>
        </>
      )}
      {error && (
        <p className="error" role="alert">
          {error}
        </p>
      )}
      <p className="helper phone-foot">
        <a href="/">Open the full studio on this phone</a>
      </p>
    </div>
  );
}

async function blobToWav(blob: Blob) {
  const ctx = new AudioContext();
  try {
    const decoded = await ctx.decodeAudioData(await blob.arrayBuffer());
    const mono = new Float32Array(decoded.length);
    for (let ch = 0; ch < decoded.numberOfChannels; ch++) {
      const data = decoded.getChannelData(ch);
      for (let i = 0; i < data.length; i++) mono[i] += data[i] / decoded.numberOfChannels;
    }
    return encodeWav([mono], decoded.sampleRate);
  } finally {
    await ctx.close().catch(() => {});
  }
}
