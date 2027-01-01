/** Runtime measurements, not a visual-quality score. All values use world metres/seconds. */
export interface FootObservation { side: 'left' | 'right'; x: number; y: number; z: number; contact: boolean }
export interface MotionSampleContext {
  root?: { x: number; y: number; z: number };
  tick?: number;
  phase?: string;
  clipId?: string | null;
}
export interface ContactFootPeakSample {
  playerId: number;
  side: 'left' | 'right';
  speed: number;
  rootRelativeSpeed: number | null;
  rootSpeed: number | null;
  playerSpeed: number;
  playerVelocity: { x: number; z: number };
  dt: number;
  tick?: number;
  phase?: string;
  previousClipId: string | null;
  clipId: string | null;
  previous: FootObservation;
  current: FootObservation;
  rootDisplacement: { x: number; y: number; z: number } | null;
}
interface PlayerMotionSample {
  previous: Partial<Record<FootObservation['side'], FootObservation>>;
  previousRoot: { x: number; y: number; z: number } | null;
  previousClipId: string | null;
  backwardsSeconds: number;
  maxBackwardsSeconds: number;
  slipSum: number;
  slipSamples: number;
  maxContactFootSpeed: number;
  peakContactFootSample: ContactFootPeakSample | null;
  samples: number;
}

export class MotionProbe {
  private readonly players = new Map<number, PlayerMotionSample>();

  observe(
    id: number,
    velocity: { x: number; z: number },
    forward: { x: number; z: number },
    feet: FootObservation[],
    dt: number,
    context: MotionSampleContext = {},
  ): void {
    if (!(dt > 0) || !Number.isFinite(dt)) return;
    let sample = this.players.get(id);
    if (!sample) {
      sample = { previous: {}, previousRoot: null, previousClipId: null,
        backwardsSeconds: 0, maxBackwardsSeconds: 0,
        slipSum: 0, slipSamples: 0, maxContactFootSpeed: 0,
        peakContactFootSample: null, samples: 0 };
      this.players.set(id, sample);
    }
    const current = sample;
    current.samples++;
    const playerSpeed = Math.hypot(velocity.x, velocity.z);
    const backwards = playerSpeed > 3 && velocity.x * forward.x + velocity.z * forward.z < 0;
    current.backwardsSeconds = backwards ? current.backwardsSeconds + dt : 0;
    current.maxBackwardsSeconds = Math.max(current.maxBackwardsSeconds, current.backwardsSeconds);
    feet.forEach((foot) => {
      const old = current.previous[foot.side];
      if (foot.contact && old?.contact) {
        const speed = Math.hypot(foot.x - old.x, foot.y - old.y, foot.z - old.z) / dt;
        current.slipSum += speed; current.slipSamples++;
        current.maxContactFootSpeed = Math.max(current.maxContactFootSpeed, speed);
        if (!current.peakContactFootSample || speed > current.peakContactFootSample.speed) {
          const root = context.root ?? null;
          const rootDisplacement = root && current.previousRoot
            ? {
              x: root.x - current.previousRoot.x,
              y: root.y - current.previousRoot.y,
              z: root.z - current.previousRoot.z,
            }
            : null;
          const rootSpeed = rootDisplacement
            ? Math.hypot(rootDisplacement.x, rootDisplacement.y, rootDisplacement.z) / dt
            : null;
          const rootRelativeSpeed = rootDisplacement && root && current.previousRoot
            ? Math.hypot(
              (foot.x - root.x) - (old.x - current.previousRoot.x),
              (foot.y - root.y) - (old.y - current.previousRoot.y),
              (foot.z - root.z) - (old.z - current.previousRoot.z),
            ) / dt
            : null;
          current.peakContactFootSample = {
            playerId: id,
            side: foot.side,
            speed,
            rootRelativeSpeed,
            rootSpeed,
            playerSpeed,
            playerVelocity: { x: velocity.x, z: velocity.z },
            dt,
            tick: context.tick,
            phase: context.phase,
            previousClipId: current.previousClipId,
            clipId: context.clipId ?? null,
            previous: { ...old },
            current: { ...foot },
            rootDisplacement,
          };
        }
      }
    });
    current.previous = Object.fromEntries(feet.map(f => [f.side, { ...f }]));
    current.previousRoot = context.root ? { ...context.root } : null;
    current.previousClipId = context.clipId ?? null;
  }

  resetPlayer(id: number): void {
    const sample = this.players.get(id);
    if (!sample) return;
    sample.previous = {};
    sample.previousRoot = null;
    sample.previousClipId = null;
    sample.backwardsSeconds = 0;
  }

  snapshot() {
    let samples = 0, maxBackwardsSeconds = 0, contactFootSamples = 0;
    let slipSum = 0, maxContactFootSpeed = 0;
    let peakContactFootSample: ContactFootPeakSample | null = null;
    for (const player of this.players.values()) {
      samples += player.samples;
      maxBackwardsSeconds = Math.max(maxBackwardsSeconds, player.maxBackwardsSeconds);
      contactFootSamples += player.slipSamples;
      slipSum += player.slipSum;
      maxContactFootSpeed = Math.max(maxContactFootSpeed, player.maxContactFootSpeed);
      if (player.peakContactFootSample &&
          (!peakContactFootSample || player.peakContactFootSample.speed > peakContactFootSample.speed)) {
        peakContactFootSample = player.peakContactFootSample;
      }
    }
    return { players: this.players.size, samples, maxBackwardsSeconds, contactFootSamples,
      meanContactFootSpeed: contactFootSamples ? slipSum / contactFootSamples : null,
      maxContactFootSpeed: contactFootSamples ? maxContactFootSpeed : null,
      peakContactFootSample };
  }
}
