import type { PeelFrame } from './peel_report.d.mts';

export interface WindowFrame extends PeelFrame {
  /** Frames from the contact: -before .. +after, stepping by `stride`. */
  offset: number;
}

export function peelWindow(frames: PeelFrame[], contactTick: number, before: number, after: number, stride?: number): WindowFrame[];
