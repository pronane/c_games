// #831 per-sport tactical-model acceptance registry (TS mirror of
// shared/sports_core/ai_acceptance.c). The single source of truth is
// shared/sports_core/models/acceptance.json; this parses the same fixed
// schema. Fails closed: no decision / rejected sport -> no ML mode, rule
// stays the shipped default.

export interface AcceptanceDecision {
  sport: string;
  decision: string;          // "accept" | "accept-conservative" | "reject"
  model: string | null;      // model file name, null = none accepted
  modes: string[];           // allowed modes without an explicit override
  why: string;
}

export function parseAcceptance(json: string): AcceptanceDecision[] {
  const doc = JSON.parse(json) as { decisions?: AcceptanceDecision[] };
  return (doc.decisions || []).map((d) => ({
    sport: String(d.sport),
    decision: String(d.decision),
    model: d.model == null ? null : String(d.model),
    modes: Array.isArray(d.modes) ? d.modes.map(String) : [],
    why: String(d.why || ''),
  }));
}

export function acceptanceFor(decs: AcceptanceDecision[], sport: string): AcceptanceDecision | null {
  return decs.find((d) => d.sport === sport) || null;
}

/** Is `mode` allowed for this decision without an explicit model override?
 *  Rule is always allowed; an ML mode needs an accepted model that lists it. */
export function modeAllowed(d: AcceptanceDecision | null, mode: 'rule' | 'learned' | 'hybrid'): boolean {
  if (mode === 'rule') return true;
  return !!d && d.model != null && d.modes.indexOf(mode) >= 0;
}
