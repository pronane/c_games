/** Tick/pair observations are not unique opportunities or comparable denominators. */
export function summariseTackleFunnel(p) {
  if (!p) return { available: false, observation: 'missing telemetry' };
  const stages = ['protected', 'noCarrier', 'outOfRange', 'cooldown', 'buttonNotPressed', 'eligible', 'commitWait', 'attempt', 'miss', 'contact'];
  const valid = n => Number.isInteger(n) && n >= 0;
  if (!valid(p.heldTicks) || !valid(p.pressureTicks) || p.pressureTicks > p.heldTicks || stages.some(k => !valid(p.counts?.[k]))) throw new Error('Invalid tackle counters');
  const c = p.counts;
  if (c.miss + c.contact !== c.attempt) throw new Error('Unresolved tackle outcomes');
  const observation = !p.heldTicks ? 'no carrier-held observations' : c.attempt ? 'attempts observed' : !p.pressureTicks ? 'no defender within 5m during carrier-held observations' : !c.eligible ? 'pressure observed, no eligible defender observations' : 'eligibility observed, no committed attempt';
  return { available: true, observation, heldTicks: p.heldTicks, pressureTicks: p.pressureTicks,
    pressureFractionOfHeldTicks: p.heldTicks ? p.pressureTicks / p.heldTicks : null, counts: { ...c },
    units: 'held/pressure/protected: ticks; eligibility/rejections: defender-pair observations; attempts/misses/contacts: events. Not unique opportunities.',
    cautions: ['5m proximity does not imply eligibility.', 'Rejections can coexist within one tick.', 'Aggregate counts do not establish a causal closing or AI defect.'] };
}
