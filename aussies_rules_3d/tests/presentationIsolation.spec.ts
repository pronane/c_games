import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const read = (rel: string) =>
  readFileSync(fileURLToPath(new URL(rel, import.meta.url)), 'utf8');

// #695 requirement 6: the presentation director works from shared event data.
// The shared C half is gated by shared/sports_core/tests/check_no_rule_leakage.py;
// this is its aussie-side counterpart: the game's director is handed the MatchEvent
// stream and the state snapshot and imports no simulation engine to go fishing.
describe('presentation layer works from shared event data (#695 req 6)', () => {
  it('the aussie director imports no simulation engine', () => {
    const src = read('../src/render/broadcastDirector.ts');
    const specs = [...src.matchAll(/from\s+'([^']+)'/g)].map((m) => m[1]);
    expect(specs.length).toBeGreaterThan(0);
    for (const spec of specs) {
      expect(spec).not.toContain('/sim/');
      expect(spec).not.toMatch(/engine/);
    }
  });

  it('main.ts hands the director the drained event stream, not the engine', () => {
    const main = read('../src/main.ts');
    expect(main).toMatch(/broadcastDirector\.update\(\s*dt,\s*stepEvents/);
    expect(main).toMatch(/stepEvents\.push\(\.\.\.events\)/);
  });
});
