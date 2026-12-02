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

/** Preserve per-seed evidence; never pool unlike observation denominators. */
export function summariseTackleSeeds(rows) {
  if (!Array.isArray(rows) || !rows.length) throw new Error('Expected nonempty seeded audit');
  const seen = new Set();
  const seeds = rows.map(row => {
    if (!Number.isInteger(row.seed) || seen.has(row.seed)) throw new Error('Invalid or duplicate audit seed');
    seen.add(row.seed);
    return { seed: row.seed, ...summariseTackleFunnel(row.tackleFunnel) };
  });
  const observations = {};
  for (const row of seeds) observations[row.observation] = (observations[row.observation] ?? 0) + 1;
  return { schemaVersion: 'aussie-tackle-seeds-v1', seedCount: seeds.length,
    availableSeeds: seeds.filter(row => row.available).length, observations, seeds,
    limitations: ['Seed classifications are diagnostic, not proof of a causal AI defect.',
      'Tick, defender-pair and event counters are not interchangeable denominators.',
      'No tackle-count acceptance target; no visual/contact or lawful-result sign-off.'] };
}
