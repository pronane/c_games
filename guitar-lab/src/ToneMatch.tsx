import type { ToneMatchResult, ToneCompareResult } from "./songApi";

function pct(v: number | undefined) {
  if (v == null || !Number.isFinite(v)) return "";
  return `${Math.round(v * 100)}%`;
}

function statusText(status: string | undefined) {
  if (!status || status === "not sure") return "not sure";
  return status;
}

/** Song guitar tone, starting amp knobs, and optional take comparison. */
export default function ToneMatch({
  match,
  compare,
  comparing,
  onCompare,
  canCompare,
  heardNote,
}: {
  match?: ToneMatchResult | null;
  compare?: ToneCompareResult | null;
  comparing?: boolean;
  onCompare?: () => void;
  canCompare?: boolean;
  heardNote?: string;
}) {
  if (!match || match.error) {
    return match?.error ? <p className="helper">Tone match could not be estimated.</p> : null;
  }
  const knobs = match.settings?.knobs;
  return (
    <div className="tone-match" aria-label="Tone match">
      <h3 className="section-title">How to get this guitar sound</h3>
      <p className="helper">
        Estimated from the separated guitar. Each line has a confidence; weak evidence is marked not sure.
        Check by ear. This does not change the notes or the tab.
      </p>
      <dl className="tone-match-grid">
        <div>
          <dt>Gain</dt>
          <dd>
            <b>{statusText(match.gain?.label)}</b>
            {match.gain?.lean && match.gain.label === "not sure" ? ` (closest guess: ${match.gain.lean})` : ""}
            {match.gain?.confidence != null ? ` · ${pct(match.gain.confidence)}` : ""}
            {match.gain?.detail && <small>{match.gain.detail}</small>}
          </dd>
        </div>
        <div>
          <dt>EQ tilt</dt>
          <dd>
            <b>{statusText(match.eq?.label)}</b>
            {match.eq?.confidence != null ? ` · ${pct(match.eq.confidence)}` : ""}
            {match.eq?.detail && <small>{match.eq.detail}</small>}
          </dd>
        </div>
      </dl>
      <ul className="tone-match-fx">
        {(["reverb", "delay", "chorus", "wah", "fuzz"] as const).map((name) => {
          const fx = match.effects?.[name];
          if (!fx) return null;
          return (
            <li key={name}>
              <b>{name === "fuzz" ? "fuzz / distortion" : name === "chorus" ? "chorus / modulation" : name}</b>
              {": "}
              {statusText(fx.status)}
              {fx.confidence != null ? ` · ${pct(fx.confidence)}` : ""}
              {fx.lag_s != null ? ` · about ${Math.round(fx.lag_s * 1000)} ms` : ""}
              {fx.detail && <small>{fx.detail}</small>}
            </li>
          );
        })}
      </ul>
      {knobs && (
        <div className="tone-match-knobs">
          <p className="helper">{match.settings?.scale}</p>
          <ul>
            {(["gain", "bass", "mid", "treble", "presence", "reverb", "delay"] as const).map((k) => (
              <li key={k}>
                <span>{k}</span> <b>{knobs[k]}</b>
              </li>
            ))}
          </ul>
        </div>
      )}
      {match.nam?.detail && (
        <p className="helper">
          {match.nam.detail} {match.nam.licence_note}
        </p>
      )}
      {canCompare && onCompare && (
        <div className="presets">
          <button disabled={comparing} onClick={onCompare}>
            {comparing ? "Comparing tone…" : "Compare my tone with the song"}
          </button>
        </div>
      )}
      {heardNote && <p className="helper">{heardNote}</p>}
      {compare && (
        <p className="notice-strong" role="status">
          {compare.summary}
          {compare.note ? ` ${compare.note}` : ""}
        </p>
      )}
    </div>
  );
}
