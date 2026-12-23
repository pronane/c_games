import type { SmartLoop } from "./smartLoop";

const pc = (v: number) => `${Math.round(v * 100)}%`;

/** Count-in loop with auto speed-up after N clean takes. */
export default function SmartLoopControls({
  loop,
  onChange,
  status,
  disabled,
}: {
  loop: SmartLoop;
  onChange: (next: SmartLoop) => void;
  status: string;
  disabled?: boolean;
}) {
  const select = (
    id: string,
    label: string,
    value: number,
    options: number[],
    fmt: (v: number) => string,
    key: keyof SmartLoop,
  ) => (
    <label className="speed">
      {label}
      <select
        id={id}
        value={value}
        disabled={disabled || !loop.on}
        onChange={(e) => onChange({ ...loop, [key]: Number(e.target.value) })}
      >
        {options.map((v) => (
          <option key={v} value={v}>
            {fmt(v)}
          </option>
        ))}
      </select>
    </label>
  );
  return (
    <div className="guitar-sound trainer smart-loop" aria-label="Smart practice loop">
      <label className="speed">
        <input
          id="smart-loop-on"
          type="checkbox"
          checked={loop.on}
          disabled={disabled}
          onChange={(e) => onChange({ ...loop, on: e.target.checked })}
        />
        <b>Smart loop</b>
      </label>
      {select("smart-loop-start", "Start at", loop.start, [0.5, 0.55, 0.6, 0.65, 0.7, 0.75, 0.8], pc, "start")}
      {select("smart-loop-step", "Step", loop.step, [0.05, 0.1], (v) => `+${Math.round(v * 100)}%`, "step")}
      {select("smart-loop-needed", "after", loop.needed, [1, 2, 3, 4], (v) => `${v} clean pass${v === 1 ? "" : "es"}`, "needed")}
      {select("smart-loop-pass", "when you score", loop.pass, [70, 75, 80, 85, 90, 95], (v) => `${v}%+`, "pass")}
      <label className="speed">
        <input
          id="smart-loop-count"
          type="checkbox"
          checked={loop.countIn}
          disabled={disabled || !loop.on}
          onChange={(e) => onChange({ ...loop, countIn: e.target.checked })}
        />
        Count-in
      </label>
      <small className="helper">
        {loop.on
          ? status ||
            "Loop a bar range. Each take is judged by the usual comparison. After the chosen clean passes the tempo rises; a miss drops it back, up to 100%."
          : "Pick bars on the tab, notation or highway, loop them with a count-in, and speed up only after clean passes."}
      </small>
    </div>
  );
}
