import { selectBars } from "./smartLoop";

/** Click a bar to loop it; Shift-click another bar to stretch the range. */
export default function BarStrip({
  count,
  from,
  to,
  loopOn,
  disabled,
  onRange,
}: {
  count: number;
  from: number;
  to: number;
  loopOn: boolean;
  disabled?: boolean;
  onRange: (from: number, to: number) => void;
}) {
  if (count < 1) return null;
  const bars = Array.from({ length: count }, (_, i) => i + 1);
  return (
    <div className="bar-strip" role="listbox" aria-label="Select bars to loop">
      <small>Bars — click to loop, Shift-click to stretch</small>
      <div className="bar-strip-row">
        {bars.map((n) => {
          const on = loopOn && n >= from && n <= to;
          return (
            <button
              key={n}
              type="button"
              role="option"
              aria-selected={on}
              className={on ? "on" : ""}
              disabled={disabled}
              onClick={(e) => {
                const next = selectBars({ from, to }, n, e.shiftKey || (loopOn && from === to));
                onRange(next.from, next.to);
              }}
            >
              {n}
            </button>
          );
        })}
      </div>
    </div>
  );
}
