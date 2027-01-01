/** Runtime measurements, not a visual-quality score. All values use world metres/seconds. */
export interface FootObservation { x: number; y: number; z: number; contact: boolean }
interface PlayerMotionSample {
  previous: FootObservation[];
  backwardsSeconds: number;
  maxBackwardsSeconds: number;
  slipSum: number;
  slipSamples: number;
  maxContactFootSpeed: number;
  samples: number;
}

export class MotionProbe {
  private readonly players = new Map<number, PlayerMotionSample>();

  observe(id: number, velocity: { x: number; z: number }, forward: { x: number; z: number }, feet: FootObservation[], dt: number): void {
    if (!(dt > 0) || !Number.isFinite(dt)) return;
    let sample = this.players.get(id);
    if (!sample) {
      sample = { previous: [], backwardsSeconds: 0, maxBackwardsSeconds: 0,
        slipSum: 0, slipSamples: 0, maxContactFootSpeed: 0, samples: 0 };
      this.players.set(id, sample);
    }
    const current = sample;
    current.samples++;
    const speed = Math.hypot(velocity.x, velocity.z);
    const backwards = speed > 3 && velocity.x * forward.x + velocity.z * forward.z < 0;
    current.backwardsSeconds = backwards ? current.backwardsSeconds + dt : 0;
    current.maxBackwardsSeconds = Math.max(current.maxBackwardsSeconds, current.backwardsSeconds);
    feet.forEach((foot, i) => {
      const old = current.previous[i];
      if (foot.contact && old?.contact) {
        const speed = Math.hypot(foot.x - old.x, foot.y - old.y, foot.z - old.z) / dt;
        current.slipSum += speed; current.slipSamples++;
        current.maxContactFootSpeed = Math.max(current.maxContactFootSpeed, speed);
      }
    });
    current.previous = feet.map(f => ({ ...f }));
  }

  resetPlayer(id: number): void {
    const sample = this.players.get(id);
    if (!sample) return;
    sample.previous = [];
    sample.backwardsSeconds = 0;
  }

  snapshot() {
    let samples = 0, maxBackwardsSeconds = 0, contactFootSamples = 0;
    let slipSum = 0, maxContactFootSpeed = 0;
    for (const player of this.players.values()) {
      samples += player.samples;
      maxBackwardsSeconds = Math.max(maxBackwardsSeconds, player.maxBackwardsSeconds);
      contactFootSamples += player.slipSamples;
      slipSum += player.slipSum;
      maxContactFootSpeed = Math.max(maxContactFootSpeed, player.maxContactFootSpeed);
    }
    return { players: this.players.size, samples, maxBackwardsSeconds, contactFootSamples,
      meanContactFootSpeed: contactFootSamples ? slipSum / contactFootSamples : null,
      maxContactFootSpeed: contactFootSamples ? maxContactFootSpeed : null };
  }
}
