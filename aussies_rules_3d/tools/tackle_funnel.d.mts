import type { TackleProbe } from '../src/sim/tackleProbe';
export function summariseTackleFunnel(p: ReturnType<TackleProbe['snapshot']> | null): { available: boolean; observation: string; counts?: ReturnType<TackleProbe['snapshot']>['counts']; pressureFractionOfHeldTicks?: number | null; units?: string };
export function summariseTackleSeeds(rows: {seed: number; tackleFunnel?: ReturnType<TackleProbe['snapshot']> | null}[]): {
  schemaVersion: string; seedCount: number; availableSeeds: number;
  observations: Record<string, number>; seeds: {seed: number; available: boolean; observation: string}[];
  limitations: string[];
};
