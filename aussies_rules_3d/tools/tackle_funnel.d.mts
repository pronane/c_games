import type { TackleProbe } from '../src/sim/tackleProbe';
export function summariseTackleFunnel(p: ReturnType<TackleProbe['snapshot']> | null): { available: boolean; observation: string; counts?: ReturnType<TackleProbe['snapshot']>['counts']; pressureFractionOfHeldTicks?: number | null; units?: string };
