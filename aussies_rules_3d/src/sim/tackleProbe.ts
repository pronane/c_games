/** Observation only. Counts are tick observations, not independent opportunities. */
export type TackleStage = 'protected' | 'noCarrier' | 'outOfRange' | 'cooldown' | 'buttonNotPressed' | 'eligible' | 'commitWait' | 'attempt' | 'miss' | 'contact';
export class TackleProbe {
  readonly counts: Record<TackleStage, number> = { protected: 0, noCarrier: 0, outOfRange: 0,
    cooldown: 0, buttonNotPressed: 0, eligible: 0, commitWait: 0, attempt: 0, miss: 0, contact: 0 };
  /** 1-based MatchSim.update invocation, not wall time or a renderer tick. */
  updateTick = 0;
  commitments: { tick: number; reason: string; tackler: number; carrier: number; seconds: number }[] = [];
  commitment(reason: string, tackler: number, carrier: number, seconds: number): void {
    this.commitments.push({ tick: this.updateTick, reason, tackler, carrier, seconds });
    if (this.commitments.length > 128) this.commitments.shift();
  }
  heldTicks = 0;
  pressureTicks = 0;
  nearestDistance: number | null = null;
  /** Bounded decision tail; never consumes RNG or changes eligibility. */
  recent: { stage: TackleStage; tackler: number; carrier: number; distance: number | null }[] = [];
  decisions: { stage: TackleStage; tackler: number; carrier: number; distance: number | null; commitSeconds: number | null }[] = [];
  record(stage: TackleStage, tackler = -1, carrier = -1, distance: number | null = null, commitSeconds: number | null = null): void {
    this.counts[stage]++;
    if (['outOfRange', 'cooldown', 'buttonNotPressed', 'eligible', 'commitWait'].includes(stage)) {
      this.decisions.push({ stage, tackler, carrier, distance, commitSeconds });
      if (this.decisions.length > 64) this.decisions.shift();
    }
    if (['attempt', 'miss', 'contact', 'protected'].includes(stage)) {
      this.recent.push({ stage, tackler, carrier, distance });
      if (this.recent.length > 32) this.recent.shift();
    }
  }
  snapshot() { return { units: 'tick observations and attempt events, not unique opportunities',
    heldTicks: this.heldTicks, pressureTicks: this.pressureTicks, nearestDistance: this.nearestDistance,
    updateTick: this.updateTick, commitments: this.commitments.map(r => ({ ...r })), counts: { ...this.counts }, decisions: this.decisions.map(r => ({ ...r })), recent: this.recent.map(r => ({ ...r })) }; }
}
