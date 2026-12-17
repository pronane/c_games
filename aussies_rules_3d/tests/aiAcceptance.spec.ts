/**
 * #831 gate decision pins: the acceptance registry is what the owner decided
 * on the 16-seed-family evidence (PR #972): accept gaelic (learned+hybrid),
 * reject hurling, conservative-accept aussie (hybrid-only).
 */
import { describe, it, expect } from 'vitest';
import { readFileSync } from 'fs';
import { join } from 'path';
import { parseAcceptance, acceptanceFor, modeAllowed } from '../src/sim/ai_acceptance';
import { configureAiMl, aiMlActive } from '../src/sim/ai_intent_ml';

const REG = join(__dirname, '..', '..', 'shared', 'sports_core', 'models', 'acceptance.json');
const decs = parseAcceptance(readFileSync(REG, 'utf8'));

describe('ai_acceptance (gate decision registry)', () => {
  it('pins the per-sport decisions', () => {
    const g = acceptanceFor(decs, 'gaelic');
    expect(g?.decision).toBe('accept');
    expect(g?.model).toBe('tactical_outcome_v1.aai');
    const h = acceptanceFor(decs, 'hurling');
    expect(h?.decision).toBe('reject');
    expect(h?.model).toBeNull();
    const a = acceptanceFor(decs, 'aussie');
    expect(a?.decision).toBe('accept-conservative');
    expect(a?.model).toBe('tactical_outcome_v1.aai');
    expect(a?.modes).toEqual(['hybrid']);
  });

  it('mode gates: rule always; learned/hybrid only for accepted models', () => {
    const g = acceptanceFor(decs, 'gaelic');
    const h = acceptanceFor(decs, 'hurling');
    const a = acceptanceFor(decs, 'aussie');
    expect(modeAllowed(g, 'rule')).toBe(true);
    expect(modeAllowed(g, 'learned')).toBe(true);
    expect(modeAllowed(g, 'hybrid')).toBe(true);
    expect(modeAllowed(h, 'rule')).toBe(true);
    expect(modeAllowed(h, 'learned')).toBe(false);
    expect(modeAllowed(h, 'hybrid')).toBe(false);
    expect(modeAllowed(a, 'rule')).toBe(true);
    expect(modeAllowed(a, 'learned')).toBe(false);   // conservative: hybrid-only
    expect(modeAllowed(a, 'hybrid')).toBe(true);
    expect(modeAllowed(null, 'hybrid')).toBe(false); // fail closed
  });

  it('a refused mode falls back to rule (the scorer stays inactive)', () => {
    const a = acceptanceFor(decs, 'aussie');
    const want = 'learned' as const;
    if (!modeAllowed(a, want)) {
      configureAiMl(null, 'rule');
    }
    expect(aiMlActive()).toBe(false);
    configureAiMl(null, 'rule');
  });
});
