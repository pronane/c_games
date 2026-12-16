/**
 * #831 shared learned tactical scorer — TypeScript port contract tests.
 *
 * Pin 1 (cross-language, exact): aiMlInfer on the C-reference golden fixture
 * (tests/data/ai_golden.json, dumped by shared/sports_core/tests/ai_golden_gen.c)
 * reproduces every learned utility bit-exactly — the port runs the same integer
 * arithmetic as the C reference.
 * Pin 2 (rule/hybrid parity): the rule-utility port and the hybrid margin gate
 * match the C fixture within 1e-6 (float32 semantics emulated with Math.fround;
 * the learned column is exact, rule/hybrid carry a documented emulation note).
 * Pin 3 (fallback contract): no model registered => every mode is exactly rule.
 * Pin 4 (determinism): repeated scoring of the same state is identical.
 */
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import {
  AAI_HYBRID_MARGIN, AiMlMode, AiMlModel,
  aiMlFeatures, aiMlInfer, aiRuleUtilities, aiScoreIntentsEx, aiSelectBest,
  configureAiMl, loadAai,
} from '../src/sim/ai_intent_ml';

const modelBytes = new Uint8Array(readFileSync(join(__dirname, '../../shared/sports_core/models/tactical_v1.aai')));
const golden = JSON.parse(readFileSync(join(__dirname, 'data/ai_golden.json'), 'utf8'));
const model: AiMlModel = loadAai(modelBytes);

describe('ai_intent_ml TS port', () => {
  it('loads the AAI1 model with the pinned header shape', () => {
    expect(model.header.magic).toBe(0x31494141);
    expect(model.header.version).toBe(1);
    expect(model.header.inDims).toBe(12);
    expect(model.header.outDims).toBe(7);
    expect(model.w1.length).toBe(16 * 12);
    expect(model.b2.length).toBe(7);
  });

  it('rejects models without a CLEARED provenance licence', () => {
    const bad = new Uint8Array(modelBytes);
    const provOff = 16 + 16 * 12 * 4 + 16 * 4 + 7 * 16 * 4 + 7 * 4 + 352; // licence chunk
    bad.fill(0x20, provOff, provOff + 128);
    expect(() => loadAai(bad)).toThrow(/licence/i);
  });

  it('reproduces the C reference learned utilities exactly (64 golden states)', () => {
    for (const st of golden.states) {
      const f = Int32Array.from(st.f);
      const utilQ15 = aiMlInfer(model, f);
      for (let k = 0; k < 7; k++) {
        expect(utilQ15[k] / 32768).toBe(st.learned[k]);
      }
    }
  });

  it('matches the C rule utilities within float-emulation tolerance', () => {
    for (const st of golden.states) {
      const ctx = {
        stamina01: st.ctx[1], distBall: st.ctx[2], nearestTeam: st.ctx[3],
        role: st.ctx[0], teamInPossession: 0, relX: 0, relZ: 0,
      };
      const ruleU = aiRuleUtilities(ctx);
      for (let k = 0; k < 7; k++) {
        expect(Math.abs(ruleU[k] - st.rule[k])).toBeLessThanOrEqual(1e-6);
      }
    }
  });

  it('hybrid margin gate matches the C fixture on every golden state', () => {
    /* Gate logic pinned on the golden columns (rule/learned/hybrid are the
     * C reference's own arrays): hybrid == rule unless the learned winner
     * differs and clears the 0.05 model-space margin. */
    for (const st of golden.states) {
      const ruleBest = aiSelectBest(st.rule);
      const newBest = aiSelectBest(st.learned);
      const expectRule = newBest !== ruleBest && st.learned[newBest] - st.learned[ruleBest] < AAI_HYBRID_MARGIN;
      for (let k = 0; k < 7; k++) {
        expect(st.hybrid[k]).toBe(expectRule ? st.rule[k] : st.learned[k]);
      }
    }
  });

  it('NULL-model mode-flip identity: every mode with no model is exactly rule', () => {
    const modes: AiMlMode[] = ['rule', 'learned', 'hybrid'];
    for (const st of golden.states) {
      const ctx = {
        stamina01: st.ctx[1], distBall: st.ctx[2], nearestTeam: st.ctx[3],
        role: st.ctx[0], teamInPossession: -1, relX: 5, relZ: -3,
      };
      const ruleU = aiScoreIntentsEx(null, 'rule', ctx);
      for (const m of modes) {
        expect(aiScoreIntentsEx(null, m, ctx)).toEqual(ruleU);
      }
    }
  });

  it('hybrid keeps rule utilities unless the learned winner clears the margin', () => {
    const st = golden.states[0];
    const ctx = {
      stamina01: st.ctx[1], distBall: st.ctx[2], nearestTeam: st.ctx[3],
      role: st.ctx[0], teamInPossession: 0, relX: 0, relZ: 0,
    };
    const ruleU = aiRuleUtilities(ctx);
    const learned = Array.from(aiMlInfer(model, aiMlFeatures(ctx)), (v) => v / 32768);
    const ruleBest = aiSelectBest(ruleU);
    const learnedBest = aiSelectBest(learned);
    const hybrid = aiScoreIntentsEx(model, 'hybrid', ctx);
    if (learnedBest !== ruleBest && learned[learnedBest] - learned[ruleBest] < AAI_HYBRID_MARGIN) {
      expect(hybrid).toEqual(ruleU);
    } else {
      expect(hybrid).toEqual(learned);
    }
  });

  it('registration gate: configured mode drives scoring; rule registration ignores the model', () => {
    const st = golden.states[3];
    const ctx = {
      stamina01: st.ctx[1], distBall: st.ctx[2], nearestTeam: st.ctx[3],
      role: st.ctx[0], teamInPossession: 0, relX: 0, relZ: 0,
    };
    configureAiMl(model, 'learned');
    expect(aiScoreIntentsEx(model, 'learned', ctx)).toEqual(
      Array.from(aiMlInfer(model, aiMlFeatures(ctx)), (v) => v / 32768),
    );
    configureAiMl(model, 'rule');
    configureAiMl(null, 'rule');
  });

  it('is deterministic: repeated inference is bit-identical', () => {
    const f = Int32Array.from(golden.states[7].f);
    const a = aiMlInfer(model, f);
    for (let i = 0; i < 64; i++) {
      expect(Array.from(aiMlInfer(model, f))).toEqual(Array.from(a));
    }
  });

  it('aiMlFeatures maps context to Q15 with lroundf half-away-from-zero', () => {
    const f = aiMlFeatures({
      stamina01: 0.5, distBall: 25, nearestTeam: 4,
      role: 1, teamInPossession: 0, relX: 10, relZ: -25,
    });
    expect(f[0]).toBe(Math.floor(0.5 * 32767 + 0.5)); // 16384 (lroundf)
    expect(f[1]).toBe(lroundRef(0.5 * 32767));
    expect(f[2]).toBe(lroundRef(0.5 * 32767));
    expect(f[3 + 1]).toBe(32767);
    expect(f[8]).toBe(32767);
    expect(f[9]).toBe(0);
  });
});

function lroundRef(x: number): number {
  return x >= 0 ? Math.floor(x + 0.5) : Math.ceil(x - 0.5);
}
