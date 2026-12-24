import type { PracticePlan } from "./coach";

/** Next-session plan from this song's take history. */
export default function CoachPlan({
  plan,
  onLoop,
}: {
  plan: PracticePlan | null;
  onLoop?: (from: number, to: number, speed: number, grade?: PracticePlan["steps"][0]["grade"]) => void;
}) {
  if (!plan) return null;
  return (
    <div className="coach-plan" aria-label="Next session practice plan">
      <h4>Next session</h4>
      <p>{plan.summary}</p>
      {plan.patterns.length > 0 && (
        <ul className="coach-patterns">
          {plan.patterns.slice(0, 4).map((p) => (
            <li key={p.kind + p.bars.join("-")}>{p.text}</li>
          ))}
        </ul>
      )}
      {plan.steps.length > 0 && (
        <ol>
          {plan.steps.map((s, i) => (
            <li key={i}>
              Loop bars {s.bars[0]}–{s.bars[1]} at {Math.round(s.speed * 100)}%
              {s.grade ? ` on the ${s.grade} version` : ""}. {s.drill}{" "}
              {onLoop && (
                <button className="link-button" onClick={() => onLoop(s.bars[0], s.bars[1], s.speed, s.grade)}>
                  Practise this
                </button>
              )}
            </li>
          ))}
        </ol>
      )}
      <p className="helper">From your own takes, kept in this browser. Diagnostic estimates, not a teacher's mark.</p>
    </div>
  );
}
