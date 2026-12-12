export function readPointBounce(file: string): number;

export interface PeelFrame {
  index: string;
  tick: number;
  x: number | null;
  y: number | null;
  vx: number | null;
  vy: number | null;
  tumble: number | null;
}

export interface PeelContact {
  tick: number;
  y: number | null;
  tumbleAtContact: number;
  peelRadians: number;
  peelDegrees: number;
  vyBefore: number;
  vyAfter: number;
  vxBefore: number | null;
  vxAfter: number | null;
}

export interface PeelReport {
  leg: string;
  frames: number;
  profile: string;
  contact: PeelContact | null;
  framesTable: PeelFrame[];
}

export function summarisePeel(dir: string, pointBounce: number): PeelReport;
