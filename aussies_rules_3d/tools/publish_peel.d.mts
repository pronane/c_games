import type { PeelFrame } from './peel_report.d.mts';

export interface WindowFrame extends PeelFrame {
  /** Frames from the contact: -radius .. +radius. */
  offset: number;
}

export function peelWindow(frames: PeelFrame[], contactTick: number, radius: number): WindowFrame[];
