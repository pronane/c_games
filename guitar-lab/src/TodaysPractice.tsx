import { useEffect, useState } from "react";
import { todaysPractice, type PracticePlan } from "./coach";
import CoachPlan from "./CoachPlan";

/** Home / TV menu entry: the latest next-session plan, if any takes exist. */
export default function TodaysPractice({ refresh = 0 }: { refresh?: number }) {
  const [plan, setPlan] = useState<PracticePlan | null>(null);
  useEffect(() => {
    const load = () => setPlan(todaysPractice());
    load();
    window.addEventListener("focus", load);
    window.addEventListener("guitar-lab-coach", load);
    return () => {
      window.removeEventListener("focus", load);
      window.removeEventListener("guitar-lab-coach", load);
    };
  }, [refresh]);
  return (
    <section className="todays-practice" aria-labelledby="todays-practice-title">
      <h2 id="todays-practice-title">Today's practice</h2>
      {plan ? (
        <>
          <p className="helper">{plan.title}</p>
          <CoachPlan plan={plan} />
        </>
      ) : (
        <p className="helper">Record a take on a song or tab and a short plan for the next session will show up here.</p>
      )}
    </section>
  );
}
